// WS-056: el motor completo (createEngine) con audio real sobre el dispositivo simulado en tiempo real (lo mismo que
// `--headless --audio=simulated`), el TestPlugin de WS-012 como único formato y un catálogo sembrado en la carpeta de
// datos temporal. El hilo del test hace de main del motor y es el hilo de mensajes de JUCE, como en la app (el motor
// corre en el bucle de JUCE, EngineRunner): bombea mientras espera las respuestas. Sin hardware ni ventanas.
// Nombres de TEST_CASE en ASCII (ctest en Windows).

#include "../plugins/TestPlugin.h"
#include "../protocol/ProtocolTestSupport.h"
#include "../support/ScopedTestThread.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/session/SessionIo.h"
#include "plugins/JucePluginFormats.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"
#include "plugins/clap/ClapPluginFormat.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <thread>

using namespace backlinedsp;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

namespace
{
/// Latencia que fija el TestPlugin al prepararse (como TDR Nova): la cadena de ch1 la tiene y ch2, que comparte la
/// salida 1, la recibe como compensación.
constexpr int kPluginLatency = 32;

/// ch1 (entrada 1, TestPlugin pl1) y ch2 (entrada 2) a la salida física 1; un snapshot y un binding CC 7 -> ganancia
/// del plugin. Dispositivo de la sesión: el simulado.
SessionModel engineSession()
{
    SessionModel s;
    s.id = "ws056-engine-test";
    s.name = "WS-056 motor";
    s.audio.sampleRate = 48000.0;
    s.audio.bufferSize = 64;
    s.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    s.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    ChannelModel ch1;
    ch1.id = ChannelId{1};
    ch1.name = "Voz";
    ch1.color = "#E0A030";
    ch1.in = {1};
    ch1.out = {1};
    ch1.chain = {PluginId{1}};
    ChannelModel ch2 = ch1;
    ch2.id = ChannelId{2};
    ch2.name = "Guitarra";
    ch2.in = {2};
    ch2.chain.clear();
    s.channels = {ch1, ch2};
    PluginModel pl1;
    pl1.id = PluginId{1};
    pl1.ref = test::testPluginDescription().ref;
    pl1.label = "Ganancia";
    s.plugins = {pl1};
    Snapshot sn1;
    sn1.id = SnapshotId{1};
    sn1.name = "Bajo";
    sn1.channels = {{ChannelId{1}, -12.0f, false}, {ChannelId{2}, 0.0f, false}};
    s.snapshots = {sn1};
    ControlAction gain;
    gain.kind = ControlActionKind::SetParam;
    gain.param = {PluginId{1}, ParamId{1001}};
    gain.min = 0.0f;
    gain.max = 1.0f;
    s.control.bindings = {{1, *parseMidiSource("cc:*:7"), gain, "Ganancia"}};
    s.control.nextBindingId = 2;
    s.nextId = {3, 2, 2, 1};
    return s;
}

/// Motor real con audio simulado + cliente. El destructor para el motor (cierra el dispositivo) antes que JUCE.
class EngineRig
{
public:
    /// `openDelayMs` (WS-060 b): lo que tarda open() del dispositivo simulado, en el hilo de dispositivos del motor.
    /// `realDevice` (WS-060 b, sólo la medida oculta [ws060-real] con una persona delante): el motor de JUCE y el
    /// dispositivo de la sesión, sin simulado.
    explicit EngineRig(const SessionModel& session, int openDelayMs = 0, bool realDevice = false)
    {
        seedCatalog();
        const auto file = dataDir.path / "ws056.wstage";
        REQUIRE(saveSessionFile(file, session, false).ok);
        inbox = std::make_shared<MidiInbox>(256);

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.midiInbox = inbox;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = std::filesystem::path{}; // sin estáticos
        // Lo que hace applyLaunch() con `--headless --audio=simulated`, con el TestPlugin como único formato.
        options.audio = EngineAudioMode::Device;
        if (!realDevice)
            options.audioEngineFactory = [openDelayMs]
            {
                audio_detail::SimulatedAudioOptions simulated;
                simulated.openDelayMs = openDelayMs;
                return audio_detail::createSimulatedAudioEngine(simulated);
            };
        options.pluginFormats = []
        {
            test::TestPlugin::Options plugin;
            plugin.latencyAfterPrepare = kPluginLatency;
            std::vector<std::unique_ptr<PluginFormat>> formats;
            formats.push_back(std::make_unique<test::TestPluginFormat>(PluginFormatId::Vst3, plugin));
            return formats;
        };
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        const auto discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());

        // connect() espera welcome + state.full, que necesitan pump(): conecta otro hilo mientras éste bombea.
        EngineClient::Options clientOptions;
        clientOptions.port = started.port;
        clientOptions.token = discovery->token;
        std::atomic<bool> done{false};
        bool connected = false;
        // WS-065: se une al salir aunque pumpOnce() lance (connect() vuelve como mucho a los 5 s).
        test::ScopedTestThread connector(
            [&]
            {
                connected = client.connect(clientOptions, std::chrono::seconds(5));
                done = true;
            });
        while (!done)
            pumpOnce();
        connector.join();
        REQUIRE(connected);
    }

    ~EngineRig()
    {
        client.close();
        engine->stop();
        engine.reset();
    }

    EngineRig(const EngineRig&) = delete;
    EngineRig& operator=(const EngineRig&) = delete;

    /// Un pump del motor y un instante del bucle de JUCE; lo que llega al cliente va a `received`.
    void pumpOnce()
    {
        engine->pump();
        juce.runFor(1);
        while (auto message = client.receive(std::chrono::milliseconds(0)))
            received.push_back(std::move(*message));
    }

    void pumpFor(std::chrono::milliseconds duration)
    {
        const auto deadline = Clock::now() + duration;
        while (Clock::now() < deadline)
            pumpOnce();
    }

    /// Envía el comando y bombea hasta su `result`.
    Result call(const Command& command)
    {
        const auto id = client.sendCommand(command);
        const auto deadline = Clock::now() + std::chrono::seconds(10);
        while (Clock::now() < deadline)
        {
            engine->pump();
            juce.runFor(1);
            while (auto message = client.receive(std::chrono::milliseconds(0)))
            {
                if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                    return *result;
                received.push_back(std::move(*message));
            }
        }
        FAIL("sin result para el comando");
        return {};
    }

    /// Documento de estado actual (state.get).
    json state()
    {
        received.clear();
        call(StateGet{});
        for (auto it = received.rbegin(); it != received.rend(); ++it)
            if (const auto* full = std::get_if<StateFull>(&*it))
                return json::parse(full->state);
        FAIL("state.get no devolvio state.full");
        return {};
    }

    /// Bombea hasta que `ready(state)` o `timeout`; devuelve el último estado.
    json waitForState(const std::function<bool(const json&)>& ready,
                      std::chrono::milliseconds timeout = std::chrono::seconds(5))
    {
        const auto deadline = Clock::now() + timeout;
        json current = state();
        while (!ready(current) && Clock::now() < deadline)
        {
            pumpFor(std::chrono::milliseconds(30));
            current = state();
        }
        return current;
    }

    json waitRunning()
    {
        return waitForState([](const json& s) { return s["engine"]["audio"]["state"] == "running"; });
    }

    [[nodiscard]] bool sawNotice(std::string_view code) const
    {
        for (const auto& message : received)
            if (const auto* notice = std::get_if<Notice>(&message); notice && notice->code == code)
                return true;
        return false;
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el último en destruirse
    testing::DataDirGuard dataDir;
    std::shared_ptr<MidiInbox> inbox;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    EngineClient client;
    std::vector<ServerMessage> received;

private:
    /// Catálogo firmado en la carpeta de datos (como tras un escaneo) con el TestPlugin: el motor nunca describe
    /// archivos (ADR-0004 §4), sólo instancia lo que el catálogo conoce.
    void seedCatalog()
    {
        scan_detail::CatalogImpl catalog(dataDir.path / "plugins");
        REQUIRE(catalog.load());
        const auto file = dataDir.path / "fake-plugins" / "WS TestPlugin.vst3";
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file) << "ws056";
        catalog.store(file, scan_detail::fileSignature(file), {test::testPluginDescription()});
        REQUIRE(catalog.save());
    }
};

std::string details(const Result& result)
{
    return result.error ? result.error->details : std::string{};
}
} // namespace

TEST_CASE("ws056 engine: the session plays on the simulated device and state full carries the audio", "[ws056][engine]")
{
    EngineRig rig(engineSession());
    const auto s = rig.waitRunning();
    const auto& audio = s["engine"]["audio"];
    REQUIRE(audio["state"] == "running");
    CHECK(audio["backend"] == "Simulated");
    CHECK(audio["deviceName"] == "BacklineDSP Simulated I/O");
    CHECK(audio["sampleRate"] == 48000.0);
    CHECK(audio["bufferSize"] == 64);
    CHECK(audio["lastError"].is_null());
    CHECK(audio["numInputs"] == 2); // los físicos que usa la sesión: entradas 1 y 2
    CHECK(audio["device"]["inputNames"].size() == 8);
    CHECK(audio["render"]["nonFiniteOutputs"] == 0);
    // Latencia por ruta y PDC: ch1 lleva la del plugin, ch2 se alinea en la salida compartida.
    CHECK(s["channels"]["ch1"]["latencySamples"] == kPluginLatency);
    CHECK(s["channels"]["ch2"]["latencySamples"] == kPluginLatency);
    CHECK(s["channels"]["ch2"]["compensationSamples"] == kPluginLatency);
    CHECK(s["channels"]["ch1"]["shape"] == "linear");
    const auto& pl1 = s["plugins"]["pl1"];
    CHECK(pl1["instance"] == "ready");
    CHECK(pl1["latencySamples"] == kPluginLatency);
    CHECK(pl1["missing"] == false);
    CHECK(pl1["params"]["1001"]["text"] == "0.0 dB"); // proyección del plugin real
    CHECK(s["latency"]["maxOutputSamples"] == kPluginLatency);
    CHECK(s["latency"]["nodes"].contains("pl1"));
    CHECK_FALSE(s["latency"]["delays"].empty());
    CHECK(s["latency"]["generation"] == audio["render"]["graphGeneration"]);
    CHECK(s["editors"].is_object());
    std::cout << "[04] ws056 engine.audio = " << audio.dump() << "\n[04] ws056 latency = " << s["latency"].dump()
              << std::endl;
}

TEST_CASE("ws056 engine: meters reach a subscribed client", "[ws056][engine][meters]")
{
    EngineRig rig(engineSession());
    REQUIRE(rig.waitRunning()["engine"]["audio"]["state"] == "running");
    REQUIRE(rig.call(MetersSubscribe{}).ok);
    rig.received.clear();
    rig.pumpFor(std::chrono::milliseconds(600));
    std::vector<MetersFrame> frames;
    for (const auto& message : rig.received)
        if (const auto* frame = std::get_if<MetersFrame>(&message))
            frames.push_back(*frame);
    REQUIRE(frames.size() >= 5);
    CHECK(frames.size() <= 25); // como mucho kMeterRateHz (30 Hz) en 0,6 s
    const auto& last = frames.back();
    const auto peak = [&](MeterPoint point, std::uint32_t owner)
    {
        float result = -1.0f;
        for (const auto& reading : last.readings)
            if (reading.key.point == point && reading.key.owner == owner)
                result = std::max(result, reading.peak);
        return result;
    };
    // Entrada sintética: senoide a -18 dBFS (0,126) en cada entrada simulada.
    CHECK(peak(MeterPoint::PhysicalInput, 1) > 0.1f);
    CHECK(peak(MeterPoint::PhysicalOutput, 1) > 0.1f);
    CHECK(peak(MeterPoint::ChannelPost, 1) > 0.1f);
    CHECK(peak(MeterPoint::PluginOutput, 1) > 0.1f);
    CHECK(frames.back().seq > frames.front().seq);
}

// --- WS-211 (b): medidores de etapa bajo demanda con el motor completo y el dispositivo simulado ---

namespace
{
/// Pico del canal 1 en `point` en el ultimo cuadro de `received` que lo trae (nullopt: ningun cuadro lo trae).
std::optional<float> lastPeak(const std::vector<ServerMessage>& received, MeterPoint point, std::uint32_t owner)
{
    std::optional<float> peak;
    for (const auto& message : received)
        if (const auto* frame = std::get_if<MetersFrame>(&message))
        {
            float best = -1.0f;
            for (const auto& reading : frame->readings)
                if (reading.key.point == point && reading.key.owner == owner)
                    best = std::max(best, reading.peak);
            if (best >= 0.0f)
                peak = best;
        }
    return peak;
}

bool anyStageReading(const std::vector<ServerMessage>& received)
{
    for (const auto& message : received)
        if (const auto* frame = std::get_if<MetersFrame>(&message))
            for (const auto& reading : frame->readings)
                if (isStageMeterPoint(reading.key.point))
                    return true;
    return false;
}

/// Todo punto de etapa que llega a un cliente trae dato (nunca kMeterNoData).
bool everyStageReadingHasData(const std::vector<ServerMessage>& received)
{
    for (const auto& message : received)
        if (const auto* frame = std::get_if<MetersFrame>(&message))
            for (const auto& reading : frame->readings)
                if (isStageMeterPoint(reading.key.point) && !hasMeterData(reading))
                    return false;
    return true;
}

/// `channel.set` con la ganancia de entrada y, WS-215, con la clave retirada `chainOutGainDb` de un cliente antiguo.
ChannelSet stageGains(std::uint32_t channel, std::optional<float> input, bool retiredChainOut = false)
{
    ChannelSet c;
    c.channelId = ChannelId{channel};
    c.inputGainDb = input;
    c.retiredChainOutGainDb = retiredChainOut;
    return c;
}

/// WS-215: ¿llegó alguna lectura del punto retirado `chainOut`? (nunca debe).
bool anyRetiredChainOutReading(const std::vector<ServerMessage>& received)
{
    for (const auto& message : received)
        if (const auto* frame = std::get_if<MetersFrame>(&message))
            for (const auto& reading : frame->readings)
                if (reading.key.point == MeterPoint::RetiredChainOutput)
                    return true;
    return false;
}
} // namespace

TEST_CASE("ws211b engine: stage meters are measured only for a client that asks and follow the gains",
          "[ws211b][engine][meters]")
{
    EngineRig rig(engineSession());
    REQUIRE(rig.waitRunning()["engine"]["audio"]["state"] == "running");

    // Sin pedirlos (suscripcion clasica, sin `points`): ninguna lectura de etapa llega.
    REQUIRE(rig.call(MetersSubscribe{}).ok);
    rig.received.clear();
    rig.pumpFor(std::chrono::milliseconds(400));
    REQUIRE(std::any_of(rig.received.begin(), rig.received.end(),
                        [](const ServerMessage& m) { return std::holds_alternative<MetersFrame>(m); }));
    CHECK_FALSE(anyStageReading(rig.received));
    REQUIRE(lastPeak(rig.received, MeterPoint::ChannelPost, 1).has_value()); // los clasicos siguen igual

    // Pidiendolos por su nombre: llegan, con dato, tras el primer bloque medido. WS-215: `chainOut` se acepta y nunca
    // trae datos; la salida se mira en ChannelPost (fader a 0 dB).
    MetersSubscribe stage;
    stage.points = {MeterPoint::ChannelPost, MeterPoint::ChannelInput, MeterPoint::RetiredChainOutput};
    REQUIRE(rig.call(stage).ok);
    rig.received.clear();
    rig.pumpFor(std::chrono::milliseconds(700));
    CHECK(everyStageReadingHasData(rig.received));
    CHECK_FALSE(anyRetiredChainOutReading(rig.received));
    const auto baseIn = lastPeak(rig.received, MeterPoint::ChannelInput, 1);
    const auto baseOut = lastPeak(rig.received, MeterPoint::ChannelPost, 1);
    REQUIRE(baseIn.has_value());
    REQUIRE(baseOut.has_value());
    CHECK(*baseIn > 0.1f); // la senoide a -18 dBFS de la entrada simulada
    CHECK(*baseOut > 0.1f);
    CHECK(lastPeak(rig.received, MeterPoint::ChannelInput, 2).has_value()); // ch2 sin plugins tambien

    // +6 dB de entrada: el medidor de entrada y el de salida (que viene de la entrada) suben x2.
    REQUIRE(rig.call(stageGains(1, 6.0f)).ok);
    rig.pumpFor(std::chrono::milliseconds(300)); // pasa la rampa de 10 ms y se vacian los cuadros viejos
    rig.received.clear();
    rig.pumpFor(std::chrono::milliseconds(500));
    CHECK(everyStageReadingHasData(rig.received));
    const auto in6 = lastPeak(rig.received, MeterPoint::ChannelInput, 1);
    const auto out6 = lastPeak(rig.received, MeterPoint::ChannelPost, 1);
    REQUIRE(in6.has_value());
    REQUIRE(out6.has_value());
    CHECK(*in6 / *baseIn == Catch::Approx(2.0).epsilon(0.1));
    CHECK(*out6 / *baseOut == Catch::Approx(2.0).epsilon(0.1));

    // WS-215: un `chainOutGainDb` de un cliente antiguo no falla y no cambia nada (ni la entrada ni la salida).
    REQUIRE(rig.call(stageGains(1, std::nullopt, true)).ok);
    rig.pumpFor(std::chrono::milliseconds(300));
    rig.received.clear();
    rig.pumpFor(std::chrono::milliseconds(500));
    const auto in6b = lastPeak(rig.received, MeterPoint::ChannelInput, 1);
    const auto out6b = lastPeak(rig.received, MeterPoint::ChannelPost, 1);
    REQUIRE(in6b.has_value());
    REQUIRE(out6b.has_value());
    CHECK(*in6b / *baseIn == Catch::Approx(2.0).epsilon(0.1));
    CHECK(*out6b / *baseOut == Catch::Approx(2.0).epsilon(0.1));
    CHECK_FALSE(anyRetiredChainOutReading(rig.received));

    // Sin SHOW ni cue de por medio: la ganancia está en el estado publicado (WS-215: sin `chainOutGainDb`).
    const auto state = rig.state();
    CHECK(state["channels"]["ch1"]["inputGainDb"] == 6.0);
    CHECK_FALSE(state["channels"]["ch1"].contains("chainOutGainDb"));

    // Volver a la suscripcion clasica o darse de baja: se dejan de recibir (y de medir).
    REQUIRE(rig.call(MetersSubscribe{}).ok);
    rig.pumpFor(std::chrono::milliseconds(150)); // cuadros ya en cola
    rig.received.clear();
    rig.pumpFor(std::chrono::milliseconds(400));
    CHECK_FALSE(anyStageReading(rig.received));
    REQUIRE(lastPeak(rig.received, MeterPoint::ChannelPost, 1).has_value());
}

TEST_CASE("ws056 engine: a command the graph rejects keeps the session and its revision", "[ws056][engine][commit]")
{
    EngineRig rig(engineSession());
    auto before = rig.waitRunning();
    REQUIRE(before["engine"]["audio"]["state"] == "running");
    const auto generation = before["latency"]["generation"];
    const auto revision = rig.call(StateGet{}).revision;

    ChannelSet wide;
    wide.channelId = ChannelId{2};
    wide.in = std::vector<int>{1, 2, 3}; // tres entradas: el grafo sólo admite canales de 1 o 2 líneas
    const auto rejected = rig.call(wide);
    REQUIRE_FALSE(rejected.ok);
    CHECK(rejected.error->code == ErrorCode::ProtocolBadMessage);
    CHECK(json::parse(details(rejected))["commitError"] == "invalidNode");
    CHECK(rejected.revision == revision);
    CHECK(rig.call(StateGet{}).revision == revision); // ningún delta: la sesión no cambió
    auto after = rig.state();
    CHECK(after["channels"]["ch2"]["in"] == json::array({2}));
    CHECK(after["latency"]["generation"] == generation);

    // Un cambio válido sí compila: plugin.load del catálogo en ch2.
    PluginLoad load;
    load.channelId = ChannelId{2};
    load.ref = test::testPluginDescription().ref;
    const auto loaded = rig.call(load);
    REQUIRE(loaded.ok);
    CHECK(json::parse(loaded.data)["nodeId"] == "pl2");
    after = rig.state();
    CHECK(after["plugins"]["pl2"]["instance"] == "ready");
    CHECK(after["latency"]["generation"] != generation);
    CHECK(after["channels"]["ch2"]["compensationSamples"] == 0); // las dos ramas tienen ya la misma latencia

    // Un plugin que el catálogo no conoce se acepta como faltante, en seco y con aviso.
    PluginLoad ghost;
    ghost.channelId = ChannelId{2};
    ghost.ref = PluginRef{PluginFormatId::Vst3, "ws.not.installed", "Fantasma", "Nadie", "1.0", ""};
    rig.received.clear();
    REQUIRE(rig.call(ghost).ok);
    rig.pumpFor(std::chrono::milliseconds(50));
    CHECK(rig.sawNotice("plugin.notInCatalog")); // antes de state(), que vacía `received`
    after = rig.state();
    CHECK(after["plugins"]["pl3"]["missing"] == true);
    CHECK(after["plugins"]["pl3"]["instance"] == "notInCatalog");
}

TEST_CASE("ws056 engine: midi set param reaches the plugin without recompiling", "[ws056][engine][control]")
{
    EngineRig rig(engineSession());
    const auto before = rig.waitRunning();
    REQUIRE(before["engine"]["audio"]["state"] == "running");
    REQUIRE(before["plugins"]["pl1"]["instance"] == "ready");
    const auto generation = before["latency"]["generation"];
    REQUIRE(rig.inbox->push({MidiKind::ControlChange, 1, 7, 0})); // CC 7 = 0 -> ganancia al mínimo (-60 dB)
    const auto after =
        rig.waitForState([](const json& s) { return s["plugins"]["pl1"]["params"]["1001"]["value"] == 0.0; });
    CHECK(after["plugins"]["pl1"]["params"]["1001"]["value"] == 0.0);
    CHECK(after["plugins"]["pl1"]["params"]["1001"]["text"] == "-60.0 dB"); // texto de la instancia real
    CHECK(after["latency"]["generation"] == generation);                    // sin recompilar
}

TEST_CASE("ws056 engine: snapshot recall and solo go to the graph without recompiling", "[ws056][engine][recall]")
{
    EngineRig rig(engineSession());
    const auto before = rig.waitRunning();
    REQUIRE(before["engine"]["audio"]["state"] == "running");
    const auto generation = before["latency"]["generation"];
    REQUIRE(rig.call(SnapshotRecall{SnapshotId{1}}).ok);
    REQUIRE(rig.call(ChannelSolo{ChannelId{2}, true}).ok);
    const auto after = rig.state();
    CHECK(after["activeSnapshot"] == "sn1");
    CHECK(after["channels"]["ch1"]["gainDb"] == -12.0);
    CHECK(after["channels"]["ch2"]["solo"] == true);
    CHECK(after["channels"]["ch1"]["mute"] == false); // el solo no toca el mute de la sesión
    CHECK(after["latency"]["generation"] == generation);
}

TEST_CASE("ws056 engine: audio.setDevice reopens the device or reports why it could not", "[ws056][engine][device]")
{
    EngineRig rig(engineSession());
    REQUIRE(rig.waitRunning()["engine"]["audio"]["state"] == "running");
    AudioSetDevice change;
    change.setup = {std::string(audio_detail::kSimulatedBackend),
                    std::string(audio_detail::kSimulatedDevice),
                    std::string(audio_detail::kSimulatedDevice),
                    48000.0,
                    128,
                    {},
                    {}};
    const auto reopened = rig.call(change);
    REQUIRE(reopened.ok);
    auto s = rig.state();
    CHECK(s["engine"]["audio"]["state"] == "running");
    CHECK(s["engine"]["audio"]["bufferSize"] == 128);
    CHECK(s["plugins"]["pl1"]["instance"] == "ready"); // reabrir re-prepara, no re-instancia

    change.setup.sampleRate = 12345.0;
    const auto failed = rig.call(change);
    REQUIRE_FALSE(failed.ok);
    CHECK(failed.error->code == ErrorCode::AudioDeviceFailed);
    CHECK(json::parse(details(failed))["restored"] == true); // WS-060 (b): vuelve al anterior
    rig.pumpFor(std::chrono::milliseconds(30));
    CHECK(rig.sawNotice("audio.deviceFailed")); // antes de state(), que vacía `received`
    s = rig.state();
    CHECK(s["engine"]["audio"]["state"] == "running");
    CHECK(s["engine"]["audio"]["bufferSize"] == 128);
    CHECK_FALSE(s["engine"]["audio"]["lastError"].is_null());
}

TEST_CASE("ws056 engine: launch flags choose the audio mode", "[ws056][engine][launch]")
{
    const auto options = [](std::vector<std::string> args)
    {
        EngineOptions o;
        const auto launch = parseEngineLaunch(args);
        REQUIRE(launch.has_value());
        applyLaunch(*launch, o);
        return o;
    };
    CHECK(options({"--engine"}).audio == EngineAudioMode::Device);
    CHECK(options({"--headless"}).audio == EngineAudioMode::Device);
    CHECK_FALSE(options({"--headless"}).audioEngineFactory); // el dispositivo de la sesión, con el motor de JUCE
    CHECK(options({"--headless", "--audio=off"}).audio == EngineAudioMode::Off);
    const auto simulated = options({"--headless", "--audio=simulated"});
    CHECK(simulated.audio == EngineAudioMode::Device);
    REQUIRE(simulated.audioEngineFactory);
    const auto engine = simulated.audioEngineFactory();
    CHECK(engine->listBackends() == std::vector<std::string>{"Simulated"});
    CHECK(options({"--headless", "--selftest"}).audio == EngineAudioMode::Off); // el selftest nunca abre audio
}

// --- WS-060 (b): el motor por el protocolo mientras el dispositivo abre en el hilo de dispositivos -----------------

TEST_CASE("ws060 engine: commands answer in under 50 ms while the device opens", "[ws060][engine][device]")
{
    using namespace std::chrono_literals;
    const auto t0 = Clock::now();
    EngineRig rig(engineSession(), 1000); // un driver de 1 s (WASAPI + sonda de cadencia)
    const auto opening = rig.waitForState([](const json& s) { return s["engine"]["audio"]["state"] != "starting"; });
    REQUIRE(opening["engine"]["audio"]["state"] == "opening");
    CHECK(opening["engine"]["audio"]["deviceName"] == "BacklineDSP Simulated I/O");
    CHECK(opening["engine"]["audio"]["device"].is_null()); // sin dispositivo abierto que describir
    CHECK(opening["engine"]["audio"]["openMs"].is_null());

    double worst = 0.0;
    int answered = 0;
    bool stillOpening = true;
    while (stillOpening && Clock::now() - t0 < 10s)
    {
        ParamSet set{PluginId{1}, ParamId{1001}, 0.5f + 0.001f * static_cast<float>(answered)};
        auto c0 = Clock::now();
        const auto result = rig.call(set);
        worst = std::max(worst, std::chrono::duration<double, std::milli>(Clock::now() - c0).count());
        CHECK(result.ok);
        c0 = Clock::now();
        const auto s = rig.state(); // state.get también pasa por main
        worst = std::max(worst, std::chrono::duration<double, std::milli>(Clock::now() - c0).count());
        stillOpening = s["engine"]["audio"]["state"] == "opening";
        if (stillOpening)
            ++answered;
    }
    const auto running = rig.waitRunning();
    REQUIRE(running["engine"]["audio"]["state"] == "running");
    CHECK(running["engine"]["audio"]["openMs"].get<double>() >= 1000.0);
    CHECK(running["plugins"]["pl1"]["instance"] == "ready");
    CHECK(answered >= 10);
    CHECK(worst < 50.0);
    std::cout << "[06] ws060 motor: " << answered << " param.set + state.get respondidos mientras el dispositivo abria "
              << "(open() de " << running["engine"]["audio"]["openMs"].get<double>() << " ms), peor ida y vuelta "
              << worst << " ms" << std::endl;
}

TEST_CASE("ws060 engine: set device to a missing device keeps the previous one and the session",
          "[ws060][engine][device]")
{
    EngineRig rig(engineSession());
    REQUIRE(rig.waitRunning()["engine"]["audio"]["state"] == "running");
    AudioSetDevice change;
    change.setup = {std::string(audio_detail::kSimulatedBackend),
                    "Interfaz que no existe",
                    "Interfaz que no existe",
                    48000.0,
                    128,
                    {},
                    {}};
    rig.received.clear();
    const auto failed = rig.call(change);
    REQUIRE_FALSE(failed.ok);
    CHECK(failed.error->code == ErrorCode::AudioDeviceFailed);
    CHECK(failed.error->message.find("no existe") != std::string::npos);
    CHECK(json::parse(details(failed))["restored"] == true);
    rig.pumpFor(std::chrono::milliseconds(30));
    CHECK(rig.sawNotice("audio.deviceFailed"));
    const auto s = rig.state();
    const auto& audio = s["engine"]["audio"];
    CHECK(audio["state"] == "running");
    CHECK(audio["deviceName"] == "BacklineDSP Simulated I/O");
    CHECK(audio["bufferSize"] == 64); // el anterior, con su buffer
    CHECK(audio["lastError"].get<std::string>().find("no existe") != std::string::npos);
    CHECK(s["session"]["dirty"] == false);

    // La preferencia guardada no cambió.
    SessionSave save;
    const auto file = rig.dataDir.path / "ws060-tras-fallo.wstage";
    save.path = file.generic_string();
    REQUIRE(rig.call(save).ok);
    const auto loaded = loadSessionFile(file);
    REQUIRE(loaded.session.has_value());
    CHECK(loaded.session->audio.deviceName == "BacklineDSP Simulated I/O");
    CHECK(loaded.session->audio.outputDevice != "Interfaz que no existe");
    CHECK(loaded.session->audio.bufferSize == 64);
}

// Medida de CA4 de WS-060 (b) con la interfaz real: oculta y con guarda. Sólo con una persona delante, la interfaz
// conectada y la prueba pedida con antelación (pasos en WS-060 b). Abre el dispositivo de
// WS060_BACKEND/WS060_INPUT/WS060_OUTPUT con el motor de JUCE, mide el arranque hasta audio y lo que tardan param.set y
// state.get mientras el dispositivo abre en el hilo de dispositivos, y lo cierra con Engine::stop().
TEST_CASE("ws060 real: startup to audio and command latency while the interface opens", "[.][ws060-real]")
{
    const char* enabled = std::getenv("WS_AUDIO_DEVICE_TESTS");
    if (enabled == nullptr || std::string(enabled) != "1")
        SKIP("prueba con hardware: WS_AUDIO_DEVICE_TESTS=1 con una persona delante (WS-060 b)");
    const auto env = [](const char* name, const char* fallback)
    {
        const char* value = std::getenv(name);
        return std::string(value != nullptr ? value : fallback);
    };
    auto session = engineSession();
    session.audio.deviceType = env("WS060_BACKEND", "ASIO");
    session.audio.inputDevice = env("WS060_INPUT", "");
    session.audio.outputDevice = env("WS060_OUTPUT", "");
    session.audio.deviceName =
        !session.audio.outputDevice.empty() ? session.audio.outputDevice : session.audio.inputDevice;
    session.audio.sampleRate = std::stod(env("WS060_RATE", "48000"));
    session.audio.bufferSize = std::stoi(env("WS060_BUFFER", "64"));
    REQUIRE_FALSE(session.audio.deviceName.empty());

    const auto ms = [](Clock::time_point t0)
    { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); };
    const auto t0 = Clock::now();
    EngineRig rig(session, 0, true);
    const double connectedMs = ms(t0);
    double openingAtMs = -1.0;
    double worst = 0.0;
    int answered = 0;
    json s = rig.state();
    while (ms(t0) < 30000.0)
    {
        const auto state = s["engine"]["audio"]["state"].get<std::string>();
        if (state != "starting" && state != "opening")
            break;
        if (state == "opening" && openingAtMs < 0.0)
            openingAtMs = ms(t0);
        auto c0 = Clock::now();
        CHECK(rig.call(ParamSet{PluginId{1}, ParamId{1001}, 0.5f}).ok);
        worst = std::max(worst, ms(c0));
        c0 = Clock::now();
        s = rig.state();
        worst = std::max(worst, ms(c0));
        ++answered;
    }
    const double audioAtMs = ms(t0);
    const auto& audio = s["engine"]["audio"];
    std::cout << "[06] ws060 real: " << session.audio.deviceType << " / " << session.audio.deviceName << " a "
              << session.audio.sampleRate << " Hz y " << session.audio.bufferSize << " muestras\n"
              << "[06] ws060 real: cliente conectado a los " << connectedMs << " ms, opening a los " << openingAtMs
              << " ms, " << audio["state"] << " a los " << audioAtMs << " ms de crear el motor (arranque hasta audio)\n"
              << "[06] ws060 real: openMs " << audio["openMs"] << ", effectiveBufferSize "
              << audio["effectiveBufferSize"] << ", measuredPeriodMs " << audio["measuredPeriodMs"] << ", lastError "
              << audio["lastError"] << "\n"
              << "[06] ws060 real: " << answered << " param.set + state.get durante el arranque, peor ida y vuelta "
              << worst << " ms" << std::endl;
    CHECK(audio["state"] == "running");
    CHECK(audio["deviceName"] == session.audio.deviceName); // el pedido, no el del sistema
    CHECK(worst < 50.0);
}

// --- WS-051 (a): informe de diagnóstico con el audio simulado y el TestPlugin cargado ---
TEST_CASE("ws051 engine: the report with simulated audio and a loaded plugin is complete and correct",
          "[ws051][engine][audio]")
{
    EngineRig rig(engineSession());
    REQUIRE(rig.waitRunning()["engine"]["audio"]["state"] == "running");

    const auto result = rig.call(DiagnosticsReport{"json", true});
    REQUIRE(result.ok);
    const auto report = json::parse(json::parse(result.data)["text"].get<std::string>());

    const auto& audio = report["audio"];
    CHECK(audio["state"] == "running");
    CHECK(audio["backend"] == "Simulated");
    CHECK(audio["deviceName"] == "BacklineDSP Simulated I/O");
    CHECK(audio["sampleRate"] == 48000.0);
    CHECK(audio["bufferSize"] == 64);
    CHECK(audio["numInputs"] == 2);
    CHECK(audio["openMs"].is_number()); // openMs de la apertura del dispositivo
    CHECK(audio["lastError"].is_null());
    CHECK(audio["device"]["inputs"] == 8);
    CHECK(report["performance"]["driverXruns"] == 0);
    CHECK(report["performance"]["cpuLoad"].is_number());

    // La latencia del informe es la del plugin real (32 muestras a 48 kHz = 0,67 ms), por canal y por plugin.
    CHECK(report["latency"]["maxOutputSamples"] == kPluginLatency);
    CHECK(report["latency"]["channels"][0]["id"] == "ch1");
    CHECK(report["latency"]["channels"][0]["latencySamples"] == kPluginLatency);
    CHECK(report["latency"]["channels"][1]["compensationSamples"] == kPluginLatency);
    CHECK(report["latency"]["channels"][0]["latencyMs"] == 0.67);
    REQUIRE(report["plugins"].size() == 1);
    const auto& plugin = report["plugins"][0];
    CHECK(plugin["id"] == "pl1");
    CHECK(plugin["channel"] == "ch1");
    CHECK(plugin["latencySamples"] == kPluginLatency);
    CHECK(plugin["instance"] == "ready");
    CHECK(plugin["name"] == test::testPluginDescription().ref.name);
    CHECK(plugin["format"] == std::string(toString(test::testPluginDescription().ref.format)));
    CHECK(report["control"]["bindings"] == 1);
    CHECK(report["session"]["name"] == "ws056"); // WS-249: el nombre del archivo (ws056.backline)

    // El Markdown trae los mismos datos y no pierde el cierre.
    const auto markdown = json::parse(rig.call(DiagnosticsReport{}).data)["text"].get<std::string>();
    CHECK(markdown.find("| Backend | Simulated |") != std::string::npos);
    CHECK(markdown.find("| pl1 | ch1 |") != std::string::npos);
    CHECK(markdown.find("| ready |") != std::string::npos);
    CHECK(markdown.find("Generado por BacklineDSP 0.0.1") != std::string::npos);
}

TEST_CASE("ws051 cli demo diagnostics against an engine with simulated audio", "[cli][ws051]")
{
    const std::string log = getEnv("WS_CLI_DEMO_LOG_WS051");
    if (log.empty())
        SKIP("define WS_CLI_DEMO_LOG_WS051=<archivo> para generar la sesion de ejemplo de backlinedsp-cli diagnostics");
    std::remove(log.c_str());

    EngineRig rig(engineSession());
    REQUIRE(rig.waitRunning()["engine"]["audio"]["state"] == "running");

    // El CLI es otro proceso: se lanza desde un hilo mientras este (el main del motor) sigue bombeando.
    const auto cli = [&](const std::string& args)
    {
        {
            std::ofstream out(log, std::ios::app | std::ios::binary);
            out << "\n$ backlinedsp-cli " << args << "\n";
        }
#if defined(_WIN32)
        const std::string command = "\"\"" + std::string(WS_CLI_EXE) + "\" " + args + " >> \"" + log + "\" 2>&1\"";
#else
        const std::string command = "\"" + std::string(WS_CLI_EXE) + "\" " + args + " >> \"" + log + "\" 2>&1";
#endif
        std::atomic<int> code{-1};
        std::atomic<bool> done{false};
        test::ScopedTestThread runner(
            [&]
            {
                code = std::system(command.c_str());
                done = true;
            });
        const auto deadline = Clock::now() + std::chrono::seconds(30);
        while (!done && Clock::now() < deadline)
            rig.pumpOnce();
        runner.join();
        std::ofstream out(log, std::ios::app | std::ios::binary);
        out << "[salida: " << code.load() << "]\n";
        return code.load();
    };

    {
        std::ofstream out(log, std::ios::app | std::ios::binary);
        out << "# Motor real (EngineImpl) con audio simulado y el TestPlugin (32 muestras de latencia) en ch1.\n"
            << "# Carpeta de datos temporal: " << rig.dataDir.path.generic_string() << "\n";
    }
    CHECK(cli("diagnostics") == 0);
    CHECK(cli("diagnostics --json --no-notices") == 0);
    CHECK(cli("diagnostics --save") == 0);
    CHECK(cli("diagnostics --json \"" + (rig.dataDir.path / "informe.json").generic_string() + "\"") == 0);
    CHECK(cli("diagnostics too many args") == 2);
}
// --- fin WS-051 (a) ---

// Herramienta de evidencia (oculta, como las medidas de WS-011): siembra el catálogo firmado de la carpeta de datos
// WS056_SEED_DATA_DIR con ws-test.clap y el plugin de tortura del árbol de build, para la demo de 04-cli.log con
// `backlinedsp-free --headless --audio=simulated` sin escanear las carpetas del sistema (allí hay plugins del usuario).
TEST_CASE("ws056 tool: seed a plugin catalog for the cli demo", "[.][ws056-seed]")
{
    const std::string dir = getEnv("WS056_SEED_DATA_DIR");
    if (dir.empty())
        SKIP("WS056_SEED_DATA_DIR sin definir");
    const audio_detail::ScopedJuceRuntime juce;
    scan_detail::CatalogImpl catalog(std::filesystem::path(std::u8string(dir.begin(), dir.end())) / "plugins");
    REQUIRE(catalog.load());
    int stored = 0;
#ifdef WS_TEST_CLAP
    {
        const std::filesystem::path file(WS_TEST_CLAP);
        std::vector<PluginDescription> descriptions;
        for (auto& described : plugins_detail::describeClapFile(file, false))
            descriptions.push_back(std::move(described.description));
        stored += static_cast<int>(descriptions.size());
        catalog.store(file, scan_detail::fileSignature(file), std::move(descriptions));
    }
#endif
#ifdef WS_TORTURE_VST3
    {
        auto file = std::filesystem::path(WS_TORTURE_VST3).lexically_normal();
        if (!file.has_filename())
            file = file.parent_path();
        auto vst3 = plugins_detail::createJuceVst3Format();
        auto descriptions = vst3->describeFile(file);
        stored += static_cast<int>(descriptions.size());
        catalog.store(file, scan_detail::fileSignature(file), std::move(descriptions));
    }
#endif
    REQUIRE(stored > 0);
    REQUIRE(catalog.save());
    for (const auto& d : catalog.all())
        std::cout << "[seed] " << toString(d.ref.format) << " " << d.ref.uid << " (" << d.ref.name << ")" << std::endl;
}
