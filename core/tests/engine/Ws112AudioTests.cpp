// WS-112: hallazgos de la prueba de resistencia (WS-107) en el audio del motor, sin hardware ni ventanas.
//  - XrunDetector: máximos del hueco entre callbacks y del callback más largo en la última ventana completa de 1 s
//    (los lleva el hilo de audio), además de los de siempre desde la apertura o audio.resetXruns.
//  - engine.audio.maxGapNs / maxCallbackNs / peakGapNs / peakCallbackNs en el estado.
//  - El hilo del dispositivo simulado en tiempo real se registra en MMCSS «Pro Audio» (Windows).
//  - Recall por diferencias: sólo se envían los parámetros cuyo valor cambia (TestPlugin con 1 100 parámetros).
//  - Carga en frío de un plugin (1,5 s en main) con un remoto conectado: el latido sigue respondiendo.
// El hilo del test es main (ADR-0005). Nombres de TEST_CASE en ASCII (ctest en Windows).

#include "Ws056Support.h"

#include "../protocol/ProtocolTestSupport.h"
#include "../support/ScopedTestThread.h"
#include "audio/XrunDetector.h"
#include "backlinedsp/control/MidiInput.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/session/SessionIo.h"
#include "engine/AudioState.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using namespace std::chrono_literals;

namespace
{
constexpr std::int64_t kMs = 1'000'000;

AudioDeviceSetup simulated(int bufferSize = 64)
{
    return AudioDeviceSetup{std::string(audio_detail::kSimulatedBackend),
                            std::string(audio_detail::kSimulatedDevice),
                            std::string(audio_detail::kSimulatedDevice),
                            48000.0,
                            bufferSize,
                            {},
                            {}};
}

bool waitFor(const std::function<bool()>& done, std::chrono::milliseconds timeout = 5s)
{
    const auto deadline = Clock::now() + timeout;
    while (!done())
    {
        if (Clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(1ms);
    }
    return true;
}
} // namespace

// --- Punto 2: máximos del último segundo ------------------------------------------------------------------------

TEST_CASE("ws112 xruns: the one second window keeps the worst gap and callback and then expires",
          "[audio][xruns][ws112]")
{
    audio_detail::XrunDetector d;
    d.prepare(48000.0); // 48 muestras = 1 ms
    std::int64_t t = 0;
    const auto step = [&](std::int64_t gap, std::int64_t length)
    {
        t += gap;
        d.record(t, t + length, 48);
    };
    d.record(0, 100'000, 48);
    // Primer segundo: cadencia de 1 ms con un hueco de 6 ms (callback 300) y un callback de 0,8 ms (el 500).
    for (int i = 1; i < 995; ++i)
        step(i == 300 ? 6 * kMs : kMs, i == 500 ? 800'000 : 100'000);
    // La ventana aún no se cerró (t = 999 ms): no hay máximos publicados.
    CHECK(d.snapshot().windowMaxGapNs == 0);
    CHECK(d.snapshot().windowMaxCallbackNs == 0);
    step(kMs, 100'000); // t = 1 000 ms: cierra la primera ventana
    auto s = d.snapshot();
    CHECK(s.windowMaxGapNs == 6 * kMs);
    CHECK(s.windowMaxCallbackNs == 800'000);
    CHECK(s.maxGapNs == 6 * kMs); // desde la apertura
    CHECK(s.maxCallbackNs == 800'000);

    // Un segundo limpio: la ventana siguiente ya no los tiene, los de desde la apertura sí.
    for (int i = 0; i < 1000; ++i)
        step(kMs, 100'000);
    s = d.snapshot();
    CHECK(s.windowMaxGapNs == kMs);
    CHECK(s.windowMaxCallbackNs == 100'000);
    CHECK(s.maxGapNs == 6 * kMs);
    CHECK(s.maxCallbackNs == 800'000);

    // audio.resetXruns pone a cero los de desde la apertura; la ventana caduca sola.
    d.resetCounters();
    s = d.snapshot();
    CHECK(s.maxGapNs == 0);
    CHECK(s.windowMaxGapNs == kMs);

    // Un parón de 3 s: el callback que llega después abre ventana con ese hueco y se publica al cerrarla.
    step(3'000 * kMs, 100'000);
    for (int i = 0; i < 1000; ++i)
        step(kMs, 100'000);
    s = d.snapshot();
    CHECK(s.windowMaxGapNs == 3'000 * kMs);
    CHECK(s.maxGapNs == 3'000 * kMs);
    CHECK(s.gaps == 1);
}

TEST_CASE("ws112 host: engine audio publishes the worst gap and callback of the last second", "[ws112][host][xruns]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId = {2, 1, 1, 1};
    REQUIRE(rig.start());
    // Un bloque cada ~20 ms durante algo más de un segundo: el hueco entre callbacks es de ~20 ms.
    const auto end = Clock::now() + 1300ms;
    while (Clock::now() < end)
    {
        rig.sim->renderBlocks(1);
        std::this_thread::sleep_for(20ms);
    }
    rig.sim->renderBlocks(1);
    rig.tick(300); // refresco de contadores (kAudioStatusRefreshHz)
    const auto status = rig.host->runtime().status;
    CHECK(status.maxGapNs >= 15 * kMs);
    CHECK(status.maxGapNs < 1'000 * kMs);
    CHECK(status.maxCallbackNs > 0);
    CHECK(status.maxCallbackNs < status.maxGapNs);
    CHECK(status.peakGapNs >= status.maxGapNs);
    CHECK(status.peakCallbackNs >= status.maxCallbackNs);

    nlohmann::json state;
    applyAudioRuntime(state, rig.host->runtime());
    const auto& audio = state["engine"]["audio"];
    CHECK(audio["maxGapNs"] == status.maxGapNs);
    CHECK(audio["maxCallbackNs"] == status.maxCallbackNs);
    CHECK(audio["peakGapNs"] == status.peakGapNs);
    CHECK(audio["peakCallbackNs"] == status.peakCallbackNs);

    // audio.resetXruns: los de desde la apertura vuelven a cero.
    REQUIRE(rig.host->resetXruns());
    rig.tick(300);
    CHECK(rig.host->runtime().status.peakGapNs == 0);
}

// --- Punto 3: MMCSS en el hilo del simulado --------------------------------------------------------------------

TEST_CASE("ws112 sim: the realtime thread registers in MMCSS Pro Audio on Windows", "[ws112][sim][mmcss]")
{
    audio_detail::SimulatedAudioOptions options;
    options.realtime = true;
    options.inputs = 2;
    options.outputs = 2;
    audio_detail::SimulatedAudioEngine sim(options);
    CHECK_FALSE(sim.mmcssActive());
    REQUIRE(sim.open(simulated(64)).ok);
    REQUIRE(waitFor([&] { return sim.blocksProcessed() > 50; }));
#if defined(_WIN32)
    CHECK(sim.mmcssActive());
#else
    CHECK_FALSE(sim.mmcssActive());
#endif
    // Un poco más de un segundo con el hilo real: los máximos de la ventana quedan publicados.
    std::this_thread::sleep_for(1200ms);
    const auto status = sim.status();
    std::cout << "[ws112] simulado 64 muestras, MMCSS " << (sim.mmcssActive() ? "sí" : "no") << ": peor hueco del "
              << "último segundo " << static_cast<double>(status.maxGapNs) / 1.0e6 << " ms, desde la apertura "
              << static_cast<double>(status.peakGapNs) / 1.0e6 << " ms (periodo 1.333 ms), saltos "
              << status.callbackGaps << std::endl;
    CHECK(status.maxGapNs > 0);
    CHECK(status.peakGapNs >= status.maxGapNs);
    sim.close();
    CHECK_FALSE(sim.mmcssActive()); // el hilo se fue y deshizo el registro
}

// --- Punto 4: recall por diferencias ---------------------------------------------------------------------------

namespace
{
/// Snapshot con los valores actuales de todos los parámetros del plugin `plugin` del modelo.
Snapshot snapshotOfCurrent(const SessionModel& s, std::uint32_t id, std::uint32_t plugin)
{
    Snapshot snapshot;
    snapshot.id = SnapshotId{id};
    snapshot.name = "S" + std::to_string(id);
    SnapshotPlugin saved;
    saved.plugin = PluginId{plugin};
    for (const auto& p : s.plugins)
        if (p.id.value == plugin)
            for (const auto& param : p.params)
                saved.params.push_back({param.id, param.value});
    snapshot.plugins.push_back(saved);
    return snapshot;
}

void setSnapshotParam(Snapshot& snapshot, std::uint32_t param, float value)
{
    for (auto& saved : snapshot.plugins.front().params)
        if (saved.id.value == param)
            saved.value = value;
}

/// ¿Cada parámetro de la instancia vale lo que guarda el snapshot? Devuelve cuántos no.
int mismatchesWith(HostRig& rig, const Snapshot& snapshot)
{
    auto& parameters = rig.graphImpl().findPlugin(PluginId{1})->parameters();
    int bad = 0;
    for (const auto& saved : snapshot.plugins.front().params)
        if (const auto index = parameters.find(saved.id))
            if (parameters.value(*index) != std::clamp(saved.value, 0.0f, 1.0f))
                ++bad;
    return bad;
}

const ParamProjection* projectionOf(const SessionModel& s, std::uint32_t param)
{
    for (const auto& p : s.plugins.front().params)
        if (p.id.value == param)
            return &p;
    return nullptr;
}
} // namespace

TEST_CASE("ws112 host: recall between snapshots that differ in 3 of 1100 params sends only those 3",
          "[ws112][host][recall]")
{
    RigOptions options;
    // 7 propios (5 en la proyección: el medidor y el bypass no entran) + 1 095 = 1 100 parámetros en el snapshot, como
    // Pro-R 2 + Saturn 2 en WS-107
    options.testPlugin.extraParams = 1095;
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 3, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
    auto* plugin = rig.testFormat->lastCreated;
    REQUIRE(plugin != nullptr);
    rig.render(4);
    rig.tick(); // mantenimiento: vuelca al modelo lo que publicó el plugin
    const auto count = rig.session.plugins.front().params.size();
    REQUIRE(count == 1100);

    Snapshot a = snapshotOfCurrent(rig.session, 1, 1);
    Snapshot b = a;
    b.id = SnapshotId{2};
    b.name = "S2";
    setSnapshotParam(b, 3010, 0.1f);
    setSnapshotParam(b, 3500, 0.2f);
    setSnapshotParam(b, 4000, 0.3f);
    rig.session.snapshots = {a, b};
    const std::string gainText = projectionOf(rig.session, 1001)->text;
    REQUIRE(gainText == "0.0 dB");

    // A = el estado actual: no se envía ningún parámetro.
    REQUIRE(rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    CHECK(rig.host->recallStats().lastSent == 0);
    CHECK(rig.host->recallStats().lastSkipped == count);
    rig.render(2);
    rig.tick(); // mantenimiento: vuelca al modelo lo que publicó el plugin

    // A -> B: 3 eventos y 3 setValue efectivos en el plugin.
    const int before = plugin->extraValueChanges();
    REQUIRE(rig.apply(SnapshotRecall{SnapshotId{2}}).ok());
    CHECK(rig.host->recallStats().lastSent == 3);
    CHECK(rig.host->recallStats().lastSkipped == count - 3);
    rig.render(2);
    rig.tick(); // mantenimiento: vuelca al modelo lo que publicó el plugin
    CHECK(plugin->extraValueChanges() - before == 3);
    CHECK(mismatchesWith(rig, b) == 0);
    CHECK(projectionOf(rig.session, 3500)->value == 0.2f);
    CHECK(projectionOf(rig.session, 3500)->text == "0.200");  // texto del plugin, no el genérico
    CHECK(projectionOf(rig.session, 1001)->text == gainText); // los no enviados conservan el suyo

    // B -> A: los mismos 3, de vuelta.
    REQUIRE(rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    CHECK(rig.host->recallStats().lastSent == 3);
    rig.render(2);
    rig.tick(); // mantenimiento: vuelca al modelo lo que publicó el plugin
    CHECK(plugin->extraValueChanges() - before == 6);
    CHECK(mismatchesWith(rig, a) == 0);
    CHECK(projectionOf(rig.session, 3500)->text == "0.500");

    // Con un recall entregado y aún sin aplicar, el siguiente va completo (y el resultado es el del último).
    REQUIRE(rig.apply(SnapshotRecall{SnapshotId{2}}).ok());
    REQUIRE(rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    CHECK(rig.host->recallStats().lastSent == count);
    CHECK(rig.host->recallStats().fullRecalls == 1);
    rig.render(2);
    rig.tick(); // mantenimiento: vuelca al modelo lo que publicó el plugin
    CHECK(mismatchesWith(rig, a) == 0);

    // El sustituido no deja el recall "en vuelo" para siempre: el siguiente vuelve a ir por diferencias.
    REQUIRE(rig.apply(SnapshotRecall{SnapshotId{2}}).ok());
    CHECK(rig.host->recallStats().lastSent == 3);
    rig.render(2);
    rig.tick(); // mantenimiento: vuelca al modelo lo que publicó el plugin
    CHECK(mismatchesWith(rig, b) == 0);
    std::cout << "[ws112] recall por diferencias, 1 100 parámetros: enviados " << rig.host->recallStats().paramsSent
              << ", ahorrados " << rig.host->recallStats().paramsSkipped << " en " << rig.host->recallStats().recalls
              << " recalls" << std::endl;
}

TEST_CASE("ws112 host: a param moved by its editor after a snapshot is sent back on recall", "[ws112][host][recall]")
{
    RigOptions options;
    options.testPlugin.extraParams = 10;
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 2, 1};
    REQUIRE(rig.start());
    auto* plugin = rig.testFormat->lastCreated;
    rig.render(2);
    rig.tick(); // mantenimiento: vuelca al modelo lo que publicó el plugin
    Snapshot a = snapshotOfCurrent(rig.session, 1, 1);
    rig.session.snapshots = {a};

    // El editor propio del plugin mueve un parámetro extra (índice 7 = id 3001): la caché lo sabe, el recall lo repone.
    plugin->simulateEditorEdit(7, 0.9f);
    rig.tick(); // mantenimiento: vuelca al modelo lo que publicó el plugin
    REQUIRE(projectionOf(rig.session, 3001)->value == 0.9f);
    REQUIRE(rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    CHECK(rig.host->recallStats().lastSent == 1);
    rig.render(2);
    rig.tick(); // mantenimiento: vuelca al modelo lo que publicó el plugin
    CHECK(mismatchesWith(rig, a) == 0);
    CHECK(projectionOf(rig.session, 3001)->value == 0.5f);
}

// --- Punto 5: carga en frío con el latido vivo -------------------------------------------------------------------

TEST_CASE("ws112 engine: a cold plugin load keeps answering the heartbeat", "[ws112][engine][busy]")
{
    audio_detail::ScopedJuceRuntime juce; // primero: el último en destruirse
    testing::DataDirGuard dataDir;
    {
        scan_detail::CatalogImpl catalog(dataDir.path / "plugins");
        REQUIRE(catalog.load());
        const auto file = dataDir.path / "fake-plugins" / "WS TestPlugin.vst3";
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file) << "ws112";
        catalog.store(file, scan_detail::fileSignature(file), {test::testPluginDescription()});
        REQUIRE(catalog.save());
    }
    SessionModel session;
    session.id = "ws112-cold-load";
    session.name = "WS-112";
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    session.channels = {channel(1, {1}, {1})};
    session.nextId = {2, 1, 1, 1};
    const auto file = dataDir.path / "ws112.wstage";
    REQUIRE(saveSessionFile(file, session, false).ok);

    EngineOptions options;
    options.product = "BacklineDSP Test";
    options.appVersion = "0.0.1";
    options.sessionFile = file;
    options.firstPort = testing::testPort();
    options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
    options.recoverAutosave = false;
    options.autosave = false;
    options.midiInbox = std::make_shared<MidiInbox>(16);
    options.limits = EditionLimits{};
    options.remoteUiDirectory = std::filesystem::path{};
    options.audio = EngineAudioMode::Device;
    options.audioEngineFactory = [] { return audio_detail::createSimulatedAudioEngine({}); };
    options.pluginFormats = []
    {
        test::TestPlugin::Options plugin;
        plugin.instantiateDelayMs = 1500; // carga en frío (WS-107: 1,1 s con Pro-Q 4)
        std::vector<std::unique_ptr<PluginFormat>> formats;
        formats.push_back(std::make_unique<test::TestPluginFormat>(PluginFormatId::Vst3, plugin));
        return formats;
    };
    auto engine = createEngine(options);
    const auto started = engine->start();
    REQUIRE(started.ok);
    const auto discovery = readDiscoveryFile();
    REQUIRE(discovery.has_value());

    // Un cliente "remoto" en otro hilo: latido cada 333 ms, carga el plugin a los 0,6 s y pide el diagnóstico al final.
    struct Seen
    {
        bool connected = false;
        std::optional<Result> load;
        std::optional<Result> report;
        std::vector<std::pair<Clock::time_point, bool>> pongs; // llegada, busy
    } seen;
    std::atomic<bool> done{false};
    test::ScopedTestThread remote(
        [&]
        {
            EngineClient client;
            EngineClient::Options o;
            o.port = started.port;
            o.token = discovery->token;
            o.kind = ClientKind::Remote;
            o.name = "ws112-remote";
            seen.connected = client.connect(o, 5s);
            if (seen.connected)
            {
                std::uint64_t seq = 0;
                std::uint64_t loadId = 0;
                std::uint64_t reportId = 0;
                const auto t0 = Clock::now();
                auto nextPing = t0;
                while (Clock::now() - t0 < 4500ms)
                {
                    const auto now = Clock::now();
                    if (now >= nextPing)
                    {
                        client.send(ClientMessage{Ping{++seq}});
                        nextPing += std::chrono::milliseconds(kPingIntervalMs);
                    }
                    if (loadId == 0 && now - t0 >= 600ms)
                        loadId = client.sendCommand(PluginLoad{ChannelId{1}, std::nullopt, testPluginRef()});
                    if (reportId == 0 && seen.load)
                        reportId = client.sendCommand(DiagnosticsReport{"json", false});
                    if (auto message = client.receive(5ms))
                    {
                        if (const auto* pong = std::get_if<Pong>(&*message))
                            seen.pongs.emplace_back(Clock::now(), pong->busy);
                        else if (const auto* result = std::get_if<Result>(&*message))
                        {
                            if (result->requestId == loadId)
                                seen.load = *result;
                            else if (result->requestId == reportId)
                                seen.report = *result;
                        }
                    }
                }
            }
            done = true;
        },
        [&] {});
    while (!done) // el hilo del test es main: bombea el motor (y se bloquea 1,5 s dentro de plugin.load)
    {
        engine->pump();
        juce.runFor(1);
    }
    remote.join();
    engine->stop();

    REQUIRE(seen.connected);
    REQUIRE(seen.load.has_value());
    CHECK(seen.load->ok);
    REQUIRE(seen.pongs.size() >= 8);
    double worstGap = 0.0;
    for (std::size_t i = 1; i < seen.pongs.size(); ++i)
        worstGap = std::max(
            worstGap, std::chrono::duration<double, std::milli>(seen.pongs[i].first - seen.pongs[i - 1].first).count());
    const auto busy = std::count_if(seen.pongs.begin(), seen.pongs.end(), [](const auto& p) { return p.second; });
    std::cout << "[ws112] motor: carga en frío de 1,5 s con el remoto conectado: " << seen.pongs.size() << " pong ("
              << busy << " desde red), peor hueco " << worstGap << " ms" << std::endl;
    CHECK(busy >= 2);
    CHECK(worstGap < 999.0); // el remoto web reconecta a los 999 ms sin pong
    REQUIRE(seen.report.has_value());
    REQUIRE(seen.report->ok);
    const auto report = nlohmann::json::parse(nlohmann::json::parse(seen.report->data).at("text").get<std::string>());
    CHECK(report.at("network").at("commandQueue").at("busyPongs").get<int>() == busy);
    CHECK(report.at("performance").contains("maxGapNs"));
}

// --- Hallazgo del soak de 4 h: hasEditor() en cada publicación ------------------------------------------------

TEST_CASE("ws112 host: building the state does not ask the plugin for its editor every time", "[ws112][host][editor]")
{
    // En VST3, JUCE responde hasEditor() creando y destruyendo una vista del editor. AudioHost::runtime() lo preguntaba
    // en cada publicación del estado: 28 % del trabajo de main en el soak de 4 h, con el plugin de tortura.
    RigOptions options;
    options.testPlugin.editorWidth = 320;
    options.testPlugin.editorHeight = 200;
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1}), channel(2, {2}, {2}, {2})};
    rig.session.plugins = {pluginModel(1, testPluginRef()), pluginModel(2, fakeRef(kFakeDelay64))};
    rig.session.nextId = {3, 3, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
    const int before = test::TestPlugin::hasEditorCalls();
    for (int i = 0; i < 200; ++i)
    {
        const auto rt = rig.host->runtime();
        REQUIRE(rt.plugins.size() == 2);
        CHECK(rt.plugins[0].hasEditor); // el TestPlugin con editor
        CHECK_FALSE(rt.plugins[1].hasEditor);
    }
    CHECK(test::TestPlugin::hasEditorCalls() - before <= 1); // como mucho la primera vez
}

TEST_CASE("ws112 measure: recall cost with 1100 params, all changed vs 3 changed", "[.][ws112-measure]")
{
    // Antes de WS-112 todo recall enviaba los 1 100 parámetros: su coste es el de "todos cambian". Ahora, si cambian 3,
    // sólo viajan 3. Se mide main (apply: plan y textos), el bloque de audio que aplica el recall y el volcado al
    // modelo.
    RigOptions options;
    options.testPlugin.extraParams = 1095;
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 4, 1};
    REQUIRE(rig.start());
    rig.render(4);
    rig.tick();
    Snapshot a = snapshotOfCurrent(rig.session, 1, 1);
    Snapshot all = a;
    all.id = SnapshotId{2};
    for (auto& saved : all.plugins.front().params)
        if (saved.id.value > 3000)
            saved.value = 0.25f;
    Snapshot three = a;
    three.id = SnapshotId{3};
    setSnapshotParam(three, 3010, 0.1f);
    setSnapshotParam(three, 3500, 0.2f);
    setSnapshotParam(three, 4000, 0.3f);
    rig.session.snapshots = {a, all, three};

    const auto measure = [&](std::uint32_t target, const char* label)
    {
        double mainMs = 0.0, blockMs = 0.0, flushMs = 0.0;
        std::size_t sent = 0;
        constexpr int kRounds = 20;
        for (int i = 0; i < kRounds; ++i)
        {
            for (const std::uint32_t id : {target, 1u}) // ida y vuelta: mide los dos sentidos
            {
                auto t0 = Clock::now();
                REQUIRE(rig.apply(SnapshotRecall{SnapshotId{id}}).ok());
                auto t1 = Clock::now();
                rig.render(1);
                auto t2 = Clock::now();
                rig.tick();
                auto t3 = Clock::now();
                mainMs += std::chrono::duration<double, std::milli>(t1 - t0).count();
                blockMs += std::chrono::duration<double, std::milli>(t2 - t1).count();
                flushMs += std::chrono::duration<double, std::milli>(t3 - t2).count();
                sent += rig.host->recallStats().lastSent;
            }
        }
        const double n = 2.0 * kRounds;
        std::cout << "[ws112] recall " << label << ": " << static_cast<double>(sent) / n
                  << " parámetros enviados; main " << mainMs / n << " ms, bloque de audio " << blockMs / n
                  << " ms, volcado al modelo " << flushMs / n << " ms (media de " << n << " recalls)" << std::endl;
        CHECK(mismatchesWith(rig, a) == 0);
    };
    measure(2, "con los 1 100 cambiados (lo que costaba antes cualquier recall)");
    measure(3, "con 3 cambiados (WS-112)");
}
