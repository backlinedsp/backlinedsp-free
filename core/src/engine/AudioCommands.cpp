// Comandos audio.* del motor (WS-022). Ver AudioCommands.h.

#include "engine/AudioCommands.h"

#include "audio/DeviceFault.h" // WS-334 (3a)
#include "engine/SessionEditor.h"

#include <algorithm>
#include <atomic>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace backlinedsp
{
using json = nlohmann::json;

namespace
{
std::string_view methodName(DescribeMethod method)
{
    switch (method)
    {
    case DescribeMethod::DriverQuery:
        return "driverQuery";
    case DescribeMethod::DeviceObject:
        return "deviceObject";
    case DescribeMethod::OpenDevice:
        return "openDevice";
    case DescribeMethod::None:
        break;
    }
    return "none";
}

json nullableString(const std::string& text)
{
    return text.empty() ? json(nullptr) : json(text);
}

std::string dumpJson(const json& value)
{
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

bool contains(const std::vector<std::string>& list, const std::string& name)
{
    for (const auto& item : list)
        if (item == name)
            return true;
    return false;
}

/// Dispositivos del backend en el orden de AudioEngine::listDevices: salidas y después entradas que no son salida.
std::vector<std::string> deviceOrder(const AudioBackendDevices& names)
{
    std::vector<std::string> all = names.outputs;
    for (const auto& name : names.inputs)
        if (!contains(all, name))
            all.push_back(name);
    return all;
}

/// WS-334 (3a): `errorCode` y `errorArgs` junto a un `error` con forma (`engine.status.audio.deviceError`); sin forma,
/// no se añade nada y el cliente enseña `error`.
void addErrorCause(json& object, const std::string& causeText)
{
    engine_texts::addStatusCause(object, "errorCode", "errorArgs", engine_texts::StatusField::AudioDeviceError,
                                 causeText);
}
} // namespace

json audioDeviceDescriptionJson(const AudioDeviceDescription& d)
{
    json result = {{"backend", d.backend},
                   {"inputDevice", d.inputDevice},
                   {"outputDevice", d.outputDevice},
                   {"inputNames", d.inputNames},
                   {"outputNames", d.outputNames},
                   {"sampleRates", d.sampleRates},
                   {"bufferSizes", d.bufferSizes},
                   {"defaultSampleRate", d.defaultSampleRate},
                   {"defaultBufferSize", d.defaultBufferSize},
                   {"currentSampleRate", d.currentSampleRate},
                   {"defaultInputChannels", d.defaultInputChannels},
                   {"defaultOutputChannels", d.defaultOutputChannels},
                   {"method", methodName(d.method)},
                   {"warnings", d.warnings},
                   {"error", nullableString(d.error)},
                   {"elapsedMs", d.elapsedMs}};
    addErrorCause(result, d.errorCause);
    // Fase 4: la causa con forma de cada aviso (null = sin forma); sólo si alguna la tiene y la lista es paralela a
    // `warnings` (R5: con otro tamaño el cliente enseña los textos).
    if (d.warningCauses.size() == d.warnings.size() &&
        std::any_of(d.warningCauses.begin(), d.warningCauses.end(), [](const std::string& c) { return !c.empty(); }))
    {
        json causes = json::array();
        for (const auto& text : d.warningCauses)
        {
            auto cause = engine_texts::causeFromText(text);
            causes.push_back(cause.is_object() ? std::move(cause) : json(nullptr));
        }
        result["warningCauses"] = std::move(causes);
    }
    return result;
}

json audioBackendJson(const AudioBackendDevices& names)
{
    json devices = json::array();
    for (const auto& name : deviceOrder(names))
        devices.push_back(
            {{"name", name}, {"isInput", contains(names.inputs, name)}, {"isOutput", contains(names.outputs, name)}});
    return {{"name", names.backend},
            {"separateInputsAndOutputs", names.separateInputsAndOutputs},
            {"inputs", names.inputs},
            {"outputs", names.outputs},
            {"defaultInput", nullableString(names.defaultInput)},
            {"defaultOutput", nullableString(names.defaultOutput)},
            {"devices", devices}};
}

struct AudioCommands::WarmState
{
    std::atomic<bool> done{false};
};

AudioCommands::AudioCommands(EngineFactory factory, std::function<std::uint64_t()> revision, WarmUpProvider warmUp)
    : factory_(std::move(factory)), revision_(std::move(revision)), warmUp_(std::move(warmUp))
{
}

AudioCommands::~AudioCommands()
{
    failWaiting();
}

AudioEngine& AudioCommands::engine()
{
    if (!engine_)
        engine_ = factory_ ? factory_() : createAudioEngine();
    return *engine_;
}

void AudioCommands::pump()
{
    // WS-241: el calentamiento terminó: el motor se crea ya sin esperas y las órdenes en cola se atienden en orden.
    if (warming_ && warming_->done.load(std::memory_order_acquire))
    {
        warming_.reset();
        warmed_ = true;
        auto queued = std::move(waiting_);
        waiting_.clear();
        for (auto& item : queued)
        {
            if (item.run)
                item.run(item.envelope, std::move(item.reply)); // puede volver a retenerla si hiciera falta otro
            else
                dispatch(item.envelope, std::move(item.reply));
        }
    }
    if (engine_)
        engine_->pumpProbes();
}

bool AudioCommands::warmingUp() const noexcept
{
    return warming_ != nullptr;
}

bool AudioCommands::resetCounters()
{
    if (!engine_)
        return false;
    engine_->resetCounters();
    return true;
}

void AudioCommands::reset()
{
    failWaiting();
    warming_.reset(); // el hilo conserva su copia: termina solo y la libera
    warmed_ = false;
    engine_.reset();
}

void AudioCommands::failWaiting()
{
    auto queued = std::move(waiting_);
    waiting_.clear();
    for (auto& item : queued)
    {
        Result result;
        result.requestId = item.envelope.requestId;
        result.ok = false;
        result.revision = revision_ ? revision_() : 0;
        auto error = makeError(ErrorCode::EngineBusy, engine_texts::engineBusyStopping());
        error.details = R"({"reason":"engineStopping"})";
        result.error = std::move(error);
        if (item.reply)
            item.reply(std::move(result));
    }
}

bool AudioCommands::startWarmUp()
{
    if (warming_)
        return true;
    if (warmed_ || engine_)
        return false;
    auto job = warmUp_ ? warmUp_() : WarmUp{};
    if (!job || !launchWarmUp(std::move(job)))
    {
        warmed_ = true;
        return false;
    }
    return true;
}

bool AudioCommands::holdUntilWarm(const CommandEnvelope& envelope, ReplyFn& reply, WarmUp job, Runner run)
{
    if (!warming_ && (!job || !launchWarmUp(std::move(job))))
        return false;
    waiting_.push_back(Waiting{envelope, std::move(reply), std::move(run)});
    return true;
}

bool AudioCommands::launchWarmUp(WarmUp job)
{
    auto state = std::make_shared<WarmState>();
    try
    {
        std::thread(
            [state, job = std::move(job)]() mutable
            {
                try
                {
                    job();
                }
                catch (...) // el calentamiento sólo adelanta esperas: si falla, el motor se crea igual en main
                {
                }
                job = nullptr; // lo que capture el trabajo se suelta en este hilo, antes de avisar
                state->done.store(true, std::memory_order_release);
            })
            .detach();
    }
    catch (const std::system_error&) // sin hilo: como antes, la espera se hace en main
    {
        return false;
    }
    warming_ = std::move(state);
    return true;
}

bool AudioCommands::handle(const CommandEnvelope& envelope, ReplyFn& reply)
{
    if (!std::holds_alternative<AudioListDevices>(envelope.command) &&
        !std::holds_alternative<AudioDescribeDevice>(envelope.command))
        return false;
    // WS-241: mientras se calienta el sistema, a la cola (sin bloquear main); se atienden en pump() al terminar.
    if (startWarmUp())
    {
        waiting_.push_back(Waiting{envelope, std::move(reply)});
        return true;
    }
    dispatch(envelope, std::move(reply));
    return true;
}

void AudioCommands::dispatch(const CommandEnvelope& envelope, ReplyFn reply)
{
    if (const auto* list = std::get_if<AudioListDevices>(&envelope.command))
        listDevices(*list, envelope.requestId, std::move(reply));
    else if (const auto* describe = std::get_if<AudioDescribeDevice>(&envelope.command))
        describeDevice(*describe, envelope.requestId, std::move(reply));
}

void AudioCommands::listDevices(const AudioListDevices& command, std::uint64_t requestId, ReplyFn reply)
{
    // Nombres de cada backend: rápido (registro y listas del sistema), sin cargar drivers.
    auto& audio = engine();
    json backends = json::array();
    std::vector<AudioBackendDevices> listed;
    for (const auto& backend : audio.listBackends())
    {
        if (!command.backend.empty() && backend != command.backend)
            continue;
        auto names = audio.listDeviceNames(backend);
        if (names.backend.empty())
            continue;
        backends.push_back(audioBackendJson(names));
        listed.push_back(std::move(names));
    }

    struct Pending
    {
        ReplyFn reply;
        std::uint64_t requestId = 0;
        json data;
        std::size_t remaining = 0;
    };
    auto pending = std::make_shared<Pending>();
    pending->reply = std::move(reply);
    pending->requestId = requestId;
    pending->data = json{{"backends", std::move(backends)}};
    const auto finish = [this](Pending& p)
    {
        Result result;
        result.requestId = p.requestId;
        result.ok = true;
        result.revision = revision_ ? revision_() : 0;
        result.data = dumpJson(p.data);
        p.reply(std::move(result));
    };

    if (command.detail)
    {
        // Con detalle: cada dispositivo se describe en el hilo de dispositivos; se responde cuando acaban todos.
        for (std::size_t b = 0; b < listed.size(); ++b)
        {
            const auto order = deviceOrder(listed[b]);
            for (std::size_t i = 0; i < order.size(); ++i)
            {
                AudioDeviceSetup setup;
                setup.backend = listed[b].backend;
                setup.inputDevice = contains(listed[b].inputs, order[i]) ? order[i] : std::string();
                setup.outputDevice = contains(listed[b].outputs, order[i]) ? order[i] : std::string();
                ++pending->remaining;
                const auto id = audio.probeAsync(setup,
                                                 [pending, finish, b, i](const DeviceProbeResult& r)
                                                 {
                                                     auto& entry = pending->data["backends"][b]["devices"][i];
                                                     const auto& d = r.description;
                                                     entry["inputNames"] = d.inputNames;
                                                     entry["outputNames"] = d.outputNames;
                                                     entry["sampleRates"] = d.sampleRates;
                                                     entry["bufferSizes"] = d.bufferSizes;
                                                     entry["defaultSampleRate"] = d.defaultSampleRate;
                                                     entry["defaultBufferSize"] = d.defaultBufferSize;
                                                     entry["error"] = nullableString(d.error);
                                                     addErrorCause(entry, d.errorCause);
                                                     if (--pending->remaining == 0)
                                                         finish(*pending);
                                                 });
                if (id == 0)
                {
                    auto& entry = pending->data["backends"][b]["devices"][i];
                    const auto fault = audio_detail::DeviceFault::of(engine_texts::causeDeviceEngineNoDescribe());
                    entry["error"] = fault.text;
                    addErrorCause(entry, fault.cause);
                    --pending->remaining;
                }
            }
        }
    }
    if (pending->remaining == 0)
        finish(*pending);
}

void AudioCommands::describeDevice(const AudioDescribeDevice& command, std::uint64_t requestId, ReplyFn reply)
{
    auto shared = std::make_shared<ReplyFn>(std::move(reply));
    const auto respond = [this, requestId, shared](const DeviceProbeResult& r)
    {
        Result result;
        result.requestId = requestId;
        result.revision = revision_ ? revision_() : 0;
        result.ok = r.status == ProbeStatus::Ok;
        if (result.ok)
            result.data = dumpJson(audioDeviceDescriptionJson(r.description));
        else
        {
            const auto reason = audio_detail::DeviceFault{r.description.error, r.description.errorCause}.reason();
            auto error =
                makeError(ErrorCode::AudioDeviceFailed, r.status == ProbeStatus::TimedOut
                                                            ? engine_texts::errorAudioDeviceFailedTimedOut(reason)
                                                            : engine_texts::errorAudioDeviceFailed(reason));
            error.details = dumpJson(audioDeviceDescriptionJson(r.description));
            result.error = std::move(error);
        }
        (*shared)(std::move(result));
    };
    if (engine().probeAsync(command.setup, respond) == 0)
    {
        DeviceProbeResult failed;
        failed.description = engine().describeDevice(command.setup);
        failed.status = failed.description.error.empty() ? ProbeStatus::Ok : ProbeStatus::Failed;
        respond(failed);
    }
}
} // namespace backlinedsp
