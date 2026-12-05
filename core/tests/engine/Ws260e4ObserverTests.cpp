// WS-260 (e4): observadores (EngineObserver), ajuste del recall (RecallShaper) y los dos primeros pasos de e4 (un
// codigo de error ajeno y un allowedInShow que lanza). Motor real con los modulos de Ws260TestModule.h. El hilo del
// test hace de main (start, pump y stop) y el cliente manda sin bloquear, asi que el hilo de cada enganche se compara
// con el del test. Con audio, el simulado en tiempo real envuelto (patron de Ws179PanicMeasureTests.cpp): su
// takeXrunCuts entrega los cortes que pide el test y una sonda del renderer anota el hilo del callback y los picos de
// las salidas 1 y 2, sin asignar ni bloquear. Carpetas de datos en `build/tmp-ws-260/`. Nombres de TEST_CASE en
// ASCII; sin plugins ni dispositivos reales.

#include "../protocol/Ws025Support.h"
#include "../support/ScopedTestThread.h"
#include "FaultyPluginFormat.h" // WS-264 (a): el plugin de prueba de la ronda 2 (hallazgo 5)
#include "Ws260TestModule.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/control/MidiInput.h"
#include "backlinedsp/edition/EngineExtension.h"
#include "backlinedsp/params/ParameterModel.h"
#include "backlinedsp/plugins/PluginFormat.h"
#include "backlinedsp/plugins/PluginInstance.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"
#include "protocol/Env.h"

#include <juce_osc/juce_osc.h> // ronda 2: OSC real por loopback (como ControlEngineTests.cpp)

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <stdexcept>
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
using Clock = std::chrono::steady_clock;

constexpr float kInputLevel = 0.5f;          ///< entrada constante del simulado
constexpr std::uint32_t kInjectedMarker = 7; ///< driverXruns de los cortes que inyecta el test

/// Carpeta de datos propia del caso, dentro de `build/tmp-ws-260/`; BACKLINEDSP_DATA_DIR apunta a ella mientras viva.
class Scratch
{
public:
    Scratch()
    {
        static std::atomic<int> counter{0};
        path = fs::path(BACKLINEDSP_TEST_SCRATCH_260) /
               ("e4-" + std::to_string(Clock::now().time_since_epoch().count()) + "-" + std::to_string(counter++));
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
        fs::remove_all(path, ec); // la creo yo, dentro de build/tmp-ws-260/
    }

    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;

    fs::path path;

private:
    std::string previous_;
};

/// Sonda entre el motor de audio y el renderer: hilo del callback y picos de las salidas 1 y 2 (el mínimo desde arm()).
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
        if (!threadKnown.load(std::memory_order_acquire))
        {
            audioThread = std::this_thread::get_id();
            threadKnown.store(true, std::memory_order_release);
        }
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
    std::atomic<bool> threadKnown{false};
    std::thread::id audioThread; ///< se escribe una vez antes de threadKnown (release)
    std::atomic<float> lastPeak[2]{0.0f, 0.0f};
    std::atomic<float> minPeak[2]{10.0f, 10.0f};
    std::atomic<bool> armed{false};
    std::atomic<std::uint64_t> blocks{0};
};

/// AudioEngine que delega en el simulado, mete la sonda entre el motor y el renderer y entrega en takeXrunCuts (main)
/// los cortes que pida el test (driverXruns = kInjectedMarker).
class InjectingAudioEngine final : public AudioEngine
{
public:
    InjectingAudioEngine(std::unique_ptr<AudioEngine> inner, ProbeRenderer& probe, std::atomic<int>& inject)
        : inner_(std::move(inner)), probe_(probe), inject_(inject)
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
        auto count = inner_->takeXrunCuts(out);
        for (int pending = inject_.exchange(0); pending > 0; --pending)
        {
            XrunCut cut;
            cut.kind = XrunKind::Driver;
            cut.source = XrunSource::Driver;
            cut.monotonicNs =
                std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
            cut.wallTimeMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::system_clock::now().time_since_epoch())
                                 .count();
            cut.driverXruns = kInjectedMarker;
            out.push_back(cut);
            ++count;
        }
        return count;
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
    std::atomic<int>& inject_;
};

enum class Audio
{
    Off,
    Simulated ///< el simulado en tiempo real, envuelto por InjectingAudioEngine
};

/// Ajuste de las opciones antes de arrancar (ronda 2): recibe también la carpeta de datos, ya creada, para dejar en
/// ella lo que el motor lee al arrancar (autoguardados, la caché del catálogo).
using Tweak = std::function<void(EngineOptions&, const fs::path& dataDirectory)>;

/// Motor real con `session`, los módulos de `factory` y un cliente `cli` local conectado. El hilo del test es main:
/// start(), pump() y stop() se llaman desde aquí; el cliente manda sin bloquear y se le lee entre pump y pump.
class ObserverRig
{
public:
    ObserverRig(const SessionModel& session, Factory factory, Audio audio = Audio::Off, const Tweak& tweak = {})
    {
        sessionFile = scratch.path / "ws260e4.backline";
        REQUIRE(saveSessionFile(sessionFile, session, false).ok);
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
        options.modules = std::move(factory);
        options.audio = EngineAudioMode::Off;
        if (audio == Audio::Simulated)
        {
            options.audio = EngineAudioMode::Device;
            options.audioEngineFactory = [this]
            {
                audio_detail::SimulatedAudioOptions simulated;
                simulated.inputs = 2;
                simulated.outputs = 2;
                simulated.realtime = true;
                simulated.input = [](int, std::int64_t) { return kInputLevel; };
                return std::make_unique<InjectingAudioEngine>(audio_detail::createSimulatedAudioEngine(simulated),
                                                              probe, injectCuts);
            };
            options.pluginFormats = [] { return std::vector<std::unique_ptr<PluginFormat>>{}; };
        }
        if (tweak)
            tweak(options, scratch.path);
        engine = createEngine(options);
        mainThread = std::this_thread::get_id();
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

    ~ObserverRig()
    {
        stop();
    }

    ObserverRig(const ObserverRig&) = delete;
    ObserverRig& operator=(const ObserverRig&) = delete;

    /// Para el motor (los módulos anotan `stop`). Idempotente.
    void stop()
    {
        client.close();
        if (engine)
            engine->stop();
    }

    /// Un pump de main y lo que haya llegado al cliente (a `seen_`).
    void pumpOnce(bool read = true)
    {
        engine->pump();
        juce.runFor(1);
        if (read)
            while (auto message = client.receive(0ms))
                seen_.push_back(std::move(*message));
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

    /// Manda `command` y bombea hasta su `result`; lo que llegó antes queda en `seen` (si se pide).
    Result call(const Command& command, std::vector<ServerMessage>* seen = nullptr)
    {
        seen_.clear();
        const auto id = client.sendCommand(command);
        const auto deadline = Clock::now() + 10s;
        while (Clock::now() < deadline)
        {
            pumpOnce();
            for (std::size_t i = 0; i < seen_.size(); ++i)
                if (const auto* result = std::get_if<Result>(&seen_[i]); result && result->requestId == id)
                {
                    if (seen != nullptr)
                        seen->assign(seen_.begin(), seen_.begin() + static_cast<std::ptrdiff_t>(i));
                    return *result;
                }
        }
        FAIL("sin result para el comando");
        return {};
    }

    Result ext(const std::string& type, const std::string& data = "{}")
    {
        return call(Command{ExtensionCommand{type, data}});
    }

    /// Documento de estado actual (state.get).
    json state()
    {
        std::vector<ServerMessage> seen;
        call(StateGet{}, &seen);
        for (const auto& message : seen)
            if (const auto* full = std::get_if<StateFull>(&message))
                return json::parse(full->state);
        FAIL("state.get no devolvio state.full");
        return {};
    }

    /// Los avisos del informe de diagnostico (el anillo del motor).
    json diagnosticsNotices()
    {
        const auto result = call(DiagnosticsReport{"json", true});
        REQUIRE(result.ok);
        const auto report = json::parse(json::parse(result.data)["text"].get<std::string>());
        return report["notices"];
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el último en destruirse
    Scratch scratch;
    ProbeRenderer probe;            ///< antes que el motor: el motor la usa hasta destruirse
    std::atomic<int> injectCuts{0}; ///< cortes que entregará el próximo takeXrunCuts
    std::shared_ptr<MidiInbox> inbox = std::make_shared<MidiInbox>(64);
    fs::path sessionFile;
    std::unique_ptr<Engine> engine;
    EngineClient client;
    std::thread::id mainThread;

private:
    std::vector<ServerMessage> seen_;
};

int countCode(const json& notices, const std::string& code)
{
    int total = 0;
    for (const auto& notice : notices)
        if (notice["code"] == code)
            ++total;
    return total;
}

ProbeOptions opts(const std::string& id)
{
    ProbeOptions options;
    options.id = id;
    return options;
}

/// Fábrica de módulos observadores (TestObserverModule) con esos ids, en ese orden.
Factory observers(const std::shared_ptr<ProbeLog>& log, std::vector<std::string> ids)
{
    return [log, ids = std::move(ids)]
    {
        std::vector<std::unique_ptr<EngineModule>> modules;
        for (const auto& id : ids)
            modules.push_back(std::make_unique<TestObserverModule>(opts(id), log));
        return modules;
    };
}

/// Fábrica de módulos que ajustan el recall (TestShaperModule), en ese orden.
Factory shapers(const std::shared_ptr<ProbeLog>& log, std::vector<std::pair<std::string, ShapeOptions>> list)
{
    return [log, list = std::move(list)]
    {
        std::vector<std::unique_ptr<EngineModule>> modules;
        for (const auto& [id, shape] : list)
            modules.push_back(std::make_unique<TestShaperModule>(opts(id), log, shape));
        return modules;
    };
}

/// Fábrica con un `test.probe` sin observadores ni ajustes (el de e2 y e3).
Factory plainProbe(const std::shared_ptr<ProbeLog>& log)
{
    return [log]
    {
        std::vector<std::unique_ptr<EngineModule>> modules;
        modules.push_back(std::make_unique<TestProbeModule>(ProbeOptions{}, log));
        return modules;
    };
}

ShapeOptions drop(std::vector<ChannelId> channels)
{
    ShapeOptions shape;
    shape.dropChannels = std::move(channels);
    return shape;
}

Snapshot& snapshotOf(SessionModel& session, std::uint32_t id)
{
    const auto found = std::find_if(session.snapshots.begin(), session.snapshots.end(),
                                    [&](const Snapshot& snapshot) { return snapshot.id == SnapshotId{id}; });
    REQUIRE(found != session.snapshots.end());
    return *found;
}

SnapshotChannel& snapshotChannel(Snapshot& snapshot, std::uint32_t id)
{
    const auto found = std::find_if(snapshot.channels.begin(), snapshot.channels.end(),
                                    [&](const SnapshotChannel& channel) { return channel.channel == ChannelId{id}; });
    REQUIRE(found != snapshot.channels.end());
    return *found;
}

ParamProjection& paramOf(SessionModel& session, std::uint32_t plugin, std::uint32_t param)
{
    const auto model = std::find_if(session.plugins.begin(), session.plugins.end(),
                                    [&](const PluginModel& candidate) { return candidate.id == PluginId{plugin}; });
    REQUIRE(model != session.plugins.end());
    const auto found = std::find_if(model->params.begin(), model->params.end(),
                                    [&](const ParamProjection& projection) { return projection.id == ParamId{param}; });
    REQUIRE(found != model->params.end());
    return *found;
}

/// La sesión del fixture (ch1 con pl1 y pl2, ch2, ch3, ch4, bus ch5, sn1) con valores que hacen visible cada parte de
/// un recall: sn1 lleva ch2 a -12 dB y ch3 a -9 dB (ahora 0 y -3), pl1/2 a 0,4667 (ahora 0,1), pl1/1 a 0,4213 (ahora
/// 0,9) y pl2 en bypass (ahora no); ch1 pasa de 0 a 1,5 dB. Ronda 2: ch1 tiene un envío nd1 al bus ch5 a -6 dB y sn1 lo
/// lleva a -10 dB. Sin snapshot activo.
SessionModel recallSession()
{
    auto session = routingSession();
    session.activeSnapshot.reset();
    auto& sn1 = snapshotOf(session, 1);
    snapshotChannel(sn1, 2).gainDb = -12.0f;
    snapshotChannel(sn1, 3).gainDb = -9.0f;
    paramOf(session, 1, 2).value = 0.1f;
    paramOf(session, 1, 1).value = 0.9f;
    SendModel send;
    send.id = makeNodeId(NodeSpace::Host, 1); // "nd1": los envíos viven en el espacio de nodos Host
    send.toBus = ChannelId{5};
    send.gainDb = -6.0f;
    session.channels.front().sends.push_back(send); // ch1
    sn1.sends.push_back({makeNodeId(NodeSpace::Host, 1), -10.0f, false, {}});
    session.nextId.nd = 2;
    return session;
}

/// `gainDb` del primer envío de `channel` en el estado publicado.
float sendGainOf(const json& state, const std::string& channel)
{
    return state["channels"][channel]["sends"].at(0)["gainDb"].get<float>();
}

/// `snapshots` de un archivo de sesión guardado.
json savedSnapshots(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    REQUIRE(in.good());
    return json::parse(in)["snapshots"];
}

float gainOf(const json& state, const std::string& channel)
{
    return state["channels"][channel]["gainDb"].get<float>();
}

/// Sesión con audio: ch1 (entrada 1 -> salida 1) y ch2 (2 -> 2) a 0 dB; sn1 los lleva a los dos a -20 dB.
SessionModel audioSession()
{
    SessionModel session;
    session.id = "ws260e4-audio";
    session.name = "WS-260 e4";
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
    Snapshot sn1;
    sn1.id = SnapshotId{1};
    sn1.name = "Bajo";
    sn1.channels = {{ChannelId{1}, -20.0f, false, {}}, {ChannelId{2}, -20.0f, false, {}}};
    session.snapshots.push_back(sn1);
    session.nextId = {3, 1, 2, 1};
    return session;
}

/// Los enganches de `module` no corren en el hilo del callback ni en otro que no sea main (el del test).
void checkAllOnMain(const ProbeLog& log, const std::string& module, std::thread::id mainThread,
                    std::optional<std::thread::id> audioThread = std::nullopt)
{
    int checked = 0;
    for (const auto& entry : log.entries())
        if (entry.module == module)
        {
            CAPTURE(entry.hook);
            CHECK(entry.thread == mainThread);
            if (audioThread)
                CHECK(entry.thread != *audioThread);
            ++checked;
        }
    CHECK(checked > 0);
}
// --- Ronda 2 (hallazgos 2-5 del QA) ----------------------------------------------------------------------------------

/// La sesión del fixture sin snapshot activo, con sn2 (copia de sn1 con ch1 a -6 dB y sin disparo), un binding MIDI de
/// paso de cue (nota 37 del canal 1: siguiente snapshot) y OSC de entrada en un puerto efímero (state.control.oscPort).
SessionModel stepAndOscSession()
{
    auto session = routingSession();
    session.activeSnapshot.reset();
    Snapshot second = snapshotOf(session, 1);
    second.id = SnapshotId{2};
    second.name = "Cancion 2";
    second.trigger.reset();
    snapshotChannel(second, 1).gainDb = -6.0f;
    session.snapshots.push_back(second);
    session.nextId.sn = 3;
    ControlAction step;
    step.kind = ControlActionKind::StepSnapshot;
    step.step = 1;
    const auto source = parseMidiSource("note:1:37");
    REQUIRE(source.has_value());
    session.control.bindings = {{1, *source, step, "Siguiente"}};
    session.control.nextBindingId = 2;
    session.control.osc.enabled = true;
    session.control.osc.inPort = 0; // efímero
    return session;
}

/// Deja en `<datos>/Autosave` el autoguardado de `session` que deja un cierre no limpio, más nuevo que `original`
/// (vacío = la sesión nunca se guardó a mano). Patrón de Ws249aTests.cpp.
void plantAutosave(const fs::path& data, const SessionModel& session, const fs::path& original)
{
    const auto dir = data / "Autosave";
    fs::create_directories(dir);
    REQUIRE(saveSessionFile(dir / (session.id + ".backline"), session, false).ok);
    const json meta = {{"original", original.empty() ? std::string() : pathText(original)}, {"originalSavedUnixMs", 0}};
    std::ofstream(dir / (session.id + ".meta.json"), std::ios::binary) << meta.dump(2);
    if (!original.empty())
    {
        std::error_code ec;
        fs::last_write_time(original, fs::file_time_type::clock::now() - std::chrono::hours(2), ec);
    }
}

/// Hallazgo 5: plugin de prueba (formato LV2 de prueba, sin JUCE). WS-264 (a): es el de FaultyPluginFormat.h; desde
/// que la capa 1 contiene las excepciones del plugin (un texto que lanza ya no sale del recall), la trampa es la
/// costura `find` del lado del host: deja pasar la línea base del recall por diferencias y lanza al montar el plan del
/// recall (recallSnapshot), así que applyEditToModel lanza con la copia ajustada puesta. process() no toca el audio
/// (pasa tal cual) y sólo adopta los eventos del recall.
constexpr float kThrowValue = 0.8f;

/// audioSession() con el plugin de prueba en ch1 (parámetro 1 a 0,2) y sn1 llevándolo a kThrowValue.
SessionModel throwingSession()
{
    auto session = audioSession();
    session.plugins.push_back(faultyPluginModel(1));
    session.channels.front().chain = {PluginId{1}};
    session.snapshots.front().plugins = {SnapshotPlugin{PluginId{1}, false, {{ParamId{1}, kThrowValue}}, {}}};
    session.nextId.pl = 2;
    return session;
}
} // namespace

// --- Primeros pasos de e4 (condiciones del QA de e3) ---------------------------------------------------------------

TEST_CASE("ws260e4 foreign error code: only the module's own codes and license.required travel as moduleCode",
          "[ws260e4]")
{
    auto log = std::make_shared<ProbeLog>();
    ObserverRig e(routingSession(), plainProbe(log));

    // Propios y license.required: tal cual, como moduleCode.
    for (const std::string code : {"test.probe.busy", "license.required"})
    {
        CAPTURE(code);
        const auto result = e.ext("test.probe.code", R"({"code":")" + code + R"("})");
        CHECK_FALSE(result.ok);
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::Internal);
        CHECK(result.error->moduleCode == code);
        CHECK(result.error->message == "Código de prueba");
    }
    // Uno de core: como ese código, sin moduleCode.
    const auto core = e.ext("test.probe.code", R"({"code":"notFound.snapshot"})");
    REQUIRE(core.error.has_value());
    CHECK(core.error->code == ErrorCode::NotFoundSnapshot);
    CHECK(core.error->moduleCode.empty());

    // Ajenos: `internal` sin moduleCode y `module.badResult` en el informe; el motor sigue.
    const std::vector<std::string> foreign{"other.mod.x", "test.probex.y", "test.probe.", "texto libre"};
    for (const auto& code : foreign)
    {
        CAPTURE(code);
        const auto result = e.ext("test.probe.code", R"({"code":")" + code + R"("})");
        CHECK_FALSE(result.ok);
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::Internal);
        CHECK(result.error->moduleCode.empty());
        CHECK(result.error->message == "El módulo «test.probe» falló al atender «test.probe.code»");
        CHECK(e.ext("test.probe.echo", R"({"after":1})").ok);
    }
    const auto notices = e.diagnosticsNotices();
    CHECK(countCode(notices, "module.badResult") == static_cast<int>(foreign.size()));
    CHECK(countCode(notices, "other.mod.x") == 0); // el código ajeno nunca sale como código
    CHECK(countCode(notices, "license.required") == 1);
    CHECK(countCode(notices, "test.probe.busy") == 1);
}

TEST_CASE("ws260e4 allowedInShow throws: internal and module.failed, and handle is not called", "[ws260e4]")
{
    auto log = std::make_shared<ProbeLog>();
    ObserverRig e(routingSession(), plainProbe(log));
    REQUIRE(e.call(ShowSet{true}).ok);
    const int handled = log->count("handle");

    const auto result = e.ext("test.probe.showThrow");
    CHECK_FALSE(result.ok);
    REQUIRE(result.error.has_value());
    CHECK(result.error->code == ErrorCode::Internal);
    CHECK(result.error->moduleCode.empty());
    CHECK(result.error->message == "El módulo «test.probe» falló al atender «test.probe.showThrow»");
    CHECK(log->count("handle") == handled);
    CHECK(log->count("allowedInShow") == 1);

    CHECK(e.ext("test.probe.echo").ok); // el motor sigue, también con SHOW
    const auto notices = e.diagnosticsNotices();
    int failed = 0;
    for (const auto& notice : notices)
        if (notice["code"] == "module.failed")
        {
            ++failed;
            CHECK(notice["message"].get<std::string>().find("allowedInShow") != std::string::npos);
            CHECK(notice["reason"] == "probe allowedInShow");
        }
    CHECK(failed == 1);
}

// --- CA-e4-1 y CA-e4-2: observadores ---------------------------------------------------------------------------------

TEST_CASE("ws260e4 observer: session, recall, SHOW and save hooks in order and only when they happen", "[ws260e4]")
{
    auto log = std::make_shared<ProbeLog>();
    ObserverRig e(routingSession(), observers(log, {"test.probe"}));
    const auto saved = e.scratch.path / "guardada.backline";

    CHECK(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    CHECK(e.call(ShowSet{true}).ok);
    CHECK(e.call(ShowSet{true}).ok); // no cambia: sin enganche
    CHECK(e.call(ShowSet{false}).ok);
    CHECK(e.call(SessionSave{pathText(saved)}).ok);
    CHECK_FALSE(e.call(SessionLoad{pathText(e.scratch.path / "no-existe.backline")}).ok); // falla: sin enganche
    CHECK(e.call(SessionNew{}).ok);
    e.stop();

    CHECK(log->hooks("test.probe") ==
          "start, sessionLoaded, snapshotRecalled:sn1, showMode:1, showMode:0, sessionSaved:" + pathText(saved) +
              ", sessionLoaded, stop");
    checkAllOnMain(*log, "test.probe", e.mainThread);
}

TEST_CASE("ws260e4 observer order: with two modules every hook runs in registration order", "[ws260e4]")
{
    auto log = std::make_shared<ProbeLog>();
    ObserverRig e(routingSession(), observers(log, {"test.alpha", "test.beta"}));
    const auto saved = e.scratch.path / "guardada.backline";

    CHECK(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    CHECK(e.call(ShowSet{true}).ok);
    CHECK(e.call(ShowSet{false}).ok);
    CHECK(e.call(SessionSave{pathText(saved)}).ok);
    CHECK(e.call(SessionNew{}).ok);
    e.stop();

    std::string expected;
    const std::vector<std::string> hooks{"start",        "sessionLoaded", "snapshotRecalled:sn1",
                                         "showMode:1",   "showMode:0",    "sessionSaved:" + pathText(saved),
                                         "sessionLoaded"};
    for (const auto& hook : hooks)
        expected += (expected.empty() ? "" : "; ") + ("test.alpha:" + hook) + "; test.beta:" + hook;
    expected += "; test.beta:stop; test.alpha:stop"; // stop, en orden inverso (e2)
    CHECK(log->allHooks() == expected);
}

TEST_CASE("ws260e4 midi: a Program Change recall reaches onSnapshotRecalled with activeSnapshot already set",
          "[ws260e4]")
{
    auto log = std::make_shared<ProbeLog>();
    auto session = routingSession();
    session.activeSnapshot.reset(); // así se ve que el motor lo fija antes del enganche
    ObserverRig e(session, observers(log, {"test.probe"}));
    REQUIRE(e.state()["activeSnapshot"].is_null());

    // sn1 se dispara con PC 0 del canal 1 (disparo del propio snapshot, ADR-0004 §6).
    REQUIRE(e.inbox->push({MidiKind::ProgramChange, 1, 0, 0}));
    REQUIRE(e.pumpUntil([&] { return log->count("snapshotRecalled:sn1") == 1; }));

    for (const auto& entry : log->entries())
        if (entry.hook == "snapshotRecalled:sn1")
        {
            CHECK(entry.detail == "sn1"); // host.session().activeSnapshot dentro del enganche
            CHECK(entry.thread == e.mainThread);
        }
    CHECK(e.state()["activeSnapshot"] == "sn1");
}

// --- CA-e4-4 y CA-e4-5: ajuste del recall
// -----------------------------------------------------------------------------

TEST_CASE("ws260e4 shaper: a recall without ch2 leaves ch2 alone and the stored snapshot untouched", "[ws260e4]")
{
    auto log = std::make_shared<ProbeLog>();
    ObserverRig e(recallSession(), shapers(log, {{"test.probe", drop({ChannelId{2}})}}));
    const auto before = e.state();
    REQUIRE(gainOf(before, "ch1") == 0.0f);
    REQUIRE(gainOf(before, "ch2") == 0.0f);

    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    const auto after = e.state();
    CHECK(gainOf(after, "ch1") == 1.5f);       // del snapshot
    CHECK(gainOf(after, "ch2") == 0.0f);       // quitado del recall: como estaba (el snapshot dice -12)
    CHECK(gainOf(after, "ch3") == -9.0f);      // el resto, del snapshot
    CHECK(sendGainOf(after, "ch1") == -10.0f); // también el envío (ronda 2)
    CHECK(after["activeSnapshot"] == "sn1");
    CHECK(after["snapshots"] == before["snapshots"]); // el publicado no cambia

    // La sesión guardada después lleva el snapshot completo, igual que el de la sesión de partida.
    const auto saved = e.scratch.path / "despues.backline";
    REQUIRE(e.call(SessionSave{pathText(saved)}).ok);
    CHECK(savedSnapshots(saved) == savedSnapshots(e.sessionFile));
    CHECK(log->hooks("test.probe") ==
          "start, sessionLoaded, shape, snapshotRecalled:sn1, sessionSaved:" + pathText(saved));

    // Un segundo recall también se ajusta (la copia es nueva cada vez).
    ChannelSet reset;
    reset.channelId = ChannelId{1};
    reset.gainDb = 0.0f;
    REQUIRE(e.call(reset).ok);
    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    CHECK(gainOf(e.state(), "ch1") == 1.5f);
    CHECK(gainOf(e.state(), "ch2") == 0.0f);
    CHECK(log->count("shape") == 2);
}

TEST_CASE("ws260e4 shaper chain: two modules remove channels, a plugin and a parameter in registration order",
          "[ws260e4]")
{
    auto log = std::make_shared<ProbeLog>();
    ShapeOptions alpha;
    alpha.dropChannels = {ChannelId{2}};
    alpha.dropPlugins = {PluginId{2}};
    alpha.dropSends = {makeNodeId(NodeSpace::Host, 1)}; // ronda 2: también un envío (nd1)
    ShapeOptions beta;
    beta.dropChannels = {ChannelId{3}};
    beta.dropParams = {ParamAddress{PluginId{1}, ParamId{2}}};
    ObserverRig e(recallSession(), shapers(log, {{"test.alpha", alpha}, {"test.beta", beta}}));
    const auto before = e.state();

    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    const auto after = e.state();
    CHECK(gainOf(after, "ch1") == 1.5f);
    CHECK(gainOf(after, "ch2") == 0.0f);               // alpha
    CHECK(gainOf(after, "ch3") == -3.0f);              // beta
    CHECK(sendGainOf(after, "ch1") == -6.0f);          // alpha quitó nd1 (el snapshot dice -10)
    CHECK(after["plugins"]["pl2"]["bypass"] == false); // alpha quitó pl2 (el snapshot lo pone en bypass)
    CHECK(std::fabs(after["plugins"]["pl1"]["params"]["2"]["value"].get<double>() - 0.1) < 1e-6);    // beta
    CHECK(std::fabs(after["plugins"]["pl1"]["params"]["1"]["value"].get<double>() - 0.4213) < 1e-6); // recallado
    CHECK(after["snapshots"] == before["snapshots"]);
    CHECK(log->allHooks().find("test.alpha:shape; test.beta:shape; test.alpha:snapshotRecalled:sn1; "
                               "test.beta:snapshotRecalled:sn1") != std::string::npos);
}

TEST_CASE("ws260e4 shaper rejected: adding or changing anything, or throwing, recalls the whole snapshot", "[ws260e4]")
{
    using Fault = ShapeOptions::Fault;
    // Ronda 2 (hallazgo 1 del QA): un caso por cada campo que compara isRecallSubset.
    for (const auto fault : {Fault::AddChannel,
                             Fault::ChangeGain,
                             Fault::ChangeParam,
                             Fault::AddParam,
                             Fault::Rename,
                             Fault::Reorder,
                             Fault::Throw,
                             Fault::ChangeMute,
                             Fault::ChangeChannelUnknown,
                             Fault::ChangeBypass,
                             Fault::ChangePluginUnknown,
                             Fault::AddSend,
                             Fault::ChangeSendGain,
                             Fault::ChangeSendMute,
                             Fault::ChangeSendUnknown,
                             Fault::ChangeColor,
                             Fault::ChangeKeyTrigger,
                             Fault::ChangeTrigger,
                             Fault::ChangeUnknown,
                             Fault::ChangeUnknownScope,
                             Fault::ChangeTriggerUnknown,
                             Fault::ChangeTriggerMidiUnknown,
                             Fault::ChangeTriggerForeignMidi})
    {
        CAPTURE(static_cast<int>(fault));
        auto log = std::make_shared<ProbeLog>();
        auto shape = drop({ChannelId{2}}); // un ajuste válido más lo que no se puede hacer
        shape.fault = fault;
        ObserverRig e(recallSession(), shapers(log, {{"test.probe", shape}}));
        const auto before = e.state();

        REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
        const auto after = e.state();
        CHECK(gainOf(after, "ch1") == 1.5f);
        CHECK(gainOf(after, "ch2") == -12.0f); // recall completo: ch2 también
        CHECK(sendGainOf(after, "ch1") == -10.0f);
        CHECK(after["plugins"]["pl2"]["bypass"] == true);
        CHECK(after["activeSnapshot"] == "sn1");
        CHECK(after["snapshots"] == before["snapshots"]); // el guardado, intacto
        const auto saved = e.scratch.path / "despues.backline";
        REQUIRE(e.call(SessionSave{pathText(saved)}).ok);
        CHECK(savedSnapshots(saved) == savedSnapshots(e.sessionFile));

        const auto notices = e.diagnosticsNotices();
        if (fault == Fault::Throw)
        {
            CHECK(countCode(notices, "module.failed") == 1);
            CHECK(countCode(notices, "module.recallShapeRejected") == 0);
        }
        else
        {
            CHECK(countCode(notices, "module.recallShapeRejected") == 1);
            CHECK(countCode(notices, "module.failed") == 0);
        }
        CHECK(log->count("snapshotRecalled:sn1") == 1); // el recall salió bien
    }
}

// --- Ronda 2: hallazgos 2, 3 y 4 del QA
// --------------------------------------------------------------------------------

TEST_CASE("ws260e4 autosave: a real autosave does not reach onSessionSaved and an explicit save does", "[ws260e4]")
{
    auto log = std::make_shared<ProbeLog>();
    ObserverRig e(routingSession(), observers(log, {"test.probe"}), Audio::Off,
                  [](EngineOptions& options, const fs::path&)
                  {
                      options.autosave = true;
                      options.autosaveInterval = std::chrono::seconds(1);
                  });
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

    ChannelSet change; // la sesión queda con cambios: el autoguardado la escribirá en su próximo turno
    change.channelId = ChannelId{1};
    change.gainDb = -4.0f;
    REQUIRE(e.call(change).ok);
    REQUIRE(e.pumpUntil(autosaved, 10s)); // un autoguardado de verdad, en disco
    e.pumpFor(200ms);
    CHECK(log->hooks("test.probe") == "start, sessionLoaded"); // sin sessionSaved

    const auto saved = e.scratch.path / "a-mano.backline";
    REQUIRE(e.call(SessionSave{pathText(saved)}).ok);
    CHECK(log->hooks("test.probe") == "start, sessionLoaded, sessionSaved:" + pathText(saved));
}

TEST_CASE("ws260e4 osc and cue step: onSnapshotRecalled from OSC and from the step, with activeSnapshot set",
          "[ws260e4]")
{
    auto log = std::make_shared<ProbeLog>();
    ObserverRig e(stepAndOscSession(), observers(log, {"test.probe"}));
    const auto initial = e.state();
    REQUIRE(initial["control"]["oscOpen"] == true);
    const auto port = initial["control"]["oscPort"].get<int>();
    REQUIRE(port > 0);
    juce::OSCSender sender;
    REQUIRE(sender.connect("127.0.0.1", port));

    // OSC: recall de sn2.
    REQUIRE(sender.send(juce::OSCMessage("/ws/snapshot/recall", 2)));
    REQUIRE(e.pumpUntil([&] { return log->count("snapshotRecalled:sn2") == 1; }));
    // OSC: paso de cue (+1 desde sn2 da la vuelta a sn1).
    REQUIRE(sender.send(juce::OSCMessage("/ws/snapshot/step", 1)));
    REQUIRE(e.pumpUntil([&] { return log->count("snapshotRecalled:sn1") == 1; }));
    // MIDI: paso de cue por un binding (nota 37 del canal 1, +1 desde sn1 = sn2).
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 37, 100}));
    REQUIRE(e.pumpUntil([&] { return log->count("snapshotRecalled:sn2") == 2; }));
    (void)sender.disconnect();

    CHECK(log->hooks("test.probe") ==
          "start, sessionLoaded, snapshotRecalled:sn2, snapshotRecalled:sn1, snapshotRecalled:sn2");
    int checked = 0;
    for (const auto& entry : log->entries())
        if (entry.hook.rfind("snapshotRecalled:", 0) == 0)
        {
            CAPTURE(entry.hook);
            CHECK(entry.hook == "snapshotRecalled:" + entry.detail); // activeSnapshot ya es el recallado
            CHECK(entry.thread == e.mainThread);
            ++checked;
        }
    CHECK(checked == 3);
    CHECK(e.state()["activeSnapshot"] == "sn2");
}

TEST_CASE("ws260e4 revert: session.revert of a recovered session reaches onSessionLoaded", "[ws260e4]")
{
    for (const bool everSaved : {true, false})
    {
        CAPTURE(everSaved);
        auto log = std::make_shared<ProbeLog>();
        auto recovered = routingSession();
        recovered.channels.front().gainDb = -3.0f; // lo que tenía el autoguardado (ch1)
        ObserverRig e(routingSession(), observers(log, {"test.probe"}), Audio::Off,
                      [&](EngineOptions& options, const fs::path& data)
                      {
                          fs::path original;
                          if (everSaved)
                          {
                              original = data / "Concierto.backline";
                              REQUIRE(saveSessionFile(original, routingSession(), false).ok);
                          }
                          plantAutosave(data, recovered, original);
                          options.sessionFile.clear();    // arranca con lo recuperado
                          options.autosave = true;        // la recuperación sólo existe con autoguardado
                          options.recoverAutosave = true; // (el intervalo, 30 s: no escribe durante el test)
                      });
        const auto start = e.state();
        REQUIRE(start["session"]["recovered"].is_object());
        CHECK(gainOf(start, "ch1") == -3.0f);

        REQUIRE(e.call(SessionRevert{}).ok);
        const auto after = e.state();
        CHECK(after["session"]["recovered"].is_null());
        if (everSaved)
            CHECK(gainOf(after, "ch1") == 0.0f); // la versión guardada
        else
            CHECK(after["channels"].empty()); // nunca se guardó: sesión vacía
        e.stop();
        CHECK(log->hooks("test.probe") == "start, sessionLoaded, sessionLoaded, stop");
    }
}

// --- Ronda 2: hallazgo 5 del QA (excepción con la copia ajustada puesta) ---------------------------------------------

TEST_CASE("ws260e4 swap: when the recall throws with the shaped copy in place the stored snapshot comes back",
          "[ws260e4][audio]")
{
    auto log = std::make_shared<ProbeLog>();
    auto plan = std::make_shared<FaultPlan>(); // antes que el motor: su plugin lo usa hasta destruirse
    ObserverRig e(throwingSession(), shapers(log, {{"test.probe", drop({ChannelId{2}})}}), Audio::Simulated,
                  [plan](EngineOptions& options, const fs::path& data)
                  {
                      writeFaultyCatalog(data);
                      options.pluginFormats = [plan]
                      {
                          std::vector<std::unique_ptr<PluginFormat>> formats;
                          formats.push_back(std::make_unique<FaultyFormat>(plan));
                          return formats;
                      };
                  });
    REQUIRE(e.pumpUntil([&] { return e.state()["plugins"]["pl1"]["instance"] == "ready"; }, 10s));
    const auto before = e.state();
    REQUIRE(gainOf(before, "ch1") == 0.0f);

    // El recall ajustado (sin ch2) lanza dentro de applyEditToModel, ya con la copia puesta. WS-264 (a): la barrera por
    // orden lo contesta con `internal` (antes la excepción salía de pump() y la recogía el test con un try).
    plan->findSkips = 1;
    plan->find = 1;
    const auto failed = e.call(Command{SnapshotRecall{SnapshotId{1}}});
    if (plan->find.load() != 0 || failed.ok)
    {
        const auto now = e.state();
        INFO("find=" << plan->find.load() << " hooks=" << log->hooks("test.probe")
                     << " pl1=" << now["plugins"]["pl1"].dump() << " active=" << now["activeSnapshot"].dump()
                     << " sn1=" << now["snapshots"].dump());
        FAIL("el recall no lanzó desde applyEditToModel");
    }
    REQUIRE(failed.error.has_value());
    CHECK(failed.error->code == ErrorCode::Internal);
    CHECK(json::parse(failed.error->details)["command"] == "snapshot.recall");
    CHECK(json::parse(failed.error->details)["detail"] == "ws264 find (host)");
    CHECK(log->count("shape") == 1);                // la copia se hizo y se puso
    CHECK(log->count("snapshotRecalled:sn1") == 0); // el recall no salió bien: sin enganche

    // El snapshot guardado volvió entero: la sesión guardada ahora y el estado publicado llevan sn1 con ch2.
    const auto saved = e.scratch.path / "tras-la-excepcion.backline";
    REQUIRE(e.call(SessionSave{pathText(saved)}).ok);
    CHECK(savedSnapshots(saved) == savedSnapshots(e.sessionFile));
    const auto afterThrow = e.state();
    CHECK(afterThrow["snapshots"] == before["snapshots"]);
    // Y la copia SÍ estaba puesta cuando lanzó: el editor de sesión ya había aplicado el recall ajustado (ch1 a -20,
    // ch2 sin tocar) antes de que el plan del audio pidiera el texto del parámetro.
    CHECK(gainOf(afterThrow, "ch1") == -20.0f);
    CHECK(gainOf(afterThrow, "ch2") == 0.0f);

    // Y el motor sigue: el mismo recall, sin la trampa, sale ajustado.
    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    const auto after = e.state();
    CHECK(gainOf(after, "ch1") == -20.0f);
    CHECK(gainOf(after, "ch2") == 0.0f);
    CHECK(after["snapshots"] == before["snapshots"]);
    CHECK(log->count("snapshotRecalled:sn1") == 1);
}

// --- CA-e4-3, CA-e4-4 (audio) y CA-e4-6: con el simulado en marcha ---------------------------------------------------

TEST_CASE("ws260e4 audio: onCut on main with the xrunLog seq, a shaped recall keeps ch2 audio, no hook on the "
          "audio thread",
          "[ws260e4][audio]")
{
    auto log = std::make_shared<ProbeLog>();
    ObserverRig e(audioSession(), shapers(log, {{"test.probe", drop({ChannelId{2}})}}), Audio::Simulated);

    // El simulado corre y las dos salidas llevan la entrada a 0 dB.
    REQUIRE(e.pumpUntil([&] { return e.probe.blocks.load() > 50; }, 10s));
    REQUIRE(e.pumpUntil(
        [&]
        {
            return std::fabs(e.probe.lastPeak[0].load() - kInputLevel) < 0.01f &&
                   std::fabs(e.probe.lastPeak[1].load() - kInputLevel) < 0.01f;
        }));
    REQUIRE(e.probe.threadKnown.load());
    const auto audioThread = e.probe.audioThread;
    CHECK(audioThread != e.mainThread);

    // CA-e4-4 con audio: ch1 baja a -20 dB (0,05) y ch2, quitado del recall, no se mueve en ningún bloque.
    e.probe.arm();
    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    CHECK(e.pumpUntil([&] { return std::fabs(e.probe.lastPeak[0].load() - kInputLevel * 0.1f) < 0.005f; }, 3s));
    e.pumpFor(200ms);
    CHECK(std::fabs(e.probe.lastPeak[1].load() - kInputLevel) < 0.01f);
    CHECK(e.probe.minPeak[1].load() > kInputLevel - 0.01f); // ni un bloque por debajo: el plan no llevó ch2
    const auto state = e.state();
    CHECK(gainOf(state, "ch1") == -20.0f);
    CHECK(gainOf(state, "ch2") == 0.0f);

    // CA-e4-3: dos cortes inyectados -> un onCut por corte, en main, con el mismo JSON y seq que audio.xrunLog.
    e.injectCuts = 2;
    REQUIRE(e.pumpUntil(
        [&]
        {
            int injected = 0;
            for (const auto& entry : log->entries())
                if (entry.hook == "cut" && json::parse(entry.detail)["driverXruns"] == kInjectedMarker)
                    ++injected;
            return injected == 2;
        }));
    const auto xrunLog = e.call(AudioXrunLog{0});
    REQUIRE(xrunLog.ok);
    std::map<std::uint64_t, json> history;          // seq -> entrada de tipo corte
    const auto logData = json::parse(xrunLog.data); // vivo durante el bucle (no iterar un temporal)
    for (const auto& entry : logData["entries"])
        if (entry["type"] == "cut")
            history[entry["seq"].get<std::uint64_t>()] = entry;
    CHECK(history.size() >= 2); // al menos los dos inyectados
    e.pumpFor(300ms);           // lo que audio.xrunLog recogió llega a onCut en el pump siguiente

    std::map<std::uint64_t, json> delivered;
    int injected = 0;
    for (const auto& entry : log->entries())
        if (entry.hook == "cut")
        {
            const auto cut = json::parse(entry.detail);
            CHECK(cut["type"] == "cut");
            CHECK(delivered.count(cut["seq"].get<std::uint64_t>()) == 0); // uno por corte
            delivered[cut["seq"].get<std::uint64_t>()] = cut;
            if (cut["driverXruns"] == kInjectedMarker)
                ++injected;
        }
    CHECK(injected == 2);
    for (const auto& [seq, entry] : history)
    {
        CAPTURE(seq);
        REQUIRE(delivered.count(seq) == 1);
        CHECK(delivered[seq] == entry); // el mismo JSON que audio.xrunLog (seq incluido)
    }

    // Más enganches con el audio en marcha; después, todos en main y ninguno en el hilo del callback (CA-e4-6).
    CHECK(e.call(ShowSet{true}).ok);
    CHECK(e.call(ShowSet{false}).ok);
    CHECK(e.call(SessionSave{pathText(e.scratch.path / "audio.backline")}).ok);
    e.stop();
    for (const std::string hook :
         {"start", "sessionLoaded", "shape", "snapshotRecalled:sn1", "cut", "showMode:1", "showMode:0", "stop"})
    {
        CAPTURE(hook);
        CHECK(log->count(hook) >= 1);
    }
    checkAllOnMain(*log, "test.probe", e.mainThread, audioThread);
}

TEST_CASE("ws260e4 audio without observers: cuts still go to the history and no module hears them", "[ws260e4][audio]")
{
    auto log = std::make_shared<ProbeLog>();
    ObserverRig e(audioSession(), plainProbe(log), Audio::Simulated); // módulo sin EngineObserver: cutAdded vacía
    REQUIRE(e.pumpUntil([&] { return e.probe.blocks.load() > 50; }, 10s));
    REQUIRE(e.pumpUntil([&] { return std::fabs(e.probe.lastPeak[0].load() - kInputLevel) < 0.01f; }));

    e.injectCuts = 2;
    int injected = 0;
    std::string lastLog;
    const bool arrived = e.pumpUntil(
        [&]
        {
            const auto result = e.call(AudioXrunLog{0});
            lastLog = result.data;
            injected = 0;
            const auto data = json::parse(result.data); // vivo durante el bucle (no iterar un temporal)
            for (const auto& entry : data["entries"])
                if (entry["type"] == "cut" && entry["driverXruns"] == kInjectedMarker)
                    ++injected;
            return injected == 2;
        });
    if (!arrived)
    {
        INFO("audio.xrunLog: " << lastLog << " | pendientes: " << e.injectCuts.load());
        FAIL("los cortes inyectados no llegaron al historial");
    }
    e.pumpFor(100ms);
    CHECK(log->count("cut") == 0);
    CHECK(e.ext("test.probe.echo").ok);
}
