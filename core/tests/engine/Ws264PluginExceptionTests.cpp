// WS-264 (a): una excepción de un plugin en el hilo main del motor ya no escapa de Engine::pump(). Capa 1: barrera en
// cada llamada al plugin (texto de reserva, aviso `plugin.exception` una vez por instancia y operación). Capa 2:
// barrera por orden (`result` `internal`, el audio queda igual que el modelo). Motor real con el plugin de prueba de
// FaultyPluginFormat.h y el simulado en tiempo real envuelto por una sonda (patrón de Ws260e4ObserverTests.cpp): el
// hilo del test es main y NINGÚN test pone try alrededor de pump(): una excepción que escape hace fallar el caso.
// Carpetas de datos en `build/tmp-ws-264/`. Nombres de TEST_CASE en ASCII; sin plugins, ventanas ni dispositivos
// reales.

#include "../protocol/Ws025Support.h"
#include "../support/ScopedTestThread.h"
#include "FaultyPluginFormat.h"
#include "Ws260TestModule.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/audio/UrgentPanic.h"
#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/control/MidiInput.h"
#include "backlinedsp/edition/EngineExtension.h"
#include "engine/AudioHost.h"               // ronda 2 (H3): AudioHost con un catálogo de prueba
#include "engine/UrgentPanicConfirmation.h" // parte b: confirmación del pánico urgente
#include "plugins/JucePluginInstance.h"     // parte b: el temporizador de una instancia JUCE real
#include "plugins/ParamProjection.h"
#include "protocol/Env.h"

#include <juce_audio_processors/juce_audio_processors.h> // parte b: procesador de prueba
#include <juce_osc/juce_osc.h>                           // OSC real por loopback (como ControlEngineTests.cpp)

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace
{
using Factory = std::function<std::vector<std::unique_ptr<EngineModule>>()>;
using Tweak = std::function<void(EngineOptions&, const fs::path& dataDirectory)>;
using Clock = std::chrono::steady_clock;

constexpr float kInputLevel = 0.5f;  ///< entrada constante del simulado
constexpr float kRecallValue = 0.8f; ///< pl1/1 en sn1
constexpr float kStepValue = 0.7f;   ///< pl1/1 en sn2
constexpr float kMinus20 = kInputLevel * 0.1f;
constexpr float kMinus6 = kInputLevel * 0.501187f;

/// Carpeta de datos propia del caso, dentro de `build/tmp-ws-264/`; BACKLINEDSP_DATA_DIR apunta a ella mientras viva.
class Scratch
{
public:
    Scratch()
    {
        static std::atomic<int> counter{0};
        path = fs::path(BACKLINEDSP_TEST_SCRATCH_264) /
               ("a-" + std::to_string(Clock::now().time_since_epoch().count()) + "-" + std::to_string(counter++));
        fs::create_directories(path);
        previous_ = getEnv("BACKLINEDSP_DATA_DIR");
        setEnv("BACKLINEDSP_DATA_DIR", path.string());
    }

    ~Scratch()
    {
        if (previous_.empty())
            unsetEnv("BACKLINEDSP_DATA_DIR");
        else
            setEnv("BACKLINEDSP_DATA_DIR", previous_);
        std::error_code ec;
        fs::remove_all(path, ec); // la creo yo, dentro de build/tmp-ws-264/
    }

    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;

    fs::path path;

private:
    std::string previous_;
};

/// Sonda entre el motor de audio y el renderer: picos de las salidas 1 y 2 (y el mínimo desde arm()).
/// @thread render(): audio (sin asignar ni bloquear); el resto, main
class ProbeRenderer final : public AudioRenderer
{
public:
    void prepareToRender(const RenderSpec& spec) override
    {
        if (auto* renderer = inner.load())
            renderer->prepareToRender(spec);
    }

    void render(const DeviceBlock& block) noexcept override
    {
        if (auto* renderer = inner.load(std::memory_order_acquire))
            renderer->render(block);
        for (int c = 0; c < 2; ++c)
        {
            float peak = 0.0f;
            if (block.numOutputs > c && block.outputs[c] != nullptr)
                for (int i = 0; i < block.numSamples; ++i)
                    peak = std::max(peak, std::fabs(block.outputs[c][i]));
            lastPeak[c].store(peak, std::memory_order_relaxed);
            if (armed.load(std::memory_order_acquire))
            {
                float low = minPeak[c].load(std::memory_order_relaxed);
                while (peak < low && !minPeak[c].compare_exchange_weak(low, peak, std::memory_order_relaxed))
                {
                }
            }
        }
        blocks.fetch_add(1, std::memory_order_relaxed);
    }

    void releaseRender() override
    {
        if (auto* renderer = inner.load())
            renderer->releaseRender();
    }

    void arm()
    {
        minPeak[0].store(10.0f);
        minPeak[1].store(10.0f);
        armed.store(true, std::memory_order_release);
    }

    std::atomic<AudioRenderer*> inner{nullptr};
    std::atomic<float> lastPeak[2]{0.0f, 0.0f};
    std::atomic<float> minPeak[2]{10.0f, 10.0f};
    std::atomic<bool> armed{false};
    std::atomic<std::uint64_t> blocks{0};
};

/// AudioEngine que delega en el simulado y mete la sonda entre el motor y el renderer.
class ProbingAudioEngine final : public AudioEngine
{
public:
    ProbingAudioEngine(std::unique_ptr<AudioEngine> inner, ProbeRenderer& probe, bool refuseOpen = false)
        : inner_(std::move(inner)), probe_(probe), refuseOpen_(refuseOpen)
    {
    }

    std::vector<std::string> listBackends() override
    {
        return inner_->listBackends();
    }
    std::vector<AudioDeviceInfo> listDevices(std::string_view backend) override
    {
        return inner_->listDevices(backend);
    }
    AudioBackendDevices listDeviceNames(std::string_view backend) override
    {
        return inner_->listDeviceNames(backend);
    }
    AudioDeviceDescription describeDevice(const AudioDeviceSetup& setup) override
    {
        return inner_->describeDevice(setup);
    }
    ProbeId probeAsync(const AudioDeviceSetup& setup, DeviceProbeCallback callback) override
    {
        return inner_->probeAsync(setup, std::move(callback));
    }
    bool cancelProbe(ProbeId id) override
    {
        return inner_->cancelProbe(id);
    }
    std::size_t pumpProbes() override
    {
        return inner_->pumpProbes();
    }
    OpenResult open(const AudioDeviceSetup& setup) override
    {
        if (refuseOpen_) // ronda 2 (H1): sin dispositivo el grafo no arranca y un recall se aplica en main
            return OpenResult{false, "el test no abre el dispositivo", {}};
        return inner_->open(setup);
    }
    void close() override
    {
        inner_->close();
    }
    void setRenderer(AudioRenderer* renderer) override
    {
        if (renderer != nullptr)
        {
            probe_.inner.store(renderer, std::memory_order_release);
            inner_->setRenderer(&probe_);
        }
        else
        {
            inner_->setRenderer(nullptr);
            probe_.inner.store(nullptr, std::memory_order_release);
        }
    }
    AudioEngineStatus status() const override
    {
        return inner_->status();
    }
    void resetCounters() override
    {
        inner_->resetCounters();
    }
    std::size_t takeXrunCuts(std::vector<XrunCut>& out) override
    {
        return inner_->takeXrunCuts(out);
    }
    void setListener(AudioEngineListener* listener) override
    {
        inner_->setListener(listener);
    }
    MeterSource& physicalMeters() override
    {
        return inner_->physicalMeters();
    }
    bool hasControlPanel() const override
    {
        return inner_->hasControlPanel();
    }
    void showControlPanel() override
    {
        inner_->showControlPanel();
    }

private:
    std::unique_ptr<AudioEngine> inner_;
    ProbeRenderer& probe_;
    bool refuseOpen_ = false;
};

/// Sesión del caso: ch1 (entrada 1 -> salida 1) con pl1 (el plugin de prueba, 0,2) y un envío nd1 al bus ch3 a -6 dB;
/// ch2 (2 -> 2); bus ch3 (-> 3). sn1 (disparo PC 0 del canal 1): ch1 y ch2 a -20 dB, nd1 a -10 dB y pl1/1 a 0,8. sn2:
/// ch1 a -6 dB, ch2 a 0 dB y pl1/1 a 0,7. Sin snapshot activo.
SessionModel faultySession()
{
    SessionModel session;
    session.id = "ws264-a";
    session.name = "WS-264 a";
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 256;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    for (std::uint32_t id = 1; id <= 2; ++id)
    {
        ChannelModel channel;
        channel.id = ChannelId{id};
        channel.name = "Canal " + std::to_string(id);
        channel.color = "#E0A030";
        channel.in = {static_cast<int>(id)};
        channel.out = {static_cast<int>(id)};
        session.channels.push_back(channel);
    }
    ChannelModel bus;
    bus.id = ChannelId{3};
    bus.name = "Bus";
    bus.color = "#A060E0";
    bus.kind = ChannelKind::Bus;
    bus.busWidth = 1;
    bus.out = {3};
    session.channels.push_back(bus);
    SendModel send;
    send.id = makeNodeId(NodeSpace::Host, 1); // "nd1"
    send.toBus = ChannelId{3};
    send.gainDb = -6.0f;
    session.channels.front().sends.push_back(send);
    session.channels.front().chain = {PluginId{1}};
    session.plugins.push_back(faultyPluginModel(1));

    Snapshot sn1;
    sn1.id = SnapshotId{1};
    sn1.name = "Bajo";
    sn1.trigger = MidiProgramChange{1, 0};
    sn1.channels = {{ChannelId{1}, -20.0f, false, {}}, {ChannelId{2}, -20.0f, false, {}}};
    sn1.plugins = {SnapshotPlugin{PluginId{1}, false, {{ParamId{1}, kRecallValue}}, {}}};
    sn1.sends = {{makeNodeId(NodeSpace::Host, 1), -10.0f, false, {}}};
    Snapshot sn2;
    sn2.id = SnapshotId{2};
    sn2.name = "Alto";
    sn2.channels = {{ChannelId{1}, -6.0f, false, {}}, {ChannelId{2}, 0.0f, false, {}}};
    sn2.plugins = {SnapshotPlugin{PluginId{1}, false, {{ParamId{1}, kStepValue}}, {}}};
    session.snapshots = {sn1, sn2};
    session.nextId = {4, 2, 3, 2};
    return session;
}

/// Motor real con `session`, el plugin de prueba (plan `plan`), los módulos de `factory` y un cliente local
/// conectado. El hilo del test es main: start(), pump() y stop() se llaman desde aquí.
class Rig
{
public:
    Rig(const SessionModel& session, std::shared_ptr<FaultPlan> planIn, Factory factory = {}, const Tweak& tweak = {},
        bool openDevice = true)
        : plan(std::move(planIn))
    {
        sessionFile = scratch.path / "ws264.backline";
        REQUIRE(saveSessionFile(sessionFile, session, false).ok);
        writeFaultyCatalog(scratch.path);
        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = sessionFile;
        options.firstPort = testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.reopenLastSession = false;
        options.autosave = false;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = fs::path{};
        options.midiInbox = inbox;
        options.foregroundGuardian = false; // ningún gancho de primer plano: el host de editores no abre ventanas
        if (factory)
            options.modules = std::move(factory);
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = [this, openDevice]
        {
            audio_detail::SimulatedAudioOptions simulated;
            simulated.inputs = 2;
            simulated.outputs = 3;
            simulated.realtime = true;
            simulated.input = [](int, std::int64_t) { return kInputLevel; };
            return std::make_unique<ProbingAudioEngine>(audio_detail::createSimulatedAudioEngine(simulated), probe,
                                                        !openDevice);
        };
        options.pluginFormats = [shared = plan]
        {
            std::vector<std::unique_ptr<PluginFormat>> formats;
            formats.push_back(std::make_unique<FaultyFormat>(shared));
            return formats;
        };
        if (tweak)
            tweak(options, scratch.path);
        engine = createEngine(options);
        const auto started = engine->start();
        REQUIRE(started.ok);
        const auto discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
        EngineClient::Options clientOptions;
        clientOptions.port = started.port;
        clientOptions.token = discovery->token;
        clientOptions.kind = ClientKind::Cli;
        std::atomic<bool> done{false};
        bool connected = false;
        test::ScopedTestThread connector(
            [&]
            {
                connected = client.connect(clientOptions, 5s);
                done = true;
            });
        const auto deadline = Clock::now() + 10s;
        while (!done && Clock::now() < deadline)
            pumpOnce(false);
        connector.join();
        REQUIRE(connected);
    }

    ~Rig()
    {
        stop();
    }

    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    void stop()
    {
        client.close();
        if (engine)
            engine->stop();
    }

    /// Un pump de main (sin try: lo que escape hace fallar el caso) y lo que haya llegado al cliente.
    void pumpOnce(bool read = true)
    {
        engine->pump();
        juce.runFor(1);
        if (read)
            while (auto message = client.receive(0ms))
            {
                all.push_back(*message);
                seen_.push_back(std::move(*message));
            }
    }

    void pumpFor(std::chrono::milliseconds duration)
    {
        const auto deadline = Clock::now() + duration;
        while (Clock::now() < deadline)
            pumpOnce();
    }

    bool pumpUntil(const std::function<bool()>& done, std::chrono::milliseconds timeout = 5s)
    {
        const auto deadline = Clock::now() + timeout;
        while (!done())
        {
            if (Clock::now() >= deadline)
                return false;
            pumpOnce();
        }
        return true;
    }

    /// Manda `command` y bombea hasta su `result`.
    Result call(const Command& command)
    {
        seen_.clear();
        const auto id = client.sendCommand(command);
        const auto deadline = Clock::now() + 10s;
        while (Clock::now() < deadline)
        {
            pumpOnce();
            for (const auto& message : seen_)
                if (const auto* result = std::get_if<Result>(&message); result && result->requestId == id)
                {
                    const Result copy = *result;
                    pumpFor(50ms); // los avisos del audio salen en la misma vuelta, tras el `result`
                    return copy;
                }
        }
        FAIL("sin result para el comando");
        return {};
    }

    json state()
    {
        seen_.clear();
        const auto id = client.sendCommand(StateGet{});
        const auto deadline = Clock::now() + 10s;
        while (Clock::now() < deadline)
        {
            pumpOnce();
            for (std::size_t i = 0; i < seen_.size(); ++i)
                if (const auto* result = std::get_if<Result>(&seen_[i]); result && result->requestId == id)
                    for (std::size_t j = 0; j < i; ++j)
                        if (const auto* full = std::get_if<StateFull>(&seen_[j]))
                            return json::parse(full->state);
        }
        FAIL("state.get no devolvio state.full");
        return {};
    }

    /// Los avisos del informe de diagnóstico (el anillo del motor).
    json diagnosticsNotices()
    {
        const auto result = call(DiagnosticsReport{"json", true});
        REQUIRE(result.ok);
        const auto report = json::parse(json::parse(result.data)["text"].get<std::string>());
        return report["notices"];
    }

    /// Avisos `code` (y `reason`, si se da) que llegaron al cliente desde que arrancó.
    std::vector<Notice> notices(const std::string& code, const std::string& reason = {}) const
    {
        std::vector<Notice> out;
        for (const auto& message : all)
            if (const auto* notice = std::get_if<Notice>(&message))
                if (notice->code == code && (reason.empty() || notice->reason == reason))
                    out.push_back(*notice);
        return out;
    }

    bool waitReady()
    {
        return pumpUntil([&] { return state()["plugins"]["pl1"]["instance"] == "ready"; }, 10s) &&
               pumpUntil([&] { return probe.blocks.load() > 20; }, 10s);
    }

    /// El pico de la salida `output` (0 o 1) llega a `level` (± 0,005) antes de `timeout`.
    bool waitLevel(int output, float level, std::chrono::milliseconds timeout = 3s)
    {
        return pumpUntil([&] { return std::fabs(probe.lastPeak[output].load() - level) < 0.005f; }, timeout);
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el último en destruirse
    Scratch scratch;
    ProbeRenderer probe; ///< antes que el motor: el motor la usa hasta destruirse
    std::shared_ptr<FaultPlan> plan;
    std::shared_ptr<MidiInbox> inbox = std::make_shared<MidiInbox>(64);
    fs::path sessionFile;
    std::unique_ptr<Engine> engine;
    EngineClient client;
    std::vector<ServerMessage> all; ///< todo lo que llegó al cliente

private:
    std::vector<ServerMessage> seen_;
};

int countCode(const json& notices, const std::string& code, const std::string& reason = {})
{
    int total = 0;
    for (const auto& notice : notices)
        if (notice["code"] == code && (reason.empty() || notice["reason"] == reason))
            ++total;
    return total;
}

float gainOf(const json& state, const std::string& channel)
{
    return state["channels"][channel]["gainDb"].get<float>();
}

float sendGainOf(const json& state, const std::string& channel)
{
    return state["channels"][channel]["sends"].at(0)["gainDb"].get<float>();
}

const json& levelParam(const json& state)
{
    return state["plugins"]["pl1"]["params"]["1"];
}

bool near(const json& value, float expected)
{
    return std::fabs(value.get<double>() - static_cast<double>(expected)) < 1e-6;
}

ProbeOptions opts(const std::string& id)
{
    ProbeOptions options;
    options.id = id;
    return options;
}

/// `test.probe` observando el motor (onSnapshotRecalled).
Factory observer(const std::shared_ptr<ProbeLog>& log)
{
    return [log]
    {
        std::vector<std::unique_ptr<EngineModule>> modules;
        modules.push_back(std::make_unique<TestObserverModule>(opts("test.probe"), log));
        return modules;
    };
}

/// `test.probe` que quita ch2 de cada recall (RecallShaper).
Factory dropCh2(const std::shared_ptr<ProbeLog>& log)
{
    return [log]
    {
        ShapeOptions shape;
        shape.dropChannels = {ChannelId{2}};
        std::vector<std::unique_ptr<EngineModule>> modules;
        modules.push_back(std::make_unique<TestShaperModule>(opts("test.probe"), log, shape));
        return modules;
    };
}

/// `snapshots` de un archivo de sesión guardado.
json savedSnapshots(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    REQUIRE(in.good());
    return json::parse(in)["snapshots"];
}

/// Comprueba el único aviso `plugin.exception` de `reason`: al cliente y en el informe, warning, con la etiqueta.
void checkSingleException(Rig& e, const std::string& reason, const std::string& consequence = {})
{
    const auto sent = e.notices("plugin.exception");
    REQUIRE(sent.size() == 1);
    CHECK(sent.front().level == NoticeLevel::Warning);
    CHECK(sent.front().reason == reason);
    // WS-264 (c1): aviso corto, con el nombre del catálogo y sin `plN`, formato ni detalle de la excepción.
    CHECK(sent.front().message.rfind("Faulty dio un error interno al ", 0) == 0);
    CHECK(sent.front().message.find("pl1") == std::string::npos);
    CHECK(sent.front().message.find('(') == std::string::npos);
    CHECK(sent.front().message.find("ws264") == std::string::npos);
    if (!consequence.empty())
        CHECK(sent.front().message.find(consequence) != std::string::npos);
    const auto report = e.diagnosticsNotices();
    CHECK(countCode(report, "plugin.exception") == 1);
    CHECK(countCode(report, "plugin.exception", reason) == 1);
}
} // namespace

// --- Capa 1 sin motor: la proyección de parámetros --------------------------------------------------------------

TEST_CASE("ws264 projectParameters: a throwing valueToText gets the fallback text and is counted", "[ws264]")
{
    auto plan = std::make_shared<FaultPlan>();
    FaultyParameterModel model(plan);
    plan->valueToText = -1;
    plugins_detail::ProjectionTextFailures failures;
    const auto projected = plugins_detail::projectParameters(model, &failures);
    REQUIRE(projected.size() == 1);
    CHECK(projected.front().id == ParamId{1});
    CHECK(projected.front().value == kFaultyDefault);
    CHECK(projected.front().text == "0.200");
    CHECK(failures.count == 1);
    CHECK(failures.firstError == "ws264 valueToText");
    CHECK(plugins_detail::projectParameters(model).front().text == "0.200"); // sin contador, igual
    plan->valueToText = 0;
    plugins_detail::ProjectionTextFailures none;
    CHECK(plugins_detail::projectParameters(model, &none).front().text == "20 %");
    CHECK(none.count == 0);
    CHECK(none.firstError.empty());
}

// --- CA-a1: recall del cliente con un plugin que lanza al dar el texto ---------------------------------------------

TEST_CASE("ws264 recall text throws: result ok, the whole scene reaches model and audio, one plugin.exception",
          "[ws264][audio]")
{
    auto plan = std::make_shared<FaultPlan>();
    auto log = std::make_shared<ProbeLog>();
    Rig e(faultySession(), plan, observer(log));
    REQUIRE(e.waitReady());
    REQUIRE(e.waitLevel(0, kInputLevel, 5s));
    REQUIRE(e.waitLevel(1, kInputLevel, 5s));
    REQUIRE(e.state()["session"]["dirty"] == false);

    plan->valueToText = -1; // siempre, con cualquier valor
    const auto result = e.call(SnapshotRecall{SnapshotId{1}});
    CHECK(result.ok);
    CHECK(plan->thrown.load() >= 1);

    // Audio: los dos canales a -20 dB y el plugin con el valor del snapshot.
    CHECK(e.waitLevel(0, kMinus20));
    CHECK(e.waitLevel(1, kMinus20));
    CHECK(e.pumpUntil([&] { return plan->processedValue.load() == kRecallValue; }, 3s));

    // Modelo: la escena entera, el texto de reserva y la sesión sucia.
    const auto state = e.state();
    CHECK(gainOf(state, "ch1") == -20.0f);
    CHECK(gainOf(state, "ch2") == -20.0f);
    CHECK(sendGainOf(state, "ch1") == -10.0f);
    CHECK(state["activeSnapshot"] == "sn1");
    CHECK(state["session"]["dirty"] == true);
    CHECK(near(levelParam(state)["value"], kRecallValue));
    CHECK(levelParam(state)["text"] == "0.800");
    checkSingleException(e, "valueToText", "El recall se aplicó entero");
    CHECK(log->count("snapshotRecalled:sn1") == 1);
    // Demostración (08-funcionamiento, con -s): lo que recibió el cliente.
    WARN("snapshot.recall sn1 -> result ok="
         << result.ok << " revision=" << result.revision << " | notice plugin.exception (reason "
         << e.notices("plugin.exception").front().reason << "): " << e.notices("plugin.exception").front().message);

    // Con la trampa puesta: param.set (texto de reserva) y otro recall; ningún aviso más.
    REQUIRE(e.call(ParamSet{PluginId{1}, ParamId{1}, 0.3f}).ok);
    CHECK(levelParam(e.state())["text"] == "0.300");
    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    CHECK(e.pumpUntil([&] { return plan->processedValue.load() == kRecallValue; }, 3s));
    CHECK(log->count("snapshotRecalled:sn1") == 2);
    CHECK(e.notices("plugin.exception").size() == 1);
    CHECK(plan->thrown.load() >= 3);

    // El motor sigue atendiendo.
    ChannelSet set;
    set.channelId = ChannelId{2};
    set.gainDb = -3.0f;
    CHECK(e.call(set).ok);
    CHECK(gainOf(e.state(), "ch2") == -3.0f);
}

// --- CA-a2: el mismo recall sin cliente que espere `result` (MIDI, OSC, paso de cue) -------------------------------

TEST_CASE("ws264 recall text throws without client: Program Change, OSC and cue step recall the whole scene",
          "[ws264][audio]")
{
    auto plan = std::make_shared<FaultPlan>();
    auto log = std::make_shared<ProbeLog>();
    auto session = faultySession();
    ControlAction step;
    step.kind = ControlActionKind::StepSnapshot;
    step.step = 1;
    const auto source = parseMidiSource("note:1:37");
    REQUIRE(source.has_value());
    session.control.bindings = {{1, *source, step, "Siguiente"}};
    session.control.nextBindingId = 2;
    session.control.osc.enabled = true;
    session.control.osc.inPort = 0; // efímero
    Rig e(session, plan, observer(log));
    REQUIRE(e.waitReady());
    REQUIRE(e.waitLevel(0, kInputLevel, 5s));
    const auto initial = e.state();
    REQUIRE(initial["control"]["oscOpen"] == true);
    const auto port = initial["control"]["oscPort"].get<int>();
    REQUIRE(port > 0);
    juce::OSCSender sender;
    REQUIRE(sender.connect("127.0.0.1", port));

    plan->valueToText = -1;
    const auto expectScene = [&](const std::string& id, float value, float ch1Level)
    {
        CAPTURE(id);
        CHECK(e.pumpUntil([&] { return plan->processedValue.load() == value; }, 3s));
        CHECK(e.waitLevel(0, ch1Level));
        const auto state = e.state();
        CHECK(state["activeSnapshot"] == id);
        CHECK(near(levelParam(state)["value"], value));
        CHECK(levelParam(state)["text"] == (value == kRecallValue ? "0.800" : "0.700"));
        CHECK(state["control"]["lastError"].is_null());
    };

    // MIDI: Program Change 0 del canal 1 (disparo de sn1).
    REQUIRE(e.inbox->push({MidiKind::ProgramChange, 1, 0, 0}));
    REQUIRE(e.pumpUntil([&] { return log->count("snapshotRecalled:sn1") == 1; }));
    expectScene("sn1", kRecallValue, kMinus20);
    // OSC: recall de sn2.
    REQUIRE(sender.send(juce::OSCMessage("/ws/snapshot/recall", 2)));
    REQUIRE(e.pumpUntil([&] { return log->count("snapshotRecalled:sn2") == 1; }));
    expectScene("sn2", kStepValue, kMinus6);
    // OSC: paso de cue (+1 desde sn2 da la vuelta a sn1).
    REQUIRE(sender.send(juce::OSCMessage("/ws/snapshot/step", 1)));
    REQUIRE(e.pumpUntil([&] { return log->count("snapshotRecalled:sn1") == 2; }));
    expectScene("sn1", kRecallValue, kMinus20);
    // MIDI: paso de cue por binding (nota 37 del canal 1, +1 desde sn1 = sn2).
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 37, 100}));
    REQUIRE(e.pumpUntil([&] { return log->count("snapshotRecalled:sn2") == 2; }));
    expectScene("sn2", kStepValue, kMinus6);
    (void)sender.disconnect();

    CHECK(plan->thrown.load() >= 4); // la trampa saltó en cada recall
    checkSingleException(e, "valueToText");
}

// --- CA-a3: fallo del host a mitad del recall (capa 2) --------------------------------------------------------------

TEST_CASE("ws264 host exception mid recall repairs audio: internal result and the audio follows the model",
          "[ws264][audio]")
{
    for (const bool shaped : {false, true})
    {
        CAPTURE(shaped);
        auto plan = std::make_shared<FaultPlan>();
        auto log = std::make_shared<ProbeLog>();
        Rig e(faultySession(), plan, shaped ? dropCh2(log) : observer(log));
        REQUIRE(e.waitReady());
        REQUIRE(e.waitLevel(0, kInputLevel, 5s));
        REQUIRE(e.waitLevel(1, kInputLevel, 5s));
        e.pumpFor(200ms);
        const auto before = e.state();

        // La costura `find` deja pasar la línea base del recall por diferencias y lanza al montar el plan, cuando el
        // editor de sesión ya aplicó el recall al modelo.
        plan->findSkips = 1;
        plan->find = 1;
        e.probe.arm();
        const auto result = e.call(SnapshotRecall{SnapshotId{1}});
        CHECK_FALSE(result.ok);
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::Internal);
        CHECK(result.error->message.find("snapshot.recall") != std::string::npos);
        const auto details = json::parse(result.error->details.empty() ? "{}" : result.error->details);
        CHECK(details.value("command", "") == "snapshot.recall");
        CHECK(details.value("detail", "").find("ws264 find (host)") != std::string::npos);
        CHECK(plan->find.load() == 0); // lanzó
        WARN("snapshot.recall sn1 (shaped=" << shaped << ") -> result ok=" << result.ok << " code=internal message=\""
                                            << result.error->message << "\" details=" << result.error->details);

        // El audio, igual que el modelo: ch1 a -20 dB y el parámetro con el valor del snapshot.
        CHECK(e.waitLevel(0, kMinus20));
        CHECK(e.pumpUntil([&] { return plan->processedValue.load() == kRecallValue; }, 3s));
        if (shaped)
        {
            e.pumpFor(200ms);
            CHECK(std::fabs(e.probe.lastPeak[1].load() - kInputLevel) < 0.005f);
            CHECK(e.probe.minPeak[1].load() > kInputLevel - 0.01f); // ch2, quitado del recall: ni un bloque abajo
        }
        else
            CHECK(e.waitLevel(1, kMinus20));
        const auto after = e.state();
        CHECK(gainOf(after, "ch1") == -20.0f);
        CHECK(gainOf(after, "ch2") == (shaped ? 0.0f : -20.0f));
        CHECK(after["activeSnapshot"] == "sn1");
        CHECK(after["session"]["dirty"] == true);
        CHECK(after["snapshots"] == before["snapshots"]); // el publicado, intacto
        CHECK(log->count("snapshotRecalled:sn1") == 0);   // sin enganche
        const auto report = e.diagnosticsNotices();
        int internal = 0;
        for (const auto& notice : report)
            if (notice["code"] == "internal" &&
                notice["message"].get<std::string>().find("snapshot.recall") != std::string::npos)
                ++internal;
        CHECK(internal == 1);
        if (shaped)
        {
            const auto saved = e.scratch.path / "tras-la-excepcion.backline";
            REQUIRE(e.call(SessionSave{pathText(saved)}).ok);
            CHECK(savedSnapshots(saved) == savedSnapshots(e.sessionFile)); // el guardado, intacto
        }

        // Y el motor sigue: el mismo recall, sin trampa, sale bien con el enganche una vez.
        REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
        CHECK(log->count("snapshotRecalled:sn1") == 1);
        CHECK(e.notices("plugin.exception").empty());
    }
}

// --- CA-a4: tanda MIDI con un recall que falla, un mute y el pedal de pánico ----------------------------------------

TEST_CASE("ws264 midi batch continues: the mute applies and the urgent panic is acknowledged after a failed recall",
          "[ws264][audio]")
{
    auto plan = std::make_shared<FaultPlan>();
    auto session = faultySession();
    ControlAction mute;
    mute.kind = ControlActionKind::SetMute;
    mute.channel = ChannelId{2};
    ControlAction panic;
    panic.kind = ControlActionKind::Panic;
    session.control.bindings = {{1, *parseMidiSource("note:1:38"), mute, "Mute ch2"},
                                {2, *parseMidiSource("note:1:40"), panic, "Pedal"}};
    session.control.nextBindingId = 3;
    Rig e(session, plan);
    REQUIRE(e.waitReady());
    REQUIRE(e.waitLevel(0, kInputLevel, 5s));
    e.pumpFor(100ms); // ControlService publica los disparadores del pedal
    const UrgentPanic* urgent = e.inbox->urgentPanic();
    REQUIRE(urgent != nullptr);
    const auto requested = urgent->requested();
    REQUIRE(urgent->acknowledged() == requested);

    // Una sola lectura: el recall de sn1 (falla la costura del host), el mute de ch2 y el pedal.
    plan->findSkips = 1;
    plan->find = 1;
    const auto from = e.all.size();
    REQUIRE(e.inbox->push({MidiKind::ProgramChange, 1, 0, 0}));
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 38, 100}));
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 40, 100}));
    e.pumpOnce();
    CHECK(plan->find.load() == 0); // el recall lanzó
    CHECK(urgent->requested() == requested + 1);
    CHECK(urgent->acknowledged() == urgent->requested()); // pánico confirmado pese al fallo anterior
    e.pumpFor(100ms);

    const auto state = e.state();
    CHECK(state["channels"]["ch2"]["mute"] == true); // el resto de la tanda se aplicó
    CHECK(gainOf(state, "ch1") == -20.0f);
    CHECK(state["engine"]["panic"]["on"] == true);
    // El error del recall se publicó en `control.lastError` (el mute posterior, que sale bien, lo vacía).
    bool published = false;
    for (std::size_t i = from; i < e.all.size(); ++i)
        if (const auto* delta = std::get_if<Delta>(&e.all[i]))
            for (const auto& op : delta->ops)
                if (op.path == "/control/lastError" && op.value.find("snapshot.recall") != std::string::npos)
                    published = true;
    CHECK(published);
    const auto report = e.diagnosticsNotices();
    int internal = 0;
    for (const auto& notice : report)
        if (notice["code"] == "internal" && notice["message"].get<std::string>().find("(midi)") != std::string::npos)
            ++internal;
    CHECK(internal == 1);

    // Pánico apagado: el audio ya no está forzado y suena lo que dice el modelo (ch1 a -20 dB, ch2 callado).
    REQUIRE(e.call(PanicSet{false}).ok);
    CHECK_FALSE(urgent->forced());
    CHECK(e.waitLevel(0, kMinus20));
    CHECK(e.waitLevel(1, 0.0f));
    CHECK(e.pumpUntil([&] { return plan->processedValue.load() == kRecallValue; }, 3s));

    // Una tanda con sólo el recall que falla: `control.lastError` se queda con el texto.
    plan->findSkips = 1;
    plan->find = 1;
    REQUIRE(e.inbox->push({MidiKind::ProgramChange, 1, 0, 0}));
    e.pumpOnce();
    CHECK(plan->find.load() == 0);
    const auto lastError = e.state()["control"]["lastError"];
    REQUIRE(lastError.is_string());
    CHECK(lastError.get<std::string>().find("snapshot.recall") != std::string::npos);
    WARN("pánico urgente: pedidos=" << urgent->requested() << " confirmados=" << urgent->acknowledged()
                                    << " | control.lastError: " << lastError.get<std::string>());
}

// --- CA-a5: otras llamadas al plugin ---------------------------------------------------------------------------------

TEST_CASE("ws264 other plugin calls: param.set with a throwing setValue keeps the instance value", "[ws264][audio]")
{
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan);
    REQUIRE(e.waitReady());

    plan->setValue = 1;
    CHECK(e.call(ParamSet{PluginId{1}, ParamId{1}, 0.6f}).ok);
    CHECK(plan->setValue.load() == 0);
    const auto state = e.state();
    CHECK(near(levelParam(state)["value"], kFaultyDefault)); // el modelo vuelve al valor real de la instancia
    CHECK(levelParam(state)["text"] == "20 %");
    checkSingleException(e, "setValue", "conserva su valor");

    // El gesto (ParameterModel::gesture) es código del envoltorio del host, no del plugin; pasa por la misma barrera y,
    // si lanza, avisa igual pero SIN `reason` (ronda 2, H2: `gesture` no es una razón de la lista).
    plan->gesture = 1;
    CHECK(e.call(ParamGesture{PluginId{1}, ParamId{1}, GesturePhase::Begin}).ok);
    CHECK(plan->gesture.load() == 0);
    int gestureNotices = 0;
    for (const auto& notice : e.notices("plugin.exception"))
        if (notice.message.find("gesto") != std::string::npos)
        {
            ++gestureNotices;
            CHECK(notice.reason.empty());
        }
    CHECK(gestureNotices == 1);
    CHECK(e.notices("plugin.exception", "gesture").empty());
    CHECK(e.call(ParamSet{PluginId{1}, ParamId{1}, 0.6f}).ok);
    CHECK(near(levelParam(e.state())["value"], 0.6f));
}

TEST_CASE("ws264 other plugin calls: instantiate and prepare that throw fail the load like today", "[ws264][audio]")
{
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan);
    REQUIRE(e.waitReady());
    const auto before = e.state();
    PluginLoad load;
    load.channelId = ChannelId{2};
    load.ref = faultyDescription().ref;

    // instantiate lanza: plugin.loadFailed con la excepción en el texto y la sesión sin cambios.
    plan->instantiate = 1;
    const auto failed = e.call(load);
    CHECK_FALSE(failed.ok);
    REQUIRE(failed.error.has_value());
    CHECK(failed.error->code == ErrorCode::PluginLoadFailed);
    CHECK(failed.error->message.find("ws264 instantiate") != std::string::npos);
    CHECK(e.state()["plugins"] == before["plugins"]);
    CHECK(e.state()["channels"] == before["channels"]);

    // prepare: lanzar da el mismo resultado que devolver false, con la excepción en el texto.
    plan->prepareRejects = true;
    const auto rejected = e.call(load);
    plan->prepareRejects = false;
    REQUIRE(rejected.error.has_value());
    plan->prepare = 1;
    const auto thrown = e.call(load);
    CHECK_FALSE(thrown.ok);
    REQUIRE(thrown.error.has_value());
    CHECK(thrown.error->code == rejected.error->code);
    CHECK(thrown.error->code == ErrorCode::PluginLayoutUnsupported);
    CHECK(thrown.error->message.find("ws264 prepare") != std::string::npos);
    CHECK(e.state()["plugins"] == before["plugins"]);

    // Con su propio camino de fallo, ningún plugin.exception; y la carga sin trampa sale bien.
    CHECK(e.notices("plugin.exception").empty());
    CHECK(e.call(load).ok);
}

TEST_CASE("ws264 other plugin calls: session.load with a throwing setState loads with the default values",
          "[ws264][audio]")
{
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan);
    REQUIRE(e.waitReady());

    auto other = faultySession();
    other.id = "ws264-a-state";
    other.plugins.front() = faultyPluginModel(1, 0.6f);
    PluginState blob;
    blob.codec = "ws264";
    for (const char c : std::string("0.600000"))
        blob.data.push_back(static_cast<std::byte>(c));
    other.plugins.front().state = blob;
    const auto file = e.scratch.path / "con-estado.backline";
    REQUIRE(saveSessionFile(file, other, false).ok);

    plan->setState = 1;
    REQUIRE(e.call(SessionLoad{pathText(file)}).ok);
    REQUIRE(e.pumpUntil([&] { return e.state()["plugins"]["pl1"]["instance"] == "ready"; }, 10s));
    e.pumpFor(200ms);
    CHECK(plan->setState.load() == 0);
    CHECK(near(levelParam(e.state())["value"], kFaultyDefault)); // sus valores por defecto
    const auto rejected = e.notices("plugin.stateRejected");
    REQUIRE(rejected.size() == 1);
    CHECK(rejected.front().message.find("excepción del plugin: ws264 setState") != std::string::npos);
    CHECK(e.notices("plugin.exception").empty());
}

TEST_CASE("ws264 other plugin calls: hasEditor, createEditorSurface and plugin events that throw", "[ws264][audio]")
{
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan);
    REQUIRE(e.waitReady());

    // hasEditor lanza: el plugin cuenta como sin editor (al publicar el estado y al abrirlo).
    plan->hasEditor = -1;
    const auto noEditor = e.call(EditorOpen{PluginId{1}, {}, {}});
    CHECK_FALSE(noEditor.ok);
    REQUIRE(noEditor.error.has_value());
    CHECK(noEditor.error->code == ErrorCode::PluginNoEditor);
    CHECK(e.state()["plugins"]["pl1"]["instance"] == "ready");
    plan->hasEditor = 0;
    REQUIRE(e.notices("plugin.exception", "hasEditor").size() == 1);

    // createEditorSurface lanza antes de crear nada: el fallo de abrir editor de siempre, sin ventana.
    plan->editorPresent = true;
    plan->createEditor = 1;
    const auto failed = e.call(EditorOpen{PluginId{1}, {}, {}});
    CHECK_FALSE(failed.ok);
    REQUIRE(failed.error.has_value());
    CHECK(failed.error->code == ErrorCode::PluginNoEditor);
    CHECK(plan->createEditor.load() == 0);
    plan->editorPresent = false;

    // dispatchPendingEvents (mantenimiento de cada pump, sin ninguna orden) lanza: un aviso y el motor sigue.
    plan->events = 1;
    CHECK(e.pumpUntil([&] { return plan->events.load() == 0; }, 3s));
    e.pumpFor(100ms);
    CHECK(e.notices("plugin.exception", "events").size() == 1);
    CHECK(e.notices("plugin.exception").size() == 2);
    CHECK(e.call(SnapshotRecall{SnapshotId{1}}).ok);
}

// --- CA-a6: el plugin cambia un parámetro él solo (sin orden) y su texto lanza --------------------------------------

TEST_CASE("ws264 plugin change in pump: the value is projected with the fallback text and autosave still writes",
          "[ws264][audio]")
{
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan, {},
          [](EngineOptions& options, const fs::path&)
          {
              options.autosave = true;
              options.autosaveInterval = std::chrono::seconds(1);
          });
    REQUIRE(e.waitReady());
    const auto autosaveDirectory = e.scratch.path / "Autosave";
    const auto autosaved = [&]
    {
        std::error_code ec;
        if (!fs::is_directory(autosaveDirectory, ec))
            return false;
        for (const auto& entry : fs::directory_iterator(autosaveDirectory, ec))
            if (entry.path().extension() == ".backline")
                return true;
        return false;
    };
    REQUIRE_FALSE(autosaved());

    plan->valueToText = -1;
    plan->pluginChangeValue = 0.65f;
    plan->pluginChangePending = true;
    REQUIRE(e.pumpUntil([&] { return near(levelParam(e.state())["value"], 0.65f); }, 3s));
    CHECK(levelParam(e.state())["text"] == "0.650");
    CHECK(e.state()["session"]["dirty"] == true);
    CHECK(e.pumpUntil(autosaved, 10s)); // un autoguardado de verdad, en disco (copyForSave pide los textos)
    const auto saved = e.scratch.path / "a-mano.backline";
    CHECK(e.call(SessionSave{pathText(saved)}).ok);
    checkSingleException(e, "valueToText");
}

// --- Ronda 2: condiciones de la revisión (H1, H3) y adicionales (session.load, prepare al abrir el dispositivo)
// --------

TEST_CASE("ws264 stopped graph recall: a throwing setValue answers ok, keeps that value and applies the rest",
          "[ws264][audio]")
{
    // H1: sin dispositivo el grafo no arranca y AudioGraphImpl::applyRecallStopped aplica el plan en main, donde
    // setValue es código del plugin.
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan, {}, {}, false);
    REQUIRE(e.pumpUntil([&] { return e.state()["plugins"]["pl1"]["instance"] == "ready"; }, 10s));
    e.pumpFor(200ms);
    REQUIRE(e.probe.blocks.load() == 0); // el grafo no corre: el recall se aplica parado

    plan->setValue = -1;
    const auto result = e.call(SnapshotRecall{SnapshotId{1}});
    CHECK(result.ok);
    CHECK(plan->thrown.load() >= 1);
    const auto state = e.state();
    CHECK(gainOf(state, "ch1") == -20.0f); // el resto del plan se aplicó
    CHECK(gainOf(state, "ch2") == -20.0f);
    CHECK(sendGainOf(state, "ch1") == -10.0f);
    CHECK(state["activeSnapshot"] == "sn1");
    CHECK(near(levelParam(state)["value"], kFaultyDefault)); // el modelo relee el valor real de la instancia
    CHECK(levelParam(state)["text"] == "20 %");
    checkSingleException(e, "setValue", "conserva su valor");
    int internal = 0;
    for (const auto& notice : e.diagnosticsNotices())
        if (notice["code"] == "internal")
            ++internal;
    CHECK(internal == 0); // ni `internal` ni reparación: la capa 1 lo contiene

    // Sin la trampa, el recall siguiente llega al plugin en main.
    plan->setValue = 0;
    REQUIRE(e.call(SnapshotRecall{SnapshotId{2}}).ok);
    CHECK(plan->lastSetValue.load() == kStepValue);
    CHECK(near(levelParam(e.state())["value"], kStepValue));
    CHECK(e.notices("plugin.exception").size() == 1);
}

TEST_CASE("ws264 plugin.load answers ok when annotating the load throws after the session changed", "[ws264]")
{
    // H3: annotatePluginLoad corre con la sesión ya cambiada; si lanza, la orden se aplicó y el `result` es `ok` (sin
    // `latencySamples`), nunca `internal` (un reintento cargaría un segundo plugin). AudioHost directo con un catálogo
    // que lanza en esa consulta; sin dispositivo.
    audio_detail::ScopedJuceRuntime juce;
    auto plan = std::make_shared<FaultPlan>();
    FaultyCatalog catalog(plan);
    catalog.entries = {faultyDescription()};
    AudioHostOptions options;
    options.openDevice = false;
    options.foregroundGuardian = false;
    options.engineFactory = []
    {
        audio_detail::SimulatedAudioOptions simulated;
        simulated.inputs = 2;
        simulated.outputs = 3;
        simulated.realtime = false;
        return std::make_unique<audio_detail::SimulatedAudioEngine>(simulated);
    };
    options.formatsFactory = [plan]
    {
        std::vector<std::unique_ptr<PluginFormat>> formats;
        formats.push_back(std::make_unique<FaultyFormat>(plan));
        return formats;
    };
    auto host = std::make_unique<AudioHost>(std::move(options), catalog);
    auto session = faultySession();
    std::vector<ChannelId> soloed;
    host->begin(session);
    const auto ready = [&](PluginId id)
    {
        for (const auto& plugin : host->runtime().plugins)
            if (plugin.id == id)
                return plugin.status == InstanceStatus::Ready;
        return false;
    };
    for (int i = 0; i < 200 && !ready(PluginId{1}); ++i)
        (void)host->pump(session, soloed);
    REQUIRE(ready(PluginId{1}));

    PluginLoad load;
    load.channelId = ChannelId{2};
    load.ref = faultyDescription().ref;
    catalog.armAfterNext();
    const auto outcome = host->applyEdit(session, Command{load}, ChangeSource::Client, soloed);
    CHECK(catalog.threw == 1); // la costura saltó después de crear la instancia
    CHECK(outcome.ok());
    CHECK(session.plugins.size() == 2); // aplicada: pl2 en la sesión y en el grafo
    CHECK(ready(PluginId{2}));
    const auto data = json::parse(outcome.data.empty() ? "{}" : outcome.data);
    CHECK(data.value("nodeId", "") == "pl2");
    CHECK_FALSE(data.contains("latencySamples"));

    host->shutdown();
    host.reset(); // instancias antes que el runtime de JUCE
}

TEST_CASE("ws264 session.load finishes forward and answers ok when the audio part throws", "[ws264][audio]")
{
    // Decisión del proyecto (duda 2): la sesión nueva ya es la del modelo; si la parte de audio lanza (aquí la costura
    // `find` del host al crear su plugin), la carga termina igual y contesta `ok`; el audio se reconcilia después.
    auto plan = std::make_shared<FaultPlan>();
    auto log = std::make_shared<ProbeLog>();
    Rig e(faultySession(), plan, observer(log));
    REQUIRE(e.waitReady());
    auto other = faultySession();
    other.id = "ws264-a-forward";
    other.name = "Otra";
    other.plugins.front() = faultyPluginModel(1, 0.6f); // sin blob: adoptNew fija el valor (find + setValue)
    const auto file = e.scratch.path / "otra.backline";
    REQUIRE(saveSessionFile(file, other, false).ok);

    plan->find = 1;
    const auto result = e.call(SessionLoad{pathText(file)});
    CHECK(result.ok);
    CHECK(plan->find.load() == 0); // lanzó dentro de replaceSession
    REQUIRE(e.pumpUntil([&] { return e.state()["plugins"]["pl1"]["instance"] == "ready"; }, 10s));
    const auto state = e.state();
    CHECK(state["session"]["path"].get<std::string>().find("otra.backline") != std::string::npos);
    CHECK(state["session"]["dirty"] == false);
    CHECK(near(levelParam(state)["value"], 0.6f)); // la instancia nueva, con el valor de la sesión nueva
    CHECK(log->count("sessionLoaded") == 2);       // arranque y esta carga: la carga terminó
    int internal = 0;
    for (const auto& notice : e.diagnosticsNotices())
        if (notice["code"] == "internal" &&
            notice["message"].get<std::string>().find("session.load") != std::string::npos)
            ++internal;
    CHECK(internal == 1);
    // El audio sigue el modelo: ch1 suena (0 dB) y un recall llega al plugin.
    CHECK(e.waitLevel(0, kInputLevel, 5s));
    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    CHECK(e.pumpUntil([&] { return plan->processedValue.load() == kRecallValue; }, 3s));
}

TEST_CASE("ws264 prepare that throws when the device opens leaves the plugin dry and the engine running",
          "[ws264][audio]")
{
    // Hallazgo 1 de QA: al abrir el dispositivo, AudioGraphImpl::prepareToRender (main) vuelve a preparar cada plugin.
    // Que prepare() lance ahí es lo mismo que si devuelve false: el plugin suena en seco (Sum de paso).
    auto plan = std::make_shared<FaultPlan>();
    plan->prepareSkips = 1; // la primera, al crear la instancia (adoptNew); la segunda, al abrir el dispositivo
    plan->prepare = 1;
    Rig e(faultySession(), plan);
    // WS-268: desde que se avisa, la instancia ya no se publica `ready` al fallar este prepare sino `loadFailed`
    // (antes waitReady() esperaba `ready`, que era justo el fallo silencioso). Se espera al audio y a ese estado.
    REQUIRE(e.pumpUntil([&] { return e.probe.blocks.load() > 20; }, 10s));
    REQUIRE(e.pumpUntil([&] { return e.state()["plugins"]["pl1"]["instance"] == "loadFailed"; }, 5s));
    CHECK(plan->prepare.load() == 0);         // lanzó al abrir el dispositivo
    REQUIRE(e.waitLevel(0, kInputLevel, 5s)); // ch1 suena, con el plugin en seco
    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    CHECK(e.waitLevel(0, kMinus20));
    e.pumpFor(200ms);
    CHECK(plan->processedValue.load() == -1.0f); // el plugin no procesa (no está preparado)
}

// =====================================================================================================================
// WS-264 (b): capa 3, red por etapa en Engine::pump(); retire() que lanza; temporizador de cada instancia
// =====================================================================================================================

namespace
{
/// Escáner de prueba (EngineOptions::scannerFactory): no escanea nada; su pump() lanza cuando el test lo arma.
class ThrowingScanner final : public PluginScanner
{
public:
    explicit ThrowingScanner(std::shared_ptr<std::atomic<int>> throws) : throws_(std::move(throws))
    {
    }

    bool start(const ScanRequest&, ScanListener&) override
    {
        return false;
    }
    void cancel() override
    {
    }
    bool isRunning() const override
    {
        return false;
    }
    void pump() override
    {
        if (throws_->load() > 0)
        {
            throws_->fetch_sub(1);
            throw std::runtime_error("ws264 scanner pump");
        }
    }

private:
    std::shared_ptr<std::atomic<int>> throws_;
};

/// Entradas `engine.internalError` del informe de la etapa `stage` (en el texto).
int stageEntries(const json& report, const std::string& stage)
{
    int total = 0;
    for (const auto& notice : report)
        if (notice["code"] == "engine.internalError" && notice["message"].get<std::string>().rfind(stage + ":", 0) == 0)
            ++total;
    return total;
}

/// Procesador JUCE de prueba (sin editor ni parámetros) cuyo getTailLengthSeconds() lanza cuando el test lo arma. Lo
/// envuelve un JucePluginInstance de verdad, con su temporizador de kPluginEventPollIntervalMs: al cambiar la latencia,
/// ese temporizador relee la cola en main, fuera de cualquier pump().
class TailThrowingProcessor final : public juce::AudioPluginInstance
{
public:
    explicit TailThrowingProcessor(std::shared_ptr<std::atomic<int>> throws)
        : AudioPluginInstance(BusesProperties()
                                  .withInput("Input", juce::AudioChannelSet::stereo())
                                  .withOutput("Output", juce::AudioChannelSet::stereo())),
          throws_(std::move(throws))
    {
    }

    void fillInPluginDescription(juce::PluginDescription& description) const override
    {
        description.name = "Tail";
        description.pluginFormatName = "Test";
        description.uniqueId = 264;
    }
    const juce::String getName() const override
    {
        return "Tail";
    }
    void prepareToPlay(double, int) override
    {
    }
    void releaseResources() override
    {
    }
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override
    {
    }
    double getTailLengthSeconds() const override
    {
        if (throws_->load() > 0)
        {
            throws_->fetch_sub(1);
            throw std::runtime_error("ws264 getTailLengthSeconds");
        }
        return 0.0;
    }
    bool acceptsMidi() const override
    {
        return false;
    }
    bool producesMidi() const override
    {
        return false;
    }
    juce::AudioProcessorEditor* createEditor() override
    {
        return nullptr;
    }
    bool hasEditor() const override
    {
        return false;
    }
    int getNumPrograms() override
    {
        return 1;
    }
    int getCurrentProgram() override
    {
        return 0;
    }
    void setCurrentProgram(int) override
    {
    }
    const juce::String getProgramName(int) override
    {
        return {};
    }
    void changeProgramName(int, const juce::String&) override
    {
    }
    void getStateInformation(juce::MemoryBlock&) override
    {
    }
    void setStateInformation(const void*, int) override
    {
    }

    /// Como un plugin que cambia su latencia en main (JUCE avisa con audioProcessorChanged).
    void changeLatency(int samples)
    {
        setLatencySamples(samples);
    }

private:
    std::shared_ptr<std::atomic<int>> throws_;
};

PluginDescription tailDescription()
{
    PluginDescription description;
    description.ref.format = PluginFormatId::Vst3;
    description.ref.uid = "ws264.tail";
    description.ref.name = "Tail";
    description.ref.vendor = "BacklineDSP";
    description.numInputs = 2;
    description.numOutputs = 2;
    return description;
}

/// Formato que crea TailThrowingProcessor envuelto en un JucePluginInstance real.
class TailFormat final : public PluginFormat
{
public:
    explicit TailFormat(std::shared_ptr<std::atomic<int>> throws) : throws_(std::move(throws))
    {
    }

    PluginFormatId id() const noexcept override
    {
        return PluginFormatId::Vst3;
    }
    std::vector<fs::path> defaultSearchPaths() const override
    {
        return {};
    }
    std::vector<PluginDescription> describeFile(const fs::path&) override
    {
        return {};
    }
    void instantiate(const PluginDescription& description, const ProcessSetup&, InstantiateCallback done) override
    {
        auto processor = std::make_unique<TailThrowingProcessor>(throws_);
        last = processor.get();
        done(plugins_detail::wrapJucePlugin(std::move(processor), description, "juce.vst3"), {});
    }

    TailThrowingProcessor* last = nullptr; ///< prestado, vive lo que la instancia

private:
    std::shared_ptr<std::atomic<int>> throws_;
};
} // namespace

TEST_CASE("ws264 pump stage barrier: a scanner that throws does not stop the rest of the iteration", "[ws264][audio]")
{
    // CA-b1: el escáner (etapa `scanner`) lanza; en esa misma vuelta la etapa de control aplica un Program Change que
    // ya estaba en la bandeja. engine.internalError al informe y un aviso a los clientes; el segundo fallo antes de 60
    // s se anota pero no avisa.
    auto plan = std::make_shared<FaultPlan>();
    auto log = std::make_shared<ProbeLog>();
    auto throws = std::make_shared<std::atomic<int>>(0);
    Rig e(faultySession(), plan, observer(log),
          [throws](EngineOptions& options, const fs::path&)
          {
              options.scannerFactory = [throws](PluginCatalog&)
              { return std::unique_ptr<PluginScanner>(std::make_unique<ThrowingScanner>(throws)); };
          });
    REQUIRE(e.waitReady());

    REQUIRE(e.inbox->push({MidiKind::ProgramChange, 1, 0, 0}));
    *throws = 1;
    e.pumpOnce(); // sin try: si la excepción sale de pump(), el caso falla
    CHECK(throws->load() == 0);
    CHECK(log->count("snapshotRecalled:sn1") == 1); // la etapa de control corrió en la misma vuelta
    e.pumpFor(100ms);
    const auto sent = e.notices("engine.internalError");
    REQUIRE(sent.size() == 1);
    CHECK(sent.front().level == NoticeLevel::Warning);
    CHECK(sent.front().reason == "scanner");
    CHECK(sent.front().message == "El motor tuvo un error interno y sigue funcionando."); // WS-264 (c1)
    CHECK(stageEntries(e.diagnosticsNotices(), "scanner") == 1); // el detalle sigue en el informe
    WARN("Program Change aplicado en la misma vuelta (snapshotRecalled:sn1 = "
         << log->count("snapshotRecalled:sn1") << ") | aviso " << sent.front().code << " (reason "
         << sent.front().reason << "): " << sent.front().message);

    // Segundo fallo antes de 60 s: al informe, sin aviso nuevo.
    *throws = 1;
    e.pumpOnce();
    e.pumpFor(100ms);
    CHECK(throws->load() == 0);
    CHECK(e.notices("engine.internalError").size() == 1);
    const auto report = e.diagnosticsNotices();
    CHECK(stageEntries(report, "scanner") == 2);
    for (const auto& notice : report)
        if (notice["code"] == "engine.internalError")
            CHECK(notice["message"].get<std::string>().find("ws264 scanner pump") != std::string::npos);

    ChannelSet set; // el motor sigue
    set.channelId = ChannelId{2};
    set.gainDb = -3.0f;
    CHECK(e.call(set).ok);
}

TEST_CASE("ws264 audio stage barrier: the audio stage throws and the next iteration reconciles", "[ws264][audio]")
{
    // La costura `find` lanza dos veces: dentro de replaceSession (la carga termina hacia delante, parte a) y otra vez
    // en la reconciliación del AudioHost::pump siguiente (etapa `audio`). La red la contiene, avisa y la vuelta
    // siguiente reconcilia.
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan);
    REQUIRE(e.waitReady());
    auto other = faultySession();
    other.id = "ws264-b-audio";
    other.plugins.front() = faultyPluginModel(1, 0.6f);
    const auto file = e.scratch.path / "otra.backline";
    REQUIRE(saveSessionFile(file, other, false).ok);

    plan->find = 2;
    CHECK(e.call(SessionLoad{pathText(file)}).ok);
    REQUIRE(e.pumpUntil([&] { return e.state()["plugins"]["pl1"]["instance"] == "ready"; }, 10s));
    CHECK(plan->find.load() == 0);
    CHECK(near(levelParam(e.state())["value"], 0.6f));
    const auto sent = e.notices("engine.internalError");
    REQUIRE(sent.size() == 1);
    CHECK(sent.front().reason == "audio");
    CHECK(stageEntries(e.diagnosticsNotices(), "audio") == 1);
    CHECK(e.waitLevel(0, kInputLevel, 5s)); // el audio sigue
    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    CHECK(e.pumpUntil([&] { return plan->processedValue.load() == kRecallValue; }, 3s));
}

TEST_CASE("ws264 session.load with a retire that throws keeps the instance the graph still holds and replaces it",
          "[ws264][audio]")
{
    // Observación 2 de la QA de la ronda 2: retire() lanza (aquí al soltar el listener, con la instancia aún en el
    // grafo) en replaceSession y otra vez en dropAllAfterException. El registro no puede olvidar una instancia que el
    // grafo conserva: la vuelta siguiente la sustituye por la de la sesión nueva (no «el grafo ya tenía una
    // instancia»).
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan);
    REQUIRE(e.waitReady());
    auto other = faultySession();
    other.id = "ws264-b-retire";
    other.plugins.front() = faultyPluginModel(1, 0.6f);
    const auto file = e.scratch.path / "otra.backline";
    REQUIRE(saveSessionFile(file, other, false).ok);

    plan->listenerThrows = 2;
    CHECK(e.call(SessionLoad{pathText(file)}).ok);
    CHECK(plan->listenerThrows.load() == 0);
    REQUIRE(e.pumpUntil([&] { return e.state()["plugins"]["pl1"]["instance"] == "ready"; }, 10s));
    CHECK(near(levelParam(e.state())["value"], 0.6f)); // la instancia nueva, con el valor de la sesión nueva
    CHECK(e.notices("plugin.loadFailed").empty());
    CHECK(e.waitLevel(0, kInputLevel, 5s));
    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    CHECK(e.pumpUntil([&] { return plan->processedValue.load() == kRecallValue; }, 3s));
    CHECK(plan->instancesCreated.load() == 2); // la de arranque y la de la sesión nueva
}

TEST_CASE("ws264 plugin timer: an exception in the 20 ms poll of a JUCE instance stays in the timer and is notified",
          "[ws264]")
{
    // Punto 3: JucePluginInstance tiene un temporizador de main (kPluginEventPollIntervalMs) que atiende sus avisos
    // fuera de cualquier pump(): aquí relee la cola del plugin tras un cambio de latencia y el plugin lanza. AudioHost
    // directo, sin dispositivo; el bucle de mensajes de JUCE corre en el hilo del test (sin try alrededor).
    audio_detail::ScopedJuceRuntime juce;
    auto plan = std::make_shared<FaultPlan>();
    auto throws = std::make_shared<std::atomic<int>>(0);
    TailFormat* format = nullptr;
    FaultyCatalog catalog(plan);
    catalog.entries = {tailDescription()};
    AudioHostOptions options;
    options.openDevice = false;
    options.foregroundGuardian = false;
    options.engineFactory = []
    {
        audio_detail::SimulatedAudioOptions simulated;
        simulated.inputs = 2;
        simulated.outputs = 2;
        simulated.realtime = false;
        return std::make_unique<audio_detail::SimulatedAudioEngine>(simulated);
    };
    options.formatsFactory = [&format, throws]
    {
        std::vector<std::unique_ptr<PluginFormat>> formats;
        auto owned = std::make_unique<TailFormat>(throws);
        format = owned.get();
        formats.push_back(std::move(owned));
        return formats;
    };
    auto host = std::make_unique<AudioHost>(std::move(options), catalog);
    SessionModel session;
    session.id = "ws264-b-timer";
    session.name = "WS-264 b";
    ChannelModel channel;
    channel.id = ChannelId{1};
    channel.name = "Canal 1";
    channel.color = "#E0A030";
    channel.in = {1, 2};
    channel.out = {1, 2};
    channel.chain = {PluginId{1}};
    session.channels.push_back(channel);
    PluginModel plugin;
    plugin.id = PluginId{1};
    plugin.ref = tailDescription().ref;
    plugin.label = "Tail";
    session.plugins.push_back(plugin);
    session.nextId = {2, 2, 1, 1};
    std::vector<ChannelId> soloed;
    std::vector<Notice> notices;
    host->begin(session);
    const auto ready = [&]
    {
        for (const auto& item : host->runtime().plugins)
            if (item.id == PluginId{1})
                return item.status == InstanceStatus::Ready;
        return false;
    };
    for (int i = 0; i < 200 && !ready(); ++i)
    {
        auto pumped = host->pump(session, soloed);
        notices.insert(notices.end(), pumped.notices.begin(), pumped.notices.end());
    }
    REQUIRE(ready());
    REQUIRE(format != nullptr);
    REQUIRE(format->last != nullptr);

    // Cambio de latencia en main y sólo el bucle de mensajes (sin pump()): lo atiende el temporizador de la instancia.
    *throws = 1;
    format->last->changeLatency(64);
    for (int i = 0; i < 50 && throws->load() > 0; ++i)
        juce.runFor(10);
    CHECK(throws->load() == 0); // el temporizador llegó al plugin y éste lanzó
    juce.runFor(50);            // el temporizador sigue vivo: otra vuelta sin novedades
    auto pumped = host->pump(session, soloed);
    notices.insert(notices.end(), pumped.notices.begin(), pumped.notices.end());
    int fromTimer = 0;
    for (const auto& notice : notices)
        if (notice.code == "plugin.exception")
        {
            ++fromTimer;
            CHECK(notice.reason == "events");
            // WS-264 (c1): texto corto; el detalle de la excepción va a la línea del informe (pumped.log)
            CHECK(notice.message == "Tail dio un error interno al atender sus avisos. Sigue sonando.");
        }
    CHECK(fromTimer == 1);
    int detailLines = 0; // WS-264 (c1): el detalle va al informe (result.log), no a los avisos
    for (const auto& line : pumped.log)
        if (line.code == "plugin.exceptionDetail")
        {
            ++detailLines;
            CHECK(line.reason == "events");
            CHECK(line.message.find("ws264 getTailLengthSeconds") != std::string::npos);
        }
    CHECK(detailLines == 1);
    for (const auto& notice : notices)
        if (notice.code == "plugin.exception")
            WARN("desde el temporizador de la instancia, fuera de pump(): "
                 << notice.code << " (reason " << notice.reason << "): " << notice.message);

    host->shutdown();
    host.reset(); // instancias antes que el runtime de JUCE
}

TEST_CASE("ws264 urgent panic confirmation: the panic a control batch asked for is applied and acknowledged on throw",
          "[ws264]")
{
    // Punto 2 de la parte b: pumpControl confirma las peticiones del pedal con este ayudante. No hay forma de hacer
    // lanzar pumpControl desde un test del motor (lo que llama ya tiene sus barreras), así que se prueba el ayudante.
    { // Camino normal: la tanda aplicó el pánico y confirma; el ayudante no vuelve a aplicarlo.
        UrgentPanic urgent;
        urgent.request();
        urgent.request();
        int applied = 0;
        {
            engine_detail::UrgentPanicConfirmation confirmation(urgent, 2, [&] { ++applied; });
            confirmation.confirm();
        }
        CHECK(applied == 0);
        CHECK(urgent.acknowledged() == 2);
        CHECK_FALSE(urgent.forced());
    }
    { // La tanda lanza antes de confirmar: se aplica el pánico y sólo después se confirma.
        UrgentPanic urgent;
        urgent.request();
        int applied = 0;
        bool forcedWhenApplied = false;
        try
        {
            engine_detail::UrgentPanicConfirmation confirmation(urgent, 1,
                                                                [&]
                                                                {
                                                                    forcedWhenApplied = urgent.forced();
                                                                    ++applied;
                                                                    urgent.setApplied(true);
                                                                });
            throw std::runtime_error("ws264 control");
        }
        catch (const std::runtime_error& error)
        {
            CHECK(std::string(error.what()) == "ws264 control"); // la excepción de la tanda sigue su camino
        }
        CHECK(applied == 1);
        CHECK(forcedWhenApplied); // «contado ⇒ aplicado»: forzado hasta aplicar, confirmado después
        CHECK(urgent.acknowledged() == 1);
        CHECK_FALSE(urgent.forced());
        CHECK(urgent.applied());
    }
    { // Aplicar también lanza: no se confirma y el audio sigue forzado al pánico (el lado seguro).
        UrgentPanic urgent;
        urgent.request();
        try
        {
            engine_detail::UrgentPanicConfirmation confirmation(urgent, 1,
                                                                [] { throw std::runtime_error("ws264 setPanic"); });
            throw std::runtime_error("ws264 control");
        }
        catch (const std::runtime_error& error)
        {
            CHECK(std::string(error.what()) == "ws264 control");
        }
        CHECK(urgent.acknowledged() == 0);
        CHECK(urgent.forced());
    }
    { // Sin peticiones en la tanda: nada que aplicar ni confirmar.
        UrgentPanic urgent;
        int applied = 0;
        try
        {
            engine_detail::UrgentPanicConfirmation confirmation(urgent, 0, [&] { ++applied; });
            throw std::runtime_error("ws264 control");
        }
        catch (const std::runtime_error&)
        {
        }
        CHECK(applied == 0);
        CHECK(urgent.acknowledged() == 0);
    }
}

// =====================================================================================================================
// WS-268: un plugin que no se puede preparar al abrir el dispositivo (AudioGraphImpl::prepareToRender) ya no queda en
// seco sin aviso: `plugin.loadFailed` con el texto de siempre, `instance: "loadFailed"` mientras dure y, al volver a
// prepararse, `ready` y sus parámetros reenviados desde el modelo.
// =====================================================================================================================

namespace
{
/// `audio.setDevice` al dispositivo simulado con esa tasa y ese bloque.
AudioSetDevice simulatedDevice(double sampleRate, int bufferSize)
{
    AudioSetDevice change;
    change.setup = {std::string(audio_detail::kSimulatedBackend),
                    std::string(audio_detail::kSimulatedDevice),
                    std::string(audio_detail::kSimulatedDevice),
                    sampleRate,
                    bufferSize,
                    {},
                    {}};
    return change;
}

std::string instanceOf(Rig& e)
{
    return e.state()["plugins"]["pl1"]["instance"].get<std::string>();
}
} // namespace

TEST_CASE("ws268 prepare rejected when the device opens: plugin.loadFailed, instance loadFailed and the channel dry",
          "[ws268][audio]")
{
    // CA1: la instancia se crea y se prepara bien (adoptNew) y falla al volver a prepararla cuando se abre el
    // dispositivo (prepareToRender), devolviendo false o lanzando. El aviso sale al arrancar, antes de que el cliente
    // conecte: se comprueba en el informe y en el estado.
    for (const bool throws : {false, true})
    {
        CAPTURE(throws);
        auto plan = std::make_shared<FaultPlan>();
        plan->prepareSkips = 1;
        if (throws)
            plan->prepare = 1;
        else
            plan->prepareRejects = true;
        Rig e(faultySession(), plan);
        REQUIRE(e.pumpUntil([&] { return e.probe.blocks.load() > 20; }, 10s)); // sin try alrededor de pump()
        REQUIRE(e.pumpUntil([&] { return instanceOf(e) == "loadFailed"; }, 5s));
        CHECK(plan->prepareSkips.load() == 0); // pasó adoptNew y falló al abrir el dispositivo

        const auto report = e.diagnosticsNotices();
        int failures = 0;
        for (const auto& notice : report)
            if (notice["code"] == "plugin.loadFailed")
            {
                ++failures;
                const auto message = notice["message"].get<std::string>();
                CHECK(notice["level"] == "error");
                CHECK(message.find("No se pudo cargar Faulty: no acepta 1 canal a 48000 Hz") !=
                      std::string::npos); // WS-257: el nombre del plugin, sin `plN`
                CHECK(message.find("Suena en seco.") != std::string::npos);
                CHECK((message.find("excepción del plugin: ws264 prepare") != std::string::npos) == throws);
            }
        CHECK(failures == 1);

        // En seco: ch1 suena a nivel de entrada; un recall mueve el fader pero no llega al plugin.
        CHECK(e.waitLevel(0, kInputLevel, 5s));
        REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
        CHECK(e.waitLevel(0, kMinus20));
        e.pumpFor(200ms);
        CHECK(plan->processedValue.load() == -1.0f);
        ChannelSet set; // el motor sigue
        set.channelId = ChannelId{2};
        set.gainDb = -3.0f;
        CHECK(e.call(set).ok);
        plan->prepareRejects = false;
    }
}

TEST_CASE("ws268 rate change rejects then recovers: the card returns to ready and the parameters are resent",
          "[ws268][audio]")
{
    // CA2: a 96 kHz el plugin no se deja preparar; vuelve a 48 kHz y se recupera solo, con los parámetros del modelo
    // (el recall que se hizo mientras tanto no le había llegado).
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan);
    REQUIRE(e.waitReady());
    REQUIRE(e.waitLevel(0, kInputLevel, 5s));
    REQUIRE(e.notices("plugin.loadFailed").empty());

    plan->rejectSampleRate = 96000.0;
    REQUIRE(e.call(simulatedDevice(96000.0, 256)).ok);
    REQUIRE(e.pumpUntil([&] { return instanceOf(e) == "loadFailed"; }, 5s));
    e.pumpFor(100ms);
    const auto sent = e.notices("plugin.loadFailed");
    REQUIRE(sent.size() == 1);
    CHECK(sent.front().level == NoticeLevel::Error);
    CHECK(sent.front().message == "No se pudo cargar Faulty: no acepta 1 canal a 96000 Hz. Suena en seco.");
    CHECK(sent.front().nodeId == PluginId{1}); // WS-257
    CHECK(e.waitLevel(0, kInputLevel, 5s));    // en seco a 96 kHz
    WARN("al fallar: aviso " << sent.front().code << " (" << (sent.front().level == NoticeLevel::Error ? "error" : "?")
                             << "): " << sent.front().message << " | estado plugins.pl1.instance = " << instanceOf(e));

    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    CHECK(e.waitLevel(0, kMinus20));
    e.pumpFor(200ms);
    CHECK(plan->processedValue.load() == -1.0f);               // el plugin no lo recibió
    CHECK(near(levelParam(e.state())["value"], kRecallValue)); // el modelo, sí

    REQUIRE(e.call(simulatedDevice(48000.0, 256)).ok);
    REQUIRE(e.pumpUntil([&] { return instanceOf(e) == "ready"; }, 5s));
    CHECK(e.pumpUntil([&] { return plan->processedValue.load() == kRecallValue; }, 3s)); // D5: reenviado
    e.pumpFor(100ms);
    CHECK(e.notices("plugin.loadFailed").size() == 1); // ni otro aviso ni uno de «se recuperó»
    WARN("al recuperarse (48 kHz): estado plugins.pl1.instance = " << instanceOf(e) << " | valor que tiene el plugin = "
                                                                   << plan->processedValue.load()
                                                                   << " (el del modelo: " << kRecallValue << ")");
}

TEST_CASE("ws268 same failure is not repeated: a reopen with the same rejected format does not notify again",
          "[ws268][audio]")
{
    // CA3: otra apertura con el mismo formato rechazado (cambia sólo el bloque) no repite el aviso; un formato distinto
    // que también se rechaza, sí (el texto cambia).
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan);
    REQUIRE(e.waitReady());
    plan->rejectSampleRate = 96000.0;
    REQUIRE(e.call(simulatedDevice(96000.0, 256)).ok);
    REQUIRE(e.pumpUntil([&] { return instanceOf(e) == "loadFailed"; }, 5s));
    e.pumpFor(100ms);
    REQUIRE(e.notices("plugin.loadFailed").size() == 1);

    REQUIRE(e.call(simulatedDevice(96000.0, 128)).ok); // se vuelve a preparar a 96 kHz y vuelve a fallar
    e.pumpFor(300ms);
    CHECK(e.notices("plugin.loadFailed").size() == 1);
    CHECK(instanceOf(e) == "loadFailed");

    plan->rejectSampleRate = 44100.0;
    REQUIRE(e.call(simulatedDevice(44100.0, 256)).ok);
    REQUIRE(e.pumpUntil([&] { return e.notices("plugin.loadFailed").size() == 2; }, 5s));
    CHECK(e.notices("plugin.loadFailed").back().message.find("a 44100 Hz") != std::string::npos);
    CHECK(instanceOf(e) == "loadFailed");
    CHECK(countCode(e.diagnosticsNotices(), "plugin.loadFailed") == 2);
}

TEST_CASE("ws268 retired plugin or new session leaves no stale state", "[ws268][audio]")
{
    // CA4: con pl1 sin preparar, recrear su instancia con el mismo id (ch1 pasa a estéreo: otro ancho), quitarlo o
    // abrir otra sesión con otro pl1 no deja la marca colgada ni hereda el fallo.
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan);
    REQUIRE(e.waitReady());
    plan->rejectSampleRate = 96000.0;
    REQUIRE(e.call(simulatedDevice(96000.0, 256)).ok);
    REQUIRE(e.pumpUntil([&] { return instanceOf(e) == "loadFailed"; }, 5s));

    // Instancia nueva para el mismo pl1 (la entrada del AudioHost sobrevive): se prepara a 96 kHz y está lista.
    plan->rejectSampleRate = 0.0;
    ChannelSet stereo;
    stereo.channelId = ChannelId{1};
    stereo.in = std::vector<int>{1, 2};
    REQUIRE(e.call(stereo).ok);
    REQUIRE(e.pumpUntil([&] { return instanceOf(e) == "ready"; }, 5s));
    e.pumpFor(200ms);
    CHECK(instanceOf(e) == "ready");
    CHECK(e.notices("plugin.loadFailed").size() == 1);

    plan->rejectSampleRate = 96000.0; // otra vez sin preparar (instancia nueva: avisa otra vez)
    REQUIRE(e.call(simulatedDevice(96000.0, 128)).ok);
    REQUIRE(e.pumpUntil([&] { return instanceOf(e) == "loadFailed"; }, 5s));
    REQUIRE(e.pumpUntil([&] { return e.notices("plugin.loadFailed").size() == 2; }, 5s));

    REQUIRE(e.call(PluginRemove{PluginId{1}}).ok);
    e.pumpFor(200ms);
    CHECK_FALSE(e.state()["plugins"].contains("pl1"));

    auto other = faultySession();
    other.id = "ws268-otra";
    other.plugins.front() = faultyPluginModel(1, 0.6f);
    const auto file = e.scratch.path / "otra.backline";
    REQUIRE(saveSessionFile(file, other, false).ok);
    plan->rejectSampleRate = 0.0;
    REQUIRE(e.call(SessionLoad{pathText(file)}).ok); // 48 kHz: reabre el dispositivo
    REQUIRE(e.pumpUntil([&] { return e.state()["plugins"].contains("pl1") && instanceOf(e) == "ready"; }, 10s));
    e.pumpFor(300ms);
    CHECK(instanceOf(e) == "ready");
    CHECK(near(levelParam(e.state())["value"], 0.6f));
    CHECK(e.notices("plugin.loadFailed").size() == 2); // sólo los dos del pl1 de la sesión anterior
}

TEST_CASE("ws268 release that throws does not stop the device switch", "[ws268][audio]")
{
    // D3: release() es código del plugin. Lanza al soltar el renderer (cambio de dispositivo) y otra vez al volver a
    // preparar: se contiene en el grafo y el cambio termina, sin engine.internalError de la red por etapa.
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan);
    REQUIRE(e.waitReady());
    plan->releaseThrows = 2;
    REQUIRE(e.call(simulatedDevice(96000.0, 256)).ok);
    CHECK(plan->releaseThrows.load() == 0);
    e.pumpFor(300ms);
    CHECK(e.notices("engine.internalError").empty());
    CHECK(instanceOf(e) == "ready");
    CHECK(e.waitLevel(0, kInputLevel, 5s));
    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    CHECK(e.pumpUntil([&] { return plan->processedValue.load() == kRecallValue; }, 3s));
}

// =====================================================================================================================
// WS-264 (c1): textos cortos de `plugin.exception` y de `engine.internalError`; el detalle, sólo en el informe
// =====================================================================================================================

namespace
{
/// El único aviso `plugin.exception` de `reason` que recibió el cliente (reason vacío = el del gesto).
std::string onlyExceptionText(Rig& e, const std::string& reason)
{
    std::vector<std::string> found;
    for (const auto& notice : e.notices("plugin.exception"))
        if (notice.reason == reason)
            found.push_back(notice.message);
    REQUIRE(found.size() == 1);
    return found.front();
}

/// Líneas `plugin.exceptionDetail` del informe de `reason`.
std::vector<json> detailLines(const json& report, const std::string& reason)
{
    std::vector<json> lines;
    for (const auto& notice : report)
        if (notice["code"] == "plugin.exceptionDetail" && notice["reason"] == reason)
            lines.push_back(notice);
    return lines;
}
} // namespace

TEST_CASE("ws264 c exception text", "[ws264][audio]")
{
    // CA-c1: el aviso es `<nombre> dio un error interno al <acción>. <consecuencia>`, sin `plN`, formato ni detalle.
    {
        // valueToText en un recall
        auto plan = std::make_shared<FaultPlan>();
        Rig e(faultySession(), plan);
        REQUIRE(e.waitReady());
        plan->valueToText = -1;
        REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
        const auto text = onlyExceptionText(e, "valueToText");
        CHECK(text == "Faulty dio un error interno al mostrar un valor. El recall se aplicó entero.");
        WARN("valueToText (recall): " << text);
        CHECK(e.notices("plugin.exception").front().level == NoticeLevel::Warning);
    }
    {
        // valueToText fuera de un recall (el plugin cambia un parámetro solo)
        auto plan = std::make_shared<FaultPlan>();
        Rig e(faultySession(), plan);
        REQUIRE(e.waitReady());
        plan->valueToText = -1;
        plan->pluginChangeValue = 0.65f;
        plan->pluginChangePending = true;
        REQUIRE(e.pumpUntil([&] { return near(levelParam(e.state())["value"], 0.65f); }, 3s));
        const auto text = onlyExceptionText(e, "valueToText");
        CHECK(text == "Faulty dio un error interno al mostrar un valor. Se muestra el valor sin formato.");
        WARN("valueToText (fuera de recall): " << text);
    }
    {
        // setValue y gesto
        auto plan = std::make_shared<FaultPlan>();
        Rig e(faultySession(), plan);
        REQUIRE(e.waitReady());
        plan->setValue = 1;
        CHECK(e.call(ParamSet{PluginId{1}, ParamId{1}, 0.6f}).ok);
        const auto setText = onlyExceptionText(e, "setValue");
        CHECK(setText == "Faulty dio un error interno al fijar un parámetro. El parámetro conserva su valor.");
        WARN("setValue: " << setText);
        plan->gesture = 1;
        CHECK(e.call(ParamGesture{PluginId{1}, ParamId{1}, GesturePhase::Begin}).ok);
        const auto gestureText = onlyExceptionText(e, ""); // el gesto no lleva `reason`
        CHECK(gestureText == "Faulty dio un error interno al empezar o terminar un gesto. El gesto no se le comunica.");
        WARN("gesture: " << gestureText);
    }
    {
        // setValue en un recall con el grafo parado (recall cortado)
        auto plan = std::make_shared<FaultPlan>();
        Rig e(faultySession(), plan, {}, {}, false);
        REQUIRE(e.pumpUntil([&] { return e.state()["plugins"]["pl1"]["instance"] == "ready"; }, 10s));
        e.pumpFor(200ms);
        plan->setValue = -1;
        REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
        const auto text = onlyExceptionText(e, "setValue");
        CHECK(text == "Faulty dio un error interno al fijar un parámetro. Ese parámetro conserva su valor; el resto "
                      "del recall se aplicó.");
        WARN("setValue (recall cortado): " << text);
    }
    {
        // hasEditor y avisos del plugin (events)
        auto plan = std::make_shared<FaultPlan>();
        Rig e(faultySession(), plan);
        REQUIRE(e.waitReady());
        plan->hasEditor = -1;
        const auto noEditor = e.call(EditorOpen{PluginId{1}, {}, {}});
        CHECK_FALSE(noEditor.ok);
        plan->hasEditor = 0;
        const auto editorText = onlyExceptionText(e, "hasEditor");
        CHECK(editorText ==
              "Faulty dio un error interno al decir si tiene editor. Se trata como un plugin sin editor.");
        WARN("hasEditor: " << editorText);
        plan->events = 1;
        CHECK(e.pumpUntil([&] { return plan->events.load() == 0; }, 3s));
        e.pumpFor(100ms);
        const auto eventsText = onlyExceptionText(e, "events");
        CHECK(eventsText == "Faulty dio un error interno al atender sus avisos. Sigue sonando.");
        WARN("events: " << eventsText);
    }
}

TEST_CASE("ws264 c exception detail in report", "[ws264][audio]")
{
    // CA-c2: la etiqueta completa y el detalle de la excepción van a una línea propia del informe, no a los clientes.
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan);
    REQUIRE(e.waitReady());
    plan->setValue = 1;
    CHECK(e.call(ParamSet{PluginId{1}, ParamId{1}, 0.6f}).ok);
    e.pumpFor(100ms);

    const auto report = e.diagnosticsNotices();
    CHECK(countCode(report, "plugin.exception") == 1);
    CHECK(countCode(report, "plugin.exception", "setValue") == 1);
    const auto lines = detailLines(report, "setValue");
    REQUIRE(lines.size() == 1);
    const auto message = lines.front()["message"].get<std::string>();
    CHECK(message.find("pl1 (Faulty, ") != std::string::npos);  // la etiqueta completa
    CHECK(message.find("ws264 setValue") != std::string::npos); // lo que dijo la excepción
    WARN("informe: plugin.exceptionDetail (reason setValue): " << message);
    // No se difunde: ni el detalle ni el texto corto lo llevan.
    CHECK(e.notices("plugin.exceptionDetail").empty());
    for (const auto& notice : e.notices("plugin.exception"))
        CHECK(notice.message.find("ws264") == std::string::npos);
    // Una instancia y operación avisa una sola vez: la segunda excepción no añade línea.
    plan->setValue = 1;
    CHECK(e.call(ParamSet{PluginId{1}, ParamId{1}, 0.7f}).ok);
    e.pumpFor(100ms);
    CHECK(detailLines(e.diagnosticsNotices(), "setValue").size() == 1);
}

TEST_CASE("ws264 c internal error text", "[ws264][audio]")
{
    // CA-c3: a los clientes, el texto corto y la etapa en `reason`; el informe conserva «<etapa>: <detalle>».
    auto plan = std::make_shared<FaultPlan>();
    auto throws = std::make_shared<std::atomic<int>>(0);
    Rig e(faultySession(), plan, {},
          [throws](EngineOptions& options, const fs::path&)
          {
              options.scannerFactory = [throws](PluginCatalog&)
              { return std::unique_ptr<PluginScanner>(std::make_unique<ThrowingScanner>(throws)); };
          });
    REQUIRE(e.waitReady());
    *throws = 1;
    e.pumpOnce();
    e.pumpFor(100ms);
    const auto sent = e.notices("engine.internalError");
    REQUIRE(sent.size() == 1);
    CHECK(sent.front().level == NoticeLevel::Warning);
    CHECK(sent.front().reason == "scanner");
    CHECK(sent.front().message == "El motor tuvo un error interno y sigue funcionando.");
    WARN("cliente: engine.internalError (reason " << sent.front().reason << "): " << sent.front().message);
    int reported = 0;
    for (const auto& notice : e.diagnosticsNotices())
        if (notice["code"] == "engine.internalError")
        {
            ++reported;
            CHECK(notice["message"] == "scanner: ws264 scanner pump");
            CHECK(notice["reason"] == "scanner");
            WARN("informe: " << notice["message"].get<std::string>());
        }
    CHECK(reported == 1);
    // La ventana de 60 s sigue: un segundo fallo se anota pero no avisa de nuevo.
    *throws = 1;
    e.pumpOnce();
    e.pumpFor(100ms);
    CHECK(e.notices("engine.internalError").size() == 1);
    CHECK(stageEntries(e.diagnosticsNotices(), "scanner") == 2);
}

// =====================================================================================================================
// WS-271 (b): tests de lo que el motor ya hace (WS-271, parte b). Ningún cambio de producción: fijan textos,
// cadencias y avisos que sólo se habían leído en el código. Prefijo `ws271 ` en ASCII.
// =====================================================================================================================

namespace
{
/// Guarda en `<datos>/<name>.backline` la sesión del caso con pl1 a `value` y `id` (otra sesión, mismo pl1).
fs::path saveOtherSession(Rig& e, const std::string& id, float value, const std::string& name)
{
    auto other = faultySession();
    other.id = id;
    other.plugins.front() = faultyPluginModel(1, value);
    const auto file = e.scratch.path / (name + ".backline");
    REQUIRE(saveSessionFile(file, other, false).ok);
    return file;
}
} // namespace

TEST_CASE("ws271 exception text when measuring the editor", "[ws271][audio]")
{
    // T-b1 (QA de WS-264 c1, C1). Fija el texto de la operación `editor`: el plugin lanza al medir su editor en frío
    // (EngineOptions::coldEditorMeasure, mantenimiento posterior a la carga). Aviso `plugin.exception` con
    // reason `editor`, «<nombre> dio un error interno al medir su editor. Su editor se abrirá sin tamaño guardado.»,
    // una sola vez, y el informe lleva el detalle aparte. La medida del arranque (plugin sin editor) ya pasó antes de
    // que el cliente conectara: la instancia nueva de una sesión cargada es la que se mide con el aviso a la vista.
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan, {}, [](EngineOptions& options, const fs::path&) { options.coldEditorMeasure = true; });
    REQUIRE(e.waitReady());
    e.pumpFor(200ms);
    CHECK(e.notices("plugin.exception").empty());

    plan->editorPresent = true;
    plan->measureEditor = 1;
    const auto file = saveOtherSession(e, "ws271-b1", 0.6f, "medir-editor");
    REQUIRE(e.call(SessionLoad{pathText(file)}).ok);
    REQUIRE(e.pumpUntil([&] { return plan->measureEditor.load() == 0; }, 5s)); // llegó a measureEditor()
    e.pumpFor(200ms);
    const auto text = onlyExceptionText(e, "editor");
    CHECK(text == "Faulty dio un error interno al medir su editor. Su editor se abrirá sin tamaño guardado.");
    WARN("editor (medida en frío): " << text);
    checkSingleException(e, "editor", "sin tamaño guardado");
    const auto lines = detailLines(e.diagnosticsNotices(), "editor");
    REQUIRE(lines.size() == 1);
    CHECK(lines.front()["message"].get<std::string>().find("ws271 measureEditor") != std::string::npos);
    CHECK(instanceOf(e) == "ready"); // la instancia sigue: sólo se queda sin tamaño guardado
    plan->editorPresent = false;
}

TEST_CASE("ws271 exception text when setting a parameter of a new instance", "[ws271][audio]")
{
    // T-b2 (QA de WS-264 c1). Una sesión que se carga sin blob de estado fija los parámetros de la instancia nueva con
    // setValue(); si lanza, el aviso dice que ese parámetro se queda en su valor por defecto (no «conserva su valor»,
    // que es el de un `param.set`), y la instancia termina con el valor por defecto, no con el de la sesión.
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan);
    REQUIRE(e.waitReady());
    const auto file = saveOtherSession(e, "ws271-b2", 0.6f, "valor-nuevo");

    plan->setValue = 1;
    REQUIRE(e.call(SessionLoad{pathText(file)}).ok);
    REQUIRE(e.pumpUntil([&] { return instanceOf(e) == "ready"; }, 10s));
    e.pumpFor(200ms);
    CHECK(plan->setValue.load() == 0); // llegó a setValue()
    const auto text = onlyExceptionText(e, "setValue");
    CHECK(text == "Faulty dio un error interno al fijar un parámetro. El parámetro se queda en su valor por defecto.");
    WARN("setValue (instancia nueva): " << text);
    checkSingleException(e, "setValue", "valor por defecto");
    CHECK(near(levelParam(e.state())["value"], kFaultyDefault));
}

TEST_CASE("ws271 internal error: five report lines per stage and window, one notice per stage", "[ws271][audio]")
{
    // T-b3 (puntos 8 y 12 de WS-271). Una etapa que falla en cada vuelta deja como mucho 5 entradas en el informe por
    // ventana de 60 s y avisa una sola vez: el escáner lanza 7 veces seguidas. Otra etapa (`audio`) que también falla
    // avisa por su cuenta, con su propia ventana y sus propias entradas, sin tocar las del escáner. La reapertura de la
    // ventana (60 s) queda fuera (WS-271 D7).
    auto plan = std::make_shared<FaultPlan>();
    auto throws = std::make_shared<std::atomic<int>>(0);
    Rig e(faultySession(), plan, {},
          [throws](EngineOptions& options, const fs::path&)
          {
              options.scannerFactory = [throws](PluginCatalog&)
              { return std::unique_ptr<PluginScanner>(std::make_unique<ThrowingScanner>(throws)); };
          });
    REQUIRE(e.waitReady());

    *throws = 7;
    for (int i = 0; i < 7; ++i)
        e.pumpOnce(); // sin try: si la excepción sale de pump(), el caso falla
    CHECK(throws->load() == 0);
    e.pumpFor(100ms);
    CHECK(e.notices("engine.internalError").size() == 1);
    CHECK(e.notices("engine.internalError", "scanner").size() == 1);
    CHECK(stageEntries(e.diagnosticsNotices(), "scanner") == 5); // 7 fallos, 5 líneas

    // La etapa `audio` falla dos veces (costura `find`, como `ws264 audio stage barrier`): su propio aviso y sus
    // líneas.
    const auto file = saveOtherSession(e, "ws271-b3", 0.6f, "etapa-audio");
    plan->find = 2;
    CHECK(e.call(SessionLoad{pathText(file)}).ok);
    REQUIRE(e.pumpUntil([&] { return instanceOf(e) == "ready"; }, 10s));
    e.pumpFor(100ms);
    CHECK(plan->find.load() == 0);
    CHECK(e.notices("engine.internalError").size() == 2);
    CHECK(e.notices("engine.internalError", "audio").size() == 1);
    CHECK(e.notices("engine.internalError", "scanner").size() == 1);
    const auto report = e.diagnosticsNotices();
    CHECK(stageEntries(report, "audio") == 1);
    CHECK(stageEntries(report, "scanner") == 5); // las del escáner no cambian
    WARN("avisos engine.internalError a los clientes = "
         << e.notices("engine.internalError").size() << " | líneas del informe: scanner = "
         << stageEntries(report, "scanner") << ", audio = " << stageEntries(report, "audio"));
}

TEST_CASE("ws271 plugin.exception is notified again for a new instance", "[ws271][audio]")
{
    // T-b4 (punto 13). `plugin.exception` sale una vez por instancia y operación; si la instancia se vuelve a crear
    // (aquí ch1 pasa a estéreo: otro ancho), la instancia nueva es otra y avisa de nuevo si vuelve a fallar. Una
    // segunda excepción de la misma instancia no añade aviso.
    auto plan = std::make_shared<FaultPlan>();
    Rig e(faultySession(), plan);
    REQUIRE(e.waitReady());

    plan->valueToText = -1;
    plan->pluginChangeValue = 0.65f;
    plan->pluginChangePending = true;
    REQUIRE(e.pumpUntil([&] { return near(levelParam(e.state())["value"], 0.65f); }, 3s));
    e.pumpFor(100ms);
    CHECK(onlyExceptionText(e, "valueToText") ==
          "Faulty dio un error interno al mostrar un valor. Se muestra el valor sin formato.");
    plan->pluginChangeValue = 0.55f; // la misma instancia vuelve a fallar: ningún aviso nuevo
    plan->pluginChangePending = true;
    REQUIRE(e.pumpUntil([&] { return near(levelParam(e.state())["value"], 0.55f); }, 3s));
    e.pumpFor(100ms);
    CHECK(e.notices("plugin.exception", "valueToText").size() == 1);

    ChannelSet stereo; // instancia nueva para el mismo pl1
    stereo.channelId = ChannelId{1};
    stereo.in = std::vector<int>{1, 2};
    REQUIRE(e.call(stereo).ok);
    REQUIRE(e.pumpUntil([&] { return e.notices("plugin.exception", "valueToText").size() == 2; }, 5s));
    e.pumpFor(100ms);
    CHECK(e.notices("plugin.exception", "valueToText").size() == 2);
    CHECK(instanceOf(e) == "ready");
    WARN("avisos plugin.exception (valueToText) tras recrear la instancia = "
         << e.notices("plugin.exception", "valueToText").size());
}
