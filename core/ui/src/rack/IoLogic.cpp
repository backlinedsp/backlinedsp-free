#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/DesignText.h"

#include "backlinedsp/audio/AudioEngine.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objbase.h>
#include <windows.h>
#endif

namespace backlinedsp::ui
{
// ---- Textos ---------------------------------------------------------------------------------------------------------

std::string restoredDeviceNotice(const IoState& io)
{
    if (io.engine != EngineState::Running || io.lastError.empty())
        return {};
    std::string text = "No se pudo abrir el dispositivo elegido: " + io.lastError + ".";
    if (!io.deviceName.empty())
        text += " Se mantiene " + io.deviceName + ".";
    return text;
}

std::string engineStateText(EngineState state)
{
    switch (state)
    {
    case EngineState::Closed:
        return "Detenido";
    case EngineState::Starting:
        return "Abriendo...";
    case EngineState::Running:
        return "En marcha";
    case EngineState::DeviceLost:
        return "Dispositivo perdido";
    case EngineState::Error:
        return "Error";
    }
    return "Detenido";
}

std::string sampleRateText(double hz)
{
    if (hz <= 0.0)
        return "-";
    return formatSampleRateText(hz);
}

std::string bufferText(int frames, double sampleRate)
{
    if (frames <= 0)
        return "-";
    std::string text = std::to_string(frames) + " muestras";
    if (sampleRate > 0.0)
        text += " (" + formatMsValueText(1000.0 * frames / sampleRate) + ")";
    return text;
}

std::string latencyMsText(float ms)
{
    if (ms <= 0.0f)
        return "sin dato";
    return formatMsValueText(static_cast<double>(ms));
}

std::string loopbackText(const LoopbackResult& result, double sampleRate)
{
    switch (result.phase)
    {
    case LoopbackPhase::Idle:
    {
        if (result.error.empty())
            return "Sin medir";
        std::string text = result.error; // WS-054 (b): "medida cancelada" -> "Medida cancelada"
        if (text.front() >= 'a' && text.front() <= 'z')
            text.front() = static_cast<char>(text.front() - 'a' + 'A');
        return text;
    }
    case LoopbackPhase::Measuring:
        return "Midiendo...";
    case LoopbackPhase::Done:
    {
        int samples = result.latencySamples;
        if (samples <= 0 && sampleRate > 0.0)
            samples = static_cast<int>(std::lround(static_cast<double>(result.latencyMs) * sampleRate / 1000.0));
        return latencyMsText(result.latencyMs) + " (" + formatNumberText(samples, 0) + " muestras)";
    }
    case LoopbackPhase::NoSignal:
        if (result.output >= 1 && result.input >= 1)
            return "Sin se\xC3\xB1"
                   "al: conecta un cable de la salida " +
                   std::to_string(result.output) + " a la entrada " + std::to_string(result.input);
        return "Sin se\xC3\xB1"
               "al: conecta una salida a una entrada";
    }
    return "Sin medir";
}

std::vector<std::pair<std::string, std::string>> loopbackBreakdown(const LoopbackResult& result, double sampleRate)
{
    if (result.phase != LoopbackPhase::Done || !result.detailed)
        return {};
    int total = result.latencySamples;
    if (total <= 0 && sampleRate > 0.0)
        total = static_cast<int>(std::lround(static_cast<double>(result.latencyMs) * sampleRate / 1000.0));
    const double hostMs = sampleRate > 0.0 ? 1000.0 * result.hostAddedSamples / sampleRate : 0.0;
    return {{"Total", latencyMsText(result.latencyMs) + " (" + formatNumberText(total, 0) + " muestras)"},
            {"Informada por el driver", latencyMsText(result.reportedMs)},
            {"A\xC3\xB1"
             "adida por el host",
             formatMsValueText(hostMs) + " (" + formatNumberText(result.hostAddedSamples, 0) + " muestras)"}};
}

std::string loopbackShowText()
{
    return "Bloqueada en modo SHOW: la prueba emite una se\xC3\xB1"
           "al por la salida";
}

std::string physicalLabel(const std::vector<std::string>& names, int physical)
{
    std::string text = std::to_string(physical);
    if (physical >= 1 && physical <= static_cast<int>(names.size()) &&
        !names[static_cast<std::size_t>(physical - 1)].empty())
        text += "  " + names[static_cast<std::size_t>(physical - 1)];
    return text;
}

std::string showLockedText()
{
    return "Modo SHOW activo: dispositivo, tasa, buffer, patch y loopback est\xC3\xA1n bloqueados";
}

std::string deviceErrorText(const std::string& error)
{
    if (error.empty())
        return {};
    std::string lower;
    for (const char c : error)
        lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower.find("no device") != std::string::npos || lower.find("not connected") != std::string::npos ||
        lower.find("desconect") != std::string::npos)
        return "desconectada";
    return "con error";
}

std::string deviceSummaryText(const AudioDeviceInfo& device)
{
    if (!device.error.empty())
        return deviceErrorText(device.error);
    if (device.inputNames.empty() && device.outputNames.empty() && device.sampleRates.empty())
        return {};
    return std::to_string(device.inputNames.size()) + " ent / " + std::to_string(device.outputNames.size()) + " sal";
}

// ---- Patch ----------------------------------------------------------------------------------------------------------

bool patchHas(const ChannelView& channel, int physical, bool input) noexcept
{
    const auto& list = input ? channel.in : channel.out;
    return std::find(list.begin(), list.end(), physical) != list.end();
}

int unassignedPhysicalCount(const RackState& state, bool input) noexcept
{
    const auto total = static_cast<int>(input ? state.io.inputNames.size() : state.io.outputNames.size());
    int unused = 0;
    for (int p = 1; p <= total; ++p)
    {
        const bool used = std::any_of(state.channels.begin(), state.channels.end(),
                                      [&](const ChannelView& c) { return patchHas(c, p, input); });
        if (!used)
            ++unused;
    }
    return unused;
}

std::optional<PatchHit> hitTestPatch(const PatchGeometry& g, int x, int y) noexcept
{
    if (g.cellWidth <= 0 || g.cellHeight <= 0)
        return std::nullopt;
    const int cx = x - g.rowHeaderWidth;
    const int cy = y - g.columnHeaderHeight;
    if (cx < 0 || cy < 0)
        return std::nullopt;
    const int column = cx / g.cellWidth;
    const int row = cy / g.cellHeight;
    if (column >= g.columns || row >= g.rows)
        return std::nullopt;
    return PatchHit{row + 1, column};
}

// ---- Protocolo: de la pantalla a audio.setDevice (WS-034 b)
// -----------------------------------------------------------

AudioDeviceSetup makeSetDeviceSetup(const IoState& io, double sampleRate, int bufferSize)
{
    AudioDeviceSetup setup;
    setup.backend = io.backend;
    setup.inputDevice = io.inputDevice;
    setup.outputDevice = io.outputDevice;
    if (setup.inputDevice.empty() && setup.outputDevice.empty())
    {
        setup.inputDevice = io.deviceName;
        setup.outputDevice = io.deviceName;
    }
    setup.sampleRate = sampleRate;
    setup.bufferSize = bufferSize;
    return setup;
}

AudioDeviceSetup makeSetupFromDescription(const AudioDeviceDescription& d, double currentSampleRate,
                                          int currentBufferSize)
{
    const auto has = [](const auto& list, auto value)
    { return std::find(list.begin(), list.end(), value) != list.end(); };
    AudioDeviceSetup setup;
    setup.backend = d.backend;
    setup.inputDevice = d.inputDevice;
    setup.outputDevice = d.outputDevice;
    if (has(d.sampleRates, currentSampleRate))
        setup.sampleRate = currentSampleRate;
    else if (d.defaultSampleRate > 0.0)
        setup.sampleRate = d.defaultSampleRate;
    else
        setup.sampleRate = d.sampleRates.empty() ? currentSampleRate : d.sampleRates.front();
    if (has(d.bufferSizes, currentBufferSize))
        setup.bufferSize = currentBufferSize;
    else if (d.defaultBufferSize > 0)
        setup.bufferSize = d.defaultBufferSize;
    else
        setup.bufferSize = d.bufferSizes.empty() ? currentBufferSize : d.bufferSizes.front();
    return setup;
}

// ---- Enumeración de dispositivos ------------------------------------------------------------------------------------

const DeviceCatalog::Entry* DeviceCatalog::find(std::string_view backend) const noexcept
{
    for (const auto& e : entries)
        if (e.backend == backend)
            return &e;
    return nullptr;
}

const AudioDeviceInfo* DeviceCatalog::Entry::findDevice(std::string_view name) const noexcept
{
    for (const auto& d : devices)
        if (d.name == name)
            return &d;
    return nullptr;
}

DeviceScanner::DeviceScanner(Factory factory) : factory_(std::move(factory)), probeTimeoutMs_(kProbeTimeoutMs)
{
}

DeviceScanner::~DeviceScanner()
{
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        quit_ = true;
    }
    wake_.notify_all();
    if (worker_.joinable())
        worker_.join();
}

void DeviceScanner::publish(const std::function<void()>& mutate)
{
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        mutate();
    }
    revision_.fetch_add(1, std::memory_order_acq_rel);
}

bool DeviceScanner::enqueue(Request request, bool clearCatalog)
{
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (scanning_.load(std::memory_order_acquire))
            return false;
        if (request.detail)
        {
            const auto* entry = catalog_.find(request.name);
            if (entry == nullptr || !entry->scanned)
                return false;
        }
        if (clearCatalog)
        {
            catalog_ = {};
            currentBackend_.clear();
        }
        request_ = std::move(request);
        requested_ = true;
        scanning_.store(true, std::memory_order_release);
        if (!worker_.joinable())
            worker_ = std::thread([this] { workerLoop(); });
    }
    revision_.fetch_add(1, std::memory_order_acq_rel);
    wake_.notify_all();
    return true;
}

bool DeviceScanner::start()
{
    return enqueue(Request{false, {}}, true);
}

bool DeviceScanner::scanDetail(std::string_view backend)
{
    return enqueue(Request{true, std::string(backend)}, false);
}

DeviceCatalog DeviceScanner::catalog() const
{
    const std::lock_guard<std::mutex> lock(mutex_);
    return catalog_;
}

std::string DeviceScanner::currentBackend() const
{
    const std::lock_guard<std::mutex> lock(mutex_);
    return currentBackend_;
}

std::uint64_t DeviceScanner::describe(const AudioDeviceSetup& setup)
{
    std::uint64_t id = 0;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        id = describe_.id + 1;
        describe_ = {};
        describe_.id = id;
        describe_.status = DescribeStatus::Pending;
        describe_.setup = setup;
        describeStarted_ = std::chrono::steady_clock::now();
        describeRequested_ = true;
        if (!worker_.joinable())
            worker_ = std::thread([this] { workerLoop(); });
    }
    revision_.fetch_add(1, std::memory_order_acq_rel);
    wake_.notify_all();
    return id;
}

void DeviceScanner::cancelDescribe()
{
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        describe_.status = DescribeStatus::Idle;
        describe_.message.clear();
        describeRequested_ = false;
    }
    revision_.fetch_add(1, std::memory_order_acq_rel);
}

DescribeState DeviceScanner::describeState()
{
    bool expired = false;
    DescribeState copy;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (describe_.status == DescribeStatus::Pending)
        {
            const auto elapsed = std::chrono::steady_clock::now() - describeStarted_;
            if (elapsed >= std::chrono::milliseconds(probeTimeoutMs()))
            {
                describe_.status = DescribeStatus::TimedOut;
                const int ms = probeTimeoutMs();
                describe_.message = "El dispositivo no respondi\xC3\xB3 en " +
                                    (ms >= 1000 ? std::to_string(ms / 1000) + " s" : std::to_string(ms) + " ms");
                describeRequested_ = false;
                expired = true;
            }
        }
        copy = describe_;
    }
    if (expired)
        revision_.fetch_add(1, std::memory_order_acq_rel);
    return copy;
}

void DeviceScanner::runDescribe(IDeviceLister* lister, std::uint64_t id, const AudioDeviceSetup& setup)
{
    AudioDeviceDescription d;
    try
    {
        if (lister == nullptr)
            d.error = "No hay enumerador de dispositivos";
        else
            d = lister->describe(setup);
    }
    catch (const std::exception& e)
    {
        d.error = e.what();
    }
    catch (...)
    {
        d.error = "Error desconocido al describir";
    }
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (describe_.id != id || describe_.status != DescribeStatus::Pending)
            return; // sustituida, cancelada o vencida: la respuesta tardía se descarta
        describe_.description = d;
        if (d.error.empty())
        {
            describe_.status = DescribeStatus::Ok;
        }
        else
        {
            describe_.status = DescribeStatus::Failed;
            describe_.message = (deviceErrorText(d.error) == "desconectada" ? "Desconectada: " : "Error: ") + d.error;
        }
    }
    revision_.fetch_add(1, std::memory_order_acq_rel);
}

void DeviceScanner::workerLoop()
{
    std::unique_ptr<IDeviceLister> lister; // vive todo el hilo: se crea en la primera petición
    bool listerFailed = false;
    for (;;)
    {
        Request request;
        bool doScan = false;
        std::uint64_t describeId = 0;
        AudioDeviceSetup describeSetup;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this] { return requested_ || describeRequested_ || quit_; });
            if (quit_)
                break;
            if (describeRequested_) // lo que el usuario acaba de tocar va antes que una búsqueda
            {
                describeRequested_ = false;
                if (describe_.status == DescribeStatus::Pending)
                {
                    describeId = describe_.id;
                    describeSetup = describe_.setup;
                }
            }
            else
            {
                requested_ = false;
                request = request_;
                doScan = true;
            }
        }
        if (!lister && !listerFailed)
        {
            try
            {
                lister = factory_ ? factory_() : nullptr;
            }
            catch (...)
            {
                lister.reset();
            }
            listerFailed = lister == nullptr;
        }
        if (doScan)
            scanOnce(lister.get(), request);
        else if (describeId != 0)
            runDescribe(lister.get(), describeId, describeSetup);
        {
            // Si quedaba una búsqueda anotada mientras se describía, el predicado de espera la recoge.
            const std::lock_guard<std::mutex> lock(mutex_);
            if (quit_)
                break;
        }
    }
    if (lister && lister->leakOnShutdown())
        (void)lister.release(); // ver IDeviceLister::leakOnShutdown
}

void DeviceScanner::scanNames(IDeviceLister& lister, const std::string& backend)
{
    publish([&] { currentBackend_ = backend; });
    const auto names = lister.listDeviceNames(backend);
    publish(
        [&]
        {
            for (auto& e : catalog_.entries)
            {
                if (e.backend != backend)
                    continue;
                e.separate = names.separateInputsAndOutputs;
                e.inputs = names.inputs;
                e.outputs = names.outputs;
                e.defaultInput = names.defaultInput;
                e.defaultOutput = names.defaultOutput;
                e.devices.clear();
                // Mismo orden que el motor: salidas y después entradas que no son salida.
                const auto has = [](const std::vector<std::string>& list, const std::string& n)
                { return std::find(list.begin(), list.end(), n) != list.end(); };
                std::vector<std::string> all = names.outputs;
                for (const auto& n : names.inputs)
                    if (!has(all, n))
                        all.push_back(n);
                for (const auto& n : all)
                {
                    AudioDeviceInfo info;
                    info.backend = backend;
                    info.name = n;
                    info.isInput = has(names.inputs, n);
                    info.isOutput = has(names.outputs, n);
                    e.devices.push_back(std::move(info));
                }
                e.described = 0;
                e.detailed = false;
                e.scanned = true;
            }
        });
}

void DeviceScanner::scanDetailOf(IDeviceLister& lister, const std::string& backend)
{
    std::vector<AudioDeviceInfo> targets;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (const auto* entry = catalog_.find(backend))
            targets = entry->devices;
        currentBackend_ = backend;
    }
    revision_.fetch_add(1, std::memory_order_acq_rel);
    for (std::size_t i = 0; i < targets.size(); ++i)
    {
        // Una descripción que el usuario acaba de pedir no espera a que acabe toda la lista.
        std::uint64_t describeId = 0;
        AudioDeviceSetup describeSetup;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            if (quit_)
                return;
            if (describeRequested_)
            {
                describeRequested_ = false;
                if (describe_.status == DescribeStatus::Pending)
                {
                    describeId = describe_.id;
                    describeSetup = describe_.setup;
                }
            }
        }
        if (describeId != 0)
            runDescribe(&lister, describeId, describeSetup);

        const auto& target = targets[i];
        AudioDeviceSetup setup;
        setup.backend = backend;
        if (target.isInput)
            setup.inputDevice = target.name;
        if (target.isOutput)
            setup.outputDevice = target.name;
        AudioDeviceDescription d;
        try
        {
            d = lister.describe(setup);
        }
        catch (const std::exception& e)
        {
            d.error = e.what();
        }
        publish(
            [&]
            {
                for (auto& e : catalog_.entries)
                {
                    if (e.backend != backend || i >= e.devices.size() || e.devices[i].name != target.name)
                        continue;
                    auto& info = e.devices[i];
                    info.inputNames = d.inputNames;
                    info.outputNames = d.outputNames;
                    info.sampleRates = d.sampleRates;
                    info.bufferSizes = d.bufferSizes;
                    info.defaultSampleRate = d.defaultSampleRate;
                    info.defaultBufferSize = d.defaultBufferSize;
                    info.error = d.error;
                    ++e.described;
                    e.detailed = e.described >= static_cast<int>(e.devices.size());
                }
            });
    }
}

void DeviceScanner::scanOnce(IDeviceLister* lister, const Request& request)
{
    try
    {
        if (lister == nullptr)
        {
            publish([&] { catalog_.error = "No hay enumerador de dispositivos"; });
        }
        else if (request.detail)
        {
            scanDetailOf(*lister, request.name);
        }
        else
        {
            const auto backends = lister->listBackends();
            publish(
                [&]
                {
                    catalog_.entries.clear();
                    for (const auto& b : backends)
                    {
                        DeviceCatalog::Entry entry;
                        entry.backend = b;
                        catalog_.entries.push_back(std::move(entry));
                    }
                });
            for (const auto& backend : backends)
                scanNames(*lister, backend);
        }
    }
    catch (const std::exception& e)
    {
        publish([&] { catalog_.error = std::string("Error al enumerar: ") + e.what(); });
    }
    catch (...)
    {
        publish([&] { catalog_.error = "Error desconocido al enumerar"; });
    }
    publish([&] { currentBackend_.clear(); });
    scanning_.store(false, std::memory_order_release);
    revision_.fetch_add(1, std::memory_order_acq_rel);
}

// ---- Enumerador real ------------------------------------------------------------------------------------------------

namespace
{
/// COM (apartamento de un solo hilo, como el hilo principal de JUCE) en el hilo que enumera: los drivers ASIO lo
/// necesitan y en un apartamento multihilo no se pueden crear. No se deshace: el hilo vive hasta cerrar la app.
struct ScopedComApartment
{
#ifdef _WIN32
    ScopedComApartment()
    {
        (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    }
#endif
};

class AudioEngineLister final : public IDeviceLister
{
public:
    AudioEngineLister() : engine_(createAudioEngine())
    {
    }
    std::vector<std::string> listBackends() override
    {
        return engine_->listBackends();
    }
    AudioBackendDevices listDeviceNames(std::string_view backend) override
    {
        return engine_->listDeviceNames(backend); // sin cargar drivers (WS-022)
    }
    AudioDeviceDescription describe(const AudioDeviceSetup& setup) override
    {
        // La descripción corre en el hilo de dispositivos del motor con su propio plazo (probeAsync); aquí sólo se
        // espera a que se entregue, sin pasar de ese plazo. Nunca se abre el dispositivo.
        std::optional<DeviceProbeResult> got;
        const auto id = engine_->probeAsync(setup, [&got](const DeviceProbeResult& r) { got = r; });
        if (id == 0)
            return engine_->describeDevice(setup);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kProbeTimeoutMs + 500);
        while (!got && std::chrono::steady_clock::now() < deadline)
        {
            engine_->pumpProbes();
            if (!got)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        if (!got)
        {
            (void)engine_->cancelProbe(id);
            AudioDeviceDescription timedOut;
            timedOut.backend = setup.backend;
            timedOut.error = "el dispositivo no respondi\xC3\xB3 a tiempo";
            return timedOut;
        }
        auto description = std::move(got->description);
        if (got->status == ProbeStatus::TimedOut && description.error.empty())
            description.error = "el dispositivo no respondi\xC3\xB3 a tiempo";
        return description;
    }
    bool leakOnShutdown() const noexcept override
    {
        return true;
    }

private:
    ScopedComApartment com_; ///< se declara primero: se destruye el último
    std::unique_ptr<AudioEngine> engine_;
};
} // namespace

std::unique_ptr<IDeviceLister> makeAudioEngineLister()
{
    return std::make_unique<AudioEngineLister>();
}

std::shared_ptr<DeviceScanner> makeDeviceScanner()
{
    return std::make_shared<DeviceScanner>(makeAudioEngineLister);
}
} // namespace backlinedsp::ui
