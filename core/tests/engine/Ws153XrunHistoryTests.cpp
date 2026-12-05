// WS-153: historial de cortes de audio en main (XrunHistory), registro en disco rotativo (XrunDiskLog), el AudioHost
// con el simulado manual (marca de apertura, `since`, cortes provocados, reinicio que no borra el historial y
// `engine.audio.xruns` en el estado) y el motor completo con el simulado en tiempo real y fallos programados
// (`audio.xrunLog`, `audio.resetXruns`, registro en `<datos>/logs` e informe de diagnóstico). Sin hardware ni ventanas.
// El hilo del test es main (ADR-0005). Nombres de TEST_CASE en ASCII (ctest en Windows).

#include "Ws056Support.h"

#include "../protocol/ProtocolTestSupport.h"
#include "../support/ScopedTestThread.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/session/SessionIo.h"
#include "engine/AudioState.h"
#include "engine/DiagnosticsReport.h"
#include "engine/XrunHistory.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using namespace std::chrono_literals;
using json = nlohmann::json;

namespace
{
XrunEntry cutEntry(XrunKind kind, double valueMs)
{
    XrunEntry e;
    e.kind = XrunEntryKind::Cut;
    e.cut.kind = kind;
    e.cut.source = kind == XrunKind::Overload ? XrunSource::Callback : XrunSource::Gap;
    e.cut.valueMs = valueMs;
    e.cut.periodMs = 10.0;
    e.cut.msSinceStreamStart = 5'000.0;
    e.atMs = 1'000;
    e.wallTimeMs = 1'762'978'443'120;
    return e;
}

/// Renderiza un bloque del simulado manual cada ~2 ms durante `ms`. Con 2048 muestras el periodo es de 42,7 ms y el
/// hueco empieza en 85 ms: ni el temporizador de 15,6 ms de Windows en un equipo cargado lo alcanza.
void steadyFor(HostRig& rig, std::chrono::milliseconds ms)
{
    const auto end = std::chrono::steady_clock::now() + ms;
    while (std::chrono::steady_clock::now() < end)
    {
        rig.sim->renderBlocks(1);
        std::this_thread::sleep_for(2ms);
    }
}
} // namespace

TEST_CASE("ws153 history: bounded ring, sinceSeq, dropped and the latest cut", "[engine][xruns][ws153]")
{
    XrunHistory history(5);
    CHECK(history.lastSeq() == 0);
    CHECK(history.lastCut() == nullptr);
    CHECK(history.since(0).entries.empty());
    for (int i = 0; i < 8; ++i)
        CHECK(history.add(cutEntry(XrunKind::Late, 30.0 + i)) == static_cast<std::uint64_t>(i + 1));
    XrunEntry reset;
    reset.kind = XrunEntryKind::Reset;
    reset.reason = "user";
    CHECK(history.add(reset) == 9);
    CHECK(history.size() == 5);
    CHECK(history.lastSeq() == 9);

    auto slice = history.since(0); // quedan 5..9; se perdieron 1..4
    REQUIRE(slice.entries.size() == 5);
    CHECK(slice.entries.front().seq == 5);
    CHECK(slice.dropped == 4);
    CHECK(slice.lastSeq == 9);
    slice = history.since(6);
    REQUIRE(slice.entries.size() == 3);
    CHECK(slice.entries.front().seq == 7);
    CHECK(slice.dropped == 0);
    CHECK(history.since(9).entries.empty());
    CHECK(history.since(100).entries.empty());

    // El último corte salta las marcas.
    REQUIRE(history.lastCut() != nullptr);
    CHECK(history.lastCut()->seq == 8);
    const auto latest = history.latest(2);
    REQUIRE(latest.size() == 2);
    CHECK(latest[0].seq == 8);
    CHECK(latest[1].kind == XrunEntryKind::Reset);
    CHECK(history.latest(50).size() == 5);
    CHECK(XrunHistory().capacity() == kXrunHistoryCapacity);
}

TEST_CASE("ws153 history: entry and since json, local wall time and the log line", "[engine][xruns][ws153]")
{
    auto e = cutEntry(XrunKind::Late, 31.2468);
    e.seq = 12;
    e.cut.driverXruns = 1;
    const auto j = xrunEntryJson(e);
    CHECK(j["seq"] == 12);
    CHECK(j["type"] == "cut");
    CHECK(j["kind"] == "late");
    CHECK(j["source"] == "gap");
    CHECK(j["valueMs"] == 31.247);
    CHECK(j["periodMs"] == 10.0);
    CHECK(j["msSinceStreamStart"] == 5000.0);
    CHECK(j["driverXruns"] == 1);
    CHECK(j["atMs"] == 1000);
    CHECK(j["wallTimeMs"] == 1'762'978'443'120);
    const std::regex local(R"(\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.120[+-]\d{2}:\d{2})");
    CHECK(std::regex_match(j["wallTime"].get<std::string>(), local));
    e.cut.msSinceStreamStart = -1.0;
    CHECK(xrunEntryJson(e)["msSinceStreamStart"].is_null());

    XrunEntry opened;
    opened.kind = XrunEntryKind::DeviceOpened;
    opened.backend = "Windows Audio";
    opened.device = "Altavoces (Realtek)";
    opened.sampleRate = 48000.0;
    opened.bufferSize = 480;
    const auto o = xrunEntryJson(opened);
    CHECK(o["type"] == "deviceOpened");
    CHECK(o["bufferSize"] == 480);
    CHECK_FALSE(o.contains("kind"));
    const auto since = xrunSinceJson(XrunSince{70'010, 1'762'978'511'130, "user"});
    CHECK(since["reason"] == "user");
    CHECK(since["atMs"] == 70'010);

    const auto line = xrunLogLine(e);
    CHECK(line.find("#12 corte late (gap) 31.247 ms con periodo 10.000 ms") != std::string::npos);
    CHECK(line.find("xruns del driver 1") != std::string::npos);
    CHECK(xrunLogLine(opened).find("dispositivo abierto: Windows Audio / Altavoces (Realtek), 48000 Hz, 480") !=
          std::string::npos);
}

TEST_CASE("ws153 history: the disk log appends lines and rotates keeping the newest files", "[engine][xruns][ws153]")
{
    testing::DataDirGuard dir; // carpeta temporal propia
    const auto logs = dir.path / "logs";
    XrunDiskLog log(logs, 1024, 2);
    CHECK(log.append({}));
    CHECK_FALSE(std::filesystem::exists(log.file()));
    const std::string line(100, 'x');
    for (int batch = 0; batch < 40; ++batch)
        REQUIRE(log.append({line + std::to_string(batch), line}));
    CHECK(std::filesystem::exists(log.file()));
    CHECK(std::filesystem::exists(logs / "audio-cuts.1.log"));
    CHECK(std::filesystem::exists(logs / "audio-cuts.2.log"));
    CHECK_FALSE(std::filesystem::exists(logs / "audio-cuts.3.log"));
    // Cada archivo se pasa como mucho un lote del tope; el actual lleva el último lote.
    CHECK(std::filesystem::file_size(log.file()) < 1024 + 2 * 110);
    std::ifstream in(log.file());
    std::stringstream text;
    text << in.rdbuf();
    CHECK(text.str().find(line + "39") != std::string::npos);
}

TEST_CASE("ws153 host: opening marks the history, cuts arrive with their class and a reset keeps the history",
          "[ws153][host][xruns]")
{
    RigOptions options;
    options.bufferSize = 2048; // periodo de 42,7 ms: el hilo del test mantiene la cadencia sin huecos
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId = {2, 1, 1, 1};
    REQUIRE(rig.start());

    // Apertura: marca en el historial y `since` con motivo "open".
    auto rt = rig.host->runtime();
    REQUIRE(rt.xrunSince.has_value());
    CHECK(rt.xrunSince->reason == "open");
    auto log = rig.host->xrunLog(0);
    REQUIRE_FALSE(log.entries.empty());
    CHECK(log.entries.front().kind == XrunEntryKind::DeviceOpened);
    CHECK(log.entries.front().bufferSize == 2048);
    CHECK(log.entries.front().backend == std::string(audio_detail::kSimulatedBackend));

    // Una sobrecarga en el primer bloque tras conectar el grafo: dentro de la gracia, «al arrancar».
    REQUIRE(rig.sim->injectFaults({{audio_detail::SimulatedFault::Kind::Overload, 0, 60}}) == 1);
    steadyFor(rig, 2'200ms);
    rig.tick(300);
    auto status = rig.host->runtime().status;
    CHECK(status.startupXruns >= 1);
    // La sobrecarga provocada (60 ms) quedó como «al arrancar», no como sobrecarga.
    const auto findCut = [&](XrunSource source, double minMs)
    {
        const auto all = rig.host->xrunLog(0).entries;
        const auto it = std::find_if(all.begin(), all.end(),
                                     [&](const XrunEntry& e)
                                     {
                                         return e.kind == XrunEntryKind::Cut && e.cut.source == source &&
                                                e.cut.valueMs >= minMs && e.cut.msSinceStreamStart >= 0.0;
                                     });
        return it == all.end() ? std::optional<XrunEntry>{} : std::optional<XrunEntry>(*it);
    };
    const auto startupCut = findCut(XrunSource::Callback, 60.0);
    REQUIRE(startupCut.has_value());
    CHECK(startupCut->cut.kind == XrunKind::Startup);

    // Fuera de la gracia: sobrecarga de 60 ms (más que el periodo de 42,7 ms).
    rig.sim->injectFaults({{audio_detail::SimulatedFault::Kind::Overload, 0, 60}});
    steadyFor(rig, 300ms);
    rig.tick(300);
    rt = rig.host->runtime();
    // Un corte natural del equipo (hueco de más de 85 ms) puede sumarse: los contadores van con >=, y lo provocado se
    // busca en el historial.
    CHECK(rt.status.overloads >= 1);
    CHECK(xrunTotal(rt.status) == rt.status.overloads + rt.status.lateCallbacks + rt.status.driverCuts);
    const auto all = rig.host->xrunLog(0).entries;
    const auto overload = std::find_if(
        all.begin(), all.end(), [](const XrunEntry& e)
        { return e.kind == XrunEntryKind::Cut && e.cut.kind == XrunKind::Overload && e.cut.valueMs >= 60.0; });
    REQUIRE(overload != all.end());
    CHECK(overload->cut.msSinceStreamStart > 2'000.0);
    CHECK(overload->wallTimeMs > 0);
    // El hueco que deja la sobrecarga es su consecuencia: ningún corte tardío en los 200 ms siguientes.
    CHECK(std::none_of(all.begin(), all.end(),
                       [&](const XrunEntry& e)
                       {
                           return e.kind == XrunEntryKind::Cut && e.cut.kind == XrunKind::Late &&
                                  e.cut.monotonicNs > overload->cut.monotonicNs &&
                                  e.cut.monotonicNs < overload->cut.monotonicNs + 200'000'000;
                       }));
    REQUIRE(rt.xrunLast.has_value());
    const auto beforeReset = rt.xrunLastSeq;

    // El estado publica el desglose con el total que enseñan las interfaces.
    nlohmann::json state;
    applyAudioRuntime(state, rt);
    const auto& x = state["engine"]["audio"]["xruns"];
    CHECK(x["total"] == xrunTotal(rt.status));
    CHECK(x["overload"] == rt.status.overloads);
    CHECK(x["startup"] == rt.status.startupXruns);
    CHECK(x["since"]["reason"] == "open");
    CHECK(x["last"]["type"] == "cut");
    CHECK(x["last"]["seq"] == rt.xrunLast->seq);
    CHECK(x["lastSeq"] == beforeReset);

    // audio.resetXruns: contadores a cero, `since` del usuario y el historial sigue con una marca nueva.
    REQUIRE(rig.host->resetXruns());
    rig.tick(300);
    rt = rig.host->runtime();
    CHECK(xrunTotal(rt.status) == 0);
    CHECK(rt.status.startupXruns == 0);
    REQUIRE(rt.xrunSince.has_value());
    CHECK(rt.xrunSince->reason == "user");
    CHECK(rt.xrunLastSeq > beforeReset);
    log = rig.host->xrunLog(0);
    REQUIRE(log.entries.size() >= 3);
    CHECK(log.entries.back().kind == XrunEntryKind::Reset);
    CHECK(log.entries.back().reason == "user");
    CHECK(std::any_of(log.entries.begin(), log.entries.end(), [](const XrunEntry& e)
                      { return e.kind == XrunEntryKind::Cut && e.cut.kind == XrunKind::Overload; }));
    CHECK(rig.host->xrunLog(log.lastSeq).entries.empty());
    CHECK(rig.host->recentXruns(1).front().kind == XrunEntryKind::Reset);
}

// --- Motor completo: protocolo, registro en disco e informe ---------------------------------------------------------

namespace
{
/// Motor real con el simulado en tiempo real y fallos programados (lo que hace `BACKLINEDSP_SIM_FAULTS` con
/// `--headless --audio=simulated`), sin plugins, y un cliente conectado.
class XrunEngineRig
{
public:
    /// `blockDiskLog`: una carpeta ocupa el sitio de `<datos>/logs/audio-cuts.log`, así que el registro no se puede
    /// escribir (WS-153, QA: las líneas no escritas se cuentan).
    explicit XrunEngineRig(std::vector<audio_detail::SimulatedFault> faults, bool blockDiskLog = false)
    {
        if (blockDiskLog)
        {
            std::filesystem::create_directories(dataDir.path / "logs" / "audio-cuts.log");
            std::ofstream(dataDir.path / "logs" / "audio-cuts.log" / "ocupado.txt") << "x";
        }
        SessionModel s;
        s.id = "ws153-engine-test";
        s.name = "WS-153";
        s.audio.sampleRate = 48000.0;
        s.audio.bufferSize = 480;
        s.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
        s.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
        s.channels = {channel(1, {1}, {1})};
        s.nextId = {2, 1, 1, 1};
        const auto file = dataDir.path / "ws153.wstage";
        REQUIRE(saveSessionFile(file, s, false).ok);

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = std::filesystem::path{};
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = [faults]
        {
            audio_detail::SimulatedAudioOptions simulated;
            simulated.faults = faults;
            return audio_detail::createSimulatedAudioEngine(simulated);
        };
        options.pluginFormats = [] { return std::vector<std::unique_ptr<PluginFormat>>{}; };
        engine = createEngine(options);
        const auto started = engine->start();
        REQUIRE(started.ok);
        const auto discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
        EngineClient::Options clientOptions;
        clientOptions.port = started.port;
        clientOptions.token = discovery->token;
        std::atomic<bool> done{false};
        bool connected = false;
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

    ~XrunEngineRig()
    {
        client.close();
        engine->stop();
        engine.reset();
    }

    XrunEngineRig(const XrunEngineRig&) = delete;
    XrunEngineRig& operator=(const XrunEngineRig&) = delete;

    void pumpOnce()
    {
        engine->pump();
        juce.runFor(1);
        while (auto message = client.receive(std::chrono::milliseconds(0)))
        {
        }
    }

    void pumpFor(std::chrono::milliseconds duration)
    {
        const auto deadline = std::chrono::steady_clock::now() + duration;
        while (std::chrono::steady_clock::now() < deadline)
            pumpOnce();
    }

    Result call(const Command& command)
    {
        const auto id = client.sendCommand(command);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline)
        {
            engine->pump();
            juce.runFor(1);
            while (auto message = client.receive(std::chrono::milliseconds(0)))
            {
                if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                    return *result;
                if (const auto* full = std::get_if<StateFull>(&*message))
                    lastState = json::parse(full->state);
            }
        }
        FAIL("sin result para el comando");
        return {};
    }

    json state()
    {
        lastState = json();
        call(StateGet{});
        pumpFor(50ms);
        return lastState;
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el último en destruirse
    testing::DataDirGuard dataDir;
    std::unique_ptr<Engine> engine;
    EngineClient client;
    json lastState;
};

json dataOf(const Result& result)
{
    REQUIRE(result.ok);
    return json::parse(result.data);
}
} // namespace

TEST_CASE("ws153 engine: audio.xrunLog, the xruns state, a reset that keeps the history, the disk log and the report",
          "[ws153][engine][xruns]")
{
    using Kind = audio_detail::SimulatedFault::Kind;
    // Desde el primer arranque del stream: sobrecarga al arrancar, y pasada la gracia una sobrecarga, una llamada
    // tardía y dos xruns del driver lejos de cualquier corte.
    // A los 6 s, una llamada tardía con un xrun del driver en el mismo bloque: debe fundirse (driverXruns == 1).
    XrunEngineRig rig({{Kind::Overload, 150, 15},
                       {Kind::Overload, 3'500, 15},
                       {Kind::Late, 4'000, 45},
                       {Kind::Driver, 4'700, 2},
                       {Kind::Late, 6'000, 45},
                       {Kind::Driver, 6'000, 1}});
    rig.pumpFor(7'000ms);

    auto log = dataOf(rig.call(AudioXrunLog{0}));
    REQUIRE(log["entries"].is_array());
    CHECK(log["capacity"] == kXrunHistoryCapacity);
    CHECK(log["dropped"] == 0);
    REQUIRE(log["droppedEvents"].is_number_unsigned()); // cortes que no llegaron al historial (sonda, cola llena…)
    CHECK(log["since"]["reason"] == "open");
    const auto count = [&](const json& entries, const std::string& type, const std::string& kind)
    {
        return std::count_if(entries.begin(), entries.end(),
                             [&](const json& e) { return e["type"] == type && (kind.empty() || e["kind"] == kind); });
    };
    const json entries = log["entries"]; // copia: `log` se reasigna más abajo
    CHECK(count(entries, "deviceOpened", "") >= 1);
    CHECK(count(entries, "cut", "startup") >= 1);
    CHECK(count(entries, "cut", "overload") >= 1);
    CHECK(count(entries, "cut", "late") >= 1);
    CHECK(count(entries, "cut", "driver") + count(entries, "cut", "late") >= 2);
    for (const auto& e : entries)
        if (e["type"] == "cut" && e["kind"] == "overload")
            CHECK(e["valueMs"].get<double>() >= 15.0);
    // La llamada tardía provocada a los 6 s absorbió el xrun del driver de su mismo bloque.
    CHECK(std::any_of(entries.begin(), entries.end(),
                      [](const json& e)
                      {
                          return e["type"] == "cut" && e["kind"] == "late" && e["valueMs"].get<double>() >= 45.0 &&
                                 e["driverXruns"] == 1;
                      }));
    // Y los dos xruns del 4,7 s, lejos de cualquier corte, salieron como un corte del driver.
    CHECK(std::any_of(entries.begin(), entries.end(), [](const json& e)
                      { return e["type"] == "cut" && e["kind"] == "driver" && e["driverXruns"] == 2; }));
    const auto lastSeq = log["lastSeq"].get<std::uint64_t>();
    CHECK(lastSeq == entries.back()["seq"].get<std::uint64_t>());

    // El estado publica el desglose con el total y el último corte.
    auto state = rig.state();
    const auto& x = state["engine"]["audio"]["xruns"];
    CHECK(x["total"].get<int>() >= 2);
    CHECK(x["total"] == x["overload"].get<int>() + x["late"].get<int>() + x["driver"].get<int>());
    CHECK(x["last"]["type"] == "cut");
    CHECK(state["engine"]["audio"]["overruns"].get<int>() >= 1); // los de siempre, en bruto

    // audio.resetXruns: contadores a cero, since del usuario, el historial sigue y gana la marca.
    CHECK(dataOf(rig.call(AudioResetXruns{}))["applied"] == true);
    log = dataOf(rig.call(AudioXrunLog{0}));
    CHECK(log["since"]["reason"] == "user");
    // El historial no se borra: todo lo anterior sigue y gana la marca (y quizá algún corte natural posterior).
    CHECK(log["entries"].size() >= entries.size() + 1);
    CHECK(log["entries"][0]["seq"] == entries[0]["seq"]);
    const auto after = dataOf(rig.call(AudioXrunLog{lastSeq}));
    REQUIRE(after["entries"].size() >= 1);
    CHECK(std::any_of(after["entries"].begin(), after["entries"].end(),
                      [](const json& e) { return e["type"] == "reset" && e["reason"] == "user"; }));
    for (const auto& e : after["entries"])
        CHECK(e["seq"].get<std::uint64_t>() > lastSeq);
    rig.pumpFor(400ms);
    state = rig.state();
    // A cero tras el reinicio, salvo cortes naturales del equipo posteriores, que estarían en el historial tras la
    // marca.
    const auto sinceReset = dataOf(rig.call(AudioXrunLog{lastSeq}))["entries"];
    std::int64_t resetSeq = -1;
    long long cutsAfterReset = 0;
    for (const auto& e : sinceReset)
    {
        if (e["type"] == "reset")
            resetSeq = e["seq"].get<std::int64_t>();
        else if (e["type"] == "cut" && resetSeq >= 0)
            ++cutsAfterReset;
    }
    REQUIRE(resetSeq > 0);
    CHECK(state["engine"]["audio"]["xruns"]["total"].get<long long>() <= cutsAfterReset);
    CHECK(state["engine"]["audio"]["xruns"]["since"]["reason"] == "user");

    // Registro en disco escrito por main en `<datos>/logs`.
    const auto file = rig.dataDir.path / "logs" / "audio-cuts.log";
    REQUIRE(std::filesystem::exists(file));
    std::ifstream in(file);
    std::stringstream text;
    text << in.rdbuf();
    CHECK(text.str().find("dispositivo abierto: Simulated") != std::string::npos);
    CHECK(text.str().find("corte overload (callback)") != std::string::npos);
    CHECK(text.str().find("contador de cortes a cero (user)") != std::string::npos);

    // Informe de diagnóstico: contadores, since y las últimas entradas del historial.
    const auto report = dataOf(rig.call(DiagnosticsReport{"json", false}));
    const auto parsed = json::parse(report["text"].get<std::string>());
    CHECK(parsed["performance"]["xruns"]["since"]["reason"] == "user");
    REQUIRE(parsed["performance"]["xrunHistory"].is_array());
    CHECK(parsed["performance"]["xrunHistory"].back()["type"] == "reset");
    CHECK(parsed["performance"]["xrunHistory"].size() <= kDiagnosticsXrunEntries);
    CHECK(parsed["performance"]["xrunLost"].is_number_unsigned());
    const auto markdown = dataOf(rig.call(DiagnosticsReport{"markdown", false}))["text"].get<std::string>();
    CHECK(markdown.find("Llamadas tardías del sistema") != std::string::npos);
    CHECK(markdown.find("Perdidos sin llegar al historial") != std::string::npos);
    CHECK(markdown.find("Últimas") != std::string::npos);
}

TEST_CASE("ws153 host: the lost cut count never goes down, not even while a reopen is in progress",
          "[ws153][host][xruns]")
{
    RigOptions options;
    options.bufferSize = 32;   // periodo de 0,67 ms: cada bloque tras una pausa de 2 ms es un hueco
    options.openDelayMs = 300; // la reapertura tarda: se mira el contador mientras el hilo de dispositivos trabaja
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId = {2, 1, 1, 1};
    REQUIRE(rig.start());
    // 320 huecos sin que main vacíe la cola (capacidad 256): la cola tira los que no caben y se cuentan como perdidos.
    for (int i = 0; i < 320; ++i)
    {
        rig.sim->renderBlocks(1);
        std::this_thread::sleep_for(2ms);
    }
    rig.tick(300);
    const auto lostBefore = rig.host->xrunLostEvents();
    REQUIRE(lostBefore >= 1);

    // Reapertura (otro buffer): durante el open() el estado publicado es el de «opening», pero el contador no baja.
    bool done = false;
    rig.host->requestDevice(AudioDeviceSetup{std::string(audio_detail::kSimulatedBackend),
                                             std::string(audio_detail::kSimulatedDevice),
                                             std::string(audio_detail::kSimulatedDevice),
                                             48000.0,
                                             64,
                                             {},
                                             {}},
                            [&](std::optional<ErrorInfo> error) { done = !error; });
    bool sawOpening = false;
    std::uint64_t lowest = lostBefore;
    REQUIRE(rig.pumpUntil(
        [&]
        {
            if (rig.host->runtime().opening)
                sawOpening = true;
            lowest = std::min(lowest, rig.host->xrunLostEvents());
            return done;
        }));
    CHECK(sawOpening);
    CHECK(lowest >= lostBefore);
    rig.tick(300);
    CHECK(rig.host->xrunLostEvents() >= lostBefore);
}

TEST_CASE("ws153 engine: log lines that cannot reach the disk are counted in the diagnostics report",
          "[ws153][engine][xruns]")
{
    XrunEngineRig rig({}, true); // la carpeta ocupa el sitio del archivo del registro
    rig.pumpFor(1'500ms);        // al abrir el dispositivo se escribe (o se intenta) la marca `deviceOpened`
    const auto log = dataOf(rig.call(AudioXrunLog{0}));
    REQUIRE(log["entries"].size() >= 1); // el historial sigue completo aunque el disco falle
    const auto report = json::parse(dataOf(rig.call(DiagnosticsReport{"json", false}))["text"].get<std::string>());
    REQUIRE(report["performance"]["xrunLogNotWritten"].is_number_unsigned());
    CHECK(report["performance"]["xrunLogNotWritten"].get<std::uint64_t>() >= 1);
    const auto markdown = dataOf(rig.call(DiagnosticsReport{"markdown", false}))["text"].get<std::string>();
    CHECK(markdown.find("Líneas del registro no escritas en disco") != std::string::npos);
}

TEST_CASE("ws153 host: since, last and the counters are always published together, also right after a reset",
          "[ws153][host][xruns]")
{
    RigOptions options;
    options.bufferSize = 2048; // periodo de 42,7 ms: el hilo del test mantiene la cadencia sin huecos
    options.openDelayMs = 300; // la reapertura tarda: se lee el estado mientras abre
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId = {2, 1, 1, 1};
    REQUIRE(rig.start());
    // El estado tal como lo publicaría el motor ahora mismo, sin bombear.
    const auto stateNow = [&]
    {
        nlohmann::json state;
        applyAudioRuntime(state, rig.host->runtime());
        return state["engine"]["audio"];
    };
    steadyFor(rig, 2'200ms); // fuera de la gracia
    rig.sim->injectFaults({{audio_detail::SimulatedFault::Kind::Overload, 0, 60}});
    steadyFor(rig, 300ms);
    rig.tick(300);
    auto audio = stateNow();
    REQUIRE(audio["xruns"]["total"].get<int>() >= 1);

    // 1. audio.resetXruns y el estado leído en el acto, sin pump: `since` del usuario y todo a cero, a la vez.
    REQUIRE(rig.host->resetXruns());
    audio = stateNow();
    CHECK(audio["xruns"]["since"]["reason"] == "user");
    CHECK(audio["xruns"]["total"] == 0);
    CHECK(audio["xruns"]["overload"] == 0);
    CHECK(audio["xruns"]["startup"] == 0);
    CHECK(audio["xruns"]["interruptions"] == 0);
    CHECK(audio["overruns"] == 0);
    CHECK(audio["callbackGaps"] == 0);
    const auto newest = rig.host->recentXruns(1);
    REQUIRE(newest.size() == 1);
    CHECK(newest.front().kind == XrunEntryKind::Reset);
    CHECK(audio["xruns"]["lastSeq"] == newest.front().seq);

    // 2. audio.xrunLog recoge un corte nuevo: `last` y el total salen juntos, también sin pump.
    rig.sim->injectFaults({{audio_detail::SimulatedFault::Kind::Overload, 0, 60}});
    steadyFor(rig, 300ms);
    const auto slice = rig.host->xrunLog(0);
    REQUIRE_FALSE(slice.entries.empty());
    audio = stateNow();
    CHECK(audio["xruns"]["lastSeq"] == slice.lastSeq);
    REQUIRE(audio["xruns"]["last"].is_object());
    CHECK(audio["xruns"]["last"]["kind"] == "overload");
    CHECK(audio["xruns"]["total"].get<int>() >= 1);
    CHECK(audio["xruns"]["since"]["reason"] == "user");
    const auto totalBeforeReopen = audio["xruns"]["total"];

    // 3. Reapertura: mientras sonda y abre, los contadores siguen siendo los del `since` vigente; al abrir, los dos
    // nuevos.
    bool done = false;
    rig.host->requestDevice(AudioDeviceSetup{std::string(audio_detail::kSimulatedBackend),
                                             std::string(audio_detail::kSimulatedDevice),
                                             std::string(audio_detail::kSimulatedDevice),
                                             48000.0,
                                             1024,
                                             {},
                                             {}},
                            [&](std::optional<ErrorInfo> error) { done = !error; });
    bool sawOpening = false;
    REQUIRE(rig.pumpUntil(
        [&]
        {
            if (!done && rig.host->runtime().opening)
            {
                sawOpening = true;
                const auto during = stateNow();
                CHECK(during["xruns"]["total"] == totalBeforeReopen);
                CHECK(during["xruns"]["since"]["reason"] == "user");
            }
            return done;
        }));
    CHECK(sawOpening);
    audio = stateNow();
    CHECK(audio["xruns"]["since"]["reason"] == "open");
    CHECK(audio["xruns"]["total"] == 0);
    CHECK(audio["xruns"]["startup"] == 0);

    // 4. El motor pone sus contadores a cero por su cuenta (reintento, panel del driver): `since` va con ellos.
    rig.sim->injectFaults({{audio_detail::SimulatedFault::Kind::Overload, 0, 60}}); // en la gracia: «al arrancar»
    steadyFor(rig, 300ms);
    rig.tick(300);
    audio = stateNow();
    REQUIRE(audio["xruns"]["startup"].get<int>() >= 1);
    const auto sinceBefore = audio["xruns"]["since"]["atMs"].get<std::uint64_t>();
    std::this_thread::sleep_for(20ms);
    rig.sim->resetCounters();
    rig.tick(300);
    audio = stateNow();
    CHECK(audio["xruns"]["startup"] == 0);
    CHECK(audio["xruns"]["total"] == 0);
    CHECK(audio["xruns"]["since"]["reason"] == "open");
    CHECK(audio["xruns"]["since"]["atMs"].get<std::uint64_t>() > sinceBefore);
}
