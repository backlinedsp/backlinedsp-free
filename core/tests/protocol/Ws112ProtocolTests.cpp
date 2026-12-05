// WS-112: hallazgos de la prueba de resistencia (WS-107) en el servidor del protocolo y en el informe de diagnóstico.
//  - Cola de órdenes red -> main con tope por cliente y global: lo que pasa del tope se rechaza en el hilo de red con
//    `engine.busy` (details.reason = "commandQueueFull"), sin esperar a main.
//  - pump() contesta primero los `ping` y dedica como mucho kPumpCommandBudgetMs a las órdenes: una inundación de 2 000
//    órdenes/s no retrasa el latido ni a los demás clientes más allá del tope.
//  - Con main en una operación larga declarada (setMainBusy), el hilo de red contesta los `ping` con `busy: true`, como
//    mucho kMainBusyPongMaxMs; un bloqueo no declarado (o más largo) sigue viéndose como motor colgado.
//  - El informe de diagnóstico lleva la cola y los máximos de audio.
// Handler de mentira: el coste de cada orden se simula con espera activa (sleep_for en Windows dura 1-15 ms). Nombres
// de TEST_CASE en ASCII (ctest en Windows).

#include "../support/ScopedTestThread.h"
#include "ProtocolTestSupport.h"
#include "backlinedsp/protocol/Codec.h"
#include "engine/DiagnosticsReport.h"
#include "protocol/EngineClient.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace std::chrono_literals;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

namespace
{
constexpr const char* kToken = "tok-ws112-0123456789";
constexpr std::uint32_t kBusyNode = 77; ///< param.set a este nodo: main "carga un plugin" declarándolo (setMainBusy)
constexpr std::uint32_t kHangNode = 78; ///< param.set a este nodo: main se bloquea sin declararlo

/// Espera activa: el coste de una orden en main sin depender de la resolución del temporizador del sistema.
void spinFor(std::chrono::microseconds duration)
{
    const auto end = Clock::now() + duration;
    while (Clock::now() < end)
    {
    }
}

double msBetween(Clock::time_point a, Clock::time_point b)
{
    return std::chrono::duration<double, std::milli>(b - a).count();
}

class SlowHandler : public CommandHandler
{
public:
    std::variant<Welcome, ErrorInfo> onHello(const ClientInfo&, const Hello&) override
    {
        Welcome welcome;
        welcome.engineVersion = "test";
        welcome.product = "Ws112";
        welcome.instanceId = "ws112";
        welcome.limits = kReferenceLimits;
        return welcome;
    }

    Pong makePong(std::uint64_t seq) override
    {
        return Pong{seq, revision.load(), 0, 1000};
    }

    StateFull makeStateFull() override
    {
        return StateFull{revision.load(), "{}"};
    }

    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        if (const auto* set = std::get_if<ParamSet>(&envelope.command))
        {
            if (set->nodeId == PluginId{kBusyNode})
            {
                server->setMainBusy(true);
                spinFor(blockFor);
                server->setMainBusy(false);
            }
            else if (set->nodeId == PluginId{kHangNode})
                spinFor(blockFor);
            else
                spinFor(costPerCommand);
        }
        handled.fetch_add(1);
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        result.revision = revision.load();
        reply(std::move(result));
    }

    void onDisconnected(const ClientInfo&, bool) override
    {
    }

    ProtocolServerImpl* server = nullptr;
    std::atomic<std::uint64_t> revision{40};
    std::atomic<int> handled{0};
    std::chrono::microseconds costPerCommand{0};
    std::chrono::microseconds blockFor{1500ms};
};

struct Fixture
{
    Fixture()
    {
        handler.server = &server;
        ServerConfig config;
        config.firstPort = testing::testPort();
        config.lastPort = static_cast<std::uint16_t>(config.firstPort + 4);
        config.localToken = kToken;
        config.instanceId = "ws112";
        config.engineVersion = "test";
        const auto started = server.start(config, handler);
        REQUIRE(started.ok);
        port = started.port;
        startPumping();
    }

    ~Fixture()
    {
        pumper.reset();
        server.stop();
    }

    void startPumping()
    {
        pumper = std::make_unique<testing::PumpThread>([this] { server.pump(); });
    }

    void stopPumping()
    {
        pumper.reset();
    }

    EngineClient::Options options(const char* name = "ws112") const
    {
        EngineClient::Options o;
        o.port = port;
        o.token = kToken;
        o.name = name;
        return o;
    }

    SlowHandler handler;
    ProtocolServerImpl server;
    std::unique_ptr<testing::PumpThread> pumper;
    std::uint16_t port = 0;
};

/// Recoge todo lo que llegue a `client` durante `duration` (o hasta `done`).
std::vector<ServerMessage> drain(EngineClient& client, std::chrono::milliseconds duration,
                                 const std::function<bool(const std::vector<ServerMessage>&)>& done = {})
{
    std::vector<ServerMessage> out;
    const auto end = Clock::now() + duration;
    while (Clock::now() < end)
    {
        if (auto message = client.receive(10ms))
            out.push_back(std::move(*message));
        if (done && done(out))
            break;
    }
    return out;
}

std::vector<Result> resultsIn(const std::vector<ServerMessage>& messages)
{
    std::vector<Result> results;
    for (const auto& message : messages)
        if (const auto* result = std::get_if<Result>(&message))
            results.push_back(*result);
    return results;
}

bool isQueueFull(const Result& result)
{
    return !result.ok && result.error && result.error->code == ErrorCode::EngineBusy &&
           json::parse(result.error->details).value("reason", std::string()) == "commandQueueFull";
}

/// Pong recibido con su instante de llegada.
struct PongSeen
{
    Clock::time_point at;
    Pong pong;
};

/// Lo que mide un cliente "UI" en su propio hilo: latido cada 333 ms y una orden cada `commandEvery`.
struct UiProbe
{
    std::vector<double> pongMs;   ///< latencia de cada ping
    std::vector<double> resultMs; ///< latencia de cada orden
    std::vector<PongSeen> pongs;  ///< llegadas
    int busyRejections = 0;       ///< órdenes propias rechazadas por cola llena
    int missingResults = 0;
};

void runUiProbe(const Fixture& f, UiProbe& probe, std::chrono::milliseconds duration,
                std::chrono::milliseconds commandEvery, std::atomic<bool>& ready)
{
    EngineClient ui;
    if (!ui.connect(f.options("ui")))
    {
        ready = true;
        return;
    }
    ready = true;
    std::map<std::uint64_t, Clock::time_point> pings;
    std::map<std::uint64_t, Clock::time_point> commands;
    std::uint64_t seq = 0;
    auto nextPing = Clock::now();
    auto nextCommand = Clock::now();
    const auto end = Clock::now() + duration;
    const auto collect = [&](const ServerMessage& message)
    {
        const auto now = Clock::now();
        if (const auto* pong = std::get_if<Pong>(&message))
        {
            probe.pongs.push_back({now, *pong});
            if (const auto it = pings.find(pong->seq); it != pings.end())
            {
                probe.pongMs.push_back(msBetween(it->second, now));
                pings.erase(it);
            }
        }
        else if (const auto* result = std::get_if<Result>(&message))
            if (const auto it = commands.find(result->requestId); it != commands.end())
            {
                probe.resultMs.push_back(msBetween(it->second, now));
                if (isQueueFull(*result))
                    ++probe.busyRejections;
                commands.erase(it);
            }
    };
    while (Clock::now() < end)
    {
        const auto now = Clock::now();
        if (now >= nextPing)
        {
            ui.send(ClientMessage{Ping{++seq}});
            pings[seq] = now;
            nextPing += std::chrono::milliseconds(kPingIntervalMs);
        }
        if (commandEvery.count() > 0 && now >= nextCommand)
        {
            commands[ui.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.5f})] = now;
            nextCommand += commandEvery;
        }
        if (auto message = ui.receive(2ms))
            collect(*message);
    }
    for (const auto& message : drain(ui, 2s, [&](const auto&) { return commands.empty() && pings.empty(); }))
        collect(message);
    probe.missingResults = static_cast<int>(commands.size());
}

double maxOf(const std::vector<double>& values)
{
    return values.empty() ? 0.0 : *std::max_element(values.begin(), values.end());
}

double percentile(std::vector<double> values, double p)
{
    if (values.empty())
        return 0.0;
    std::sort(values.begin(), values.end());
    const auto index = static_cast<std::size_t>(p * static_cast<double>(values.size() - 1));
    return values[index];
}

/// Resultado de una inundación: el cliente que inunda (2 000 órdenes/s) y la "UI" (latido y una orden cada 100 ms).
struct FloodOutcome
{
    UiProbe ui;
    int sent = 0;
    int ok = 0;
    int rejected = 0;
    int unanswered = 0;
    CommandQueueStats stats;
    double drainMs = 0.0; ///< del fin de la inundación a cola vacía
};

FloodOutcome flood(Fixture& f, std::chrono::milliseconds duration, int perSecond)
{
    FloodOutcome out;
    std::atomic<bool> uiReady{false};
    // WS-065: se une al salir aunque un REQUIRE lance (el cuerpo acaba solo al cumplir su duración).
    test::ScopedTestThread uiThread([&] { runUiProbe(f, out.ui, duration + 500ms, 100ms, uiReady); });
    while (!uiReady)
        std::this_thread::sleep_for(1ms);

    EngineClient flooder;
    REQUIRE(flooder.connect(f.options("flooder")));
    const auto start = Clock::now();
    const auto interval = std::chrono::nanoseconds(1'000'000'000 / perSecond);
    auto next = start;
    std::vector<ServerMessage> received;
    while (Clock::now() - start < duration)
    {
        while (Clock::now() >= next)
        {
            flooder.sendCommand(ParamSet{PluginId{2}, ParamId{1001}, 0.25f});
            ++out.sent;
            next += interval;
        }
        while (auto message = flooder.receive(0ms))
            received.push_back(std::move(*message));
    }
    out.stats = f.server.commandQueueStats();
    const auto floodEnd = Clock::now();
    while (f.server.commandQueueStats().pending > 0 && Clock::now() - floodEnd < 10s)
        std::this_thread::sleep_for(1ms);
    out.drainMs = msBetween(floodEnd, Clock::now());
    for (auto& message :
         drain(flooder, 3s, [&](const std::vector<ServerMessage>& got)
               { return static_cast<int>(resultsIn(got).size() + resultsIn(received).size()) >= out.sent; }))
        received.push_back(std::move(message));
    for (const auto& result : resultsIn(received))
    {
        if (result.ok)
            ++out.ok;
        else if (isQueueFull(result))
            ++out.rejected;
    }
    out.unanswered = out.sent - out.ok - out.rejected;
    uiThread.join();
    return out;
}

void printFlood(const char* label, const FloodOutcome& o)
{
    std::cout << "[ws112] " << label << ": enviadas " << o.sent << ", ok " << o.ok << ", rechazadas " << o.rejected
              << ", sin respuesta " << o.unanswered << "; cola: máximo " << o.stats.peakPending << ", espera máxima "
              << o.stats.maxWaitMs << " ms, vaciado " << static_cast<int>(o.drainMs) << " ms; latido UI: p50 "
              << percentile(o.ui.pongMs, 0.5) << " ms, p99 " << percentile(o.ui.pongMs, 0.99) << " ms, máx "
              << maxOf(o.ui.pongMs) << " ms (" << o.ui.pongMs.size() << " pong); órdenes UI: p99 "
              << percentile(o.ui.resultMs, 0.99) << " ms, máx " << maxOf(o.ui.resultMs) << " ms, rechazadas "
              << o.ui.busyRejections << std::endl;
}
} // namespace

TEST_CASE("ws112 server: commands beyond the per client cap get engine.busy from the network thread",
          "[protocol][ws112][queue]")
{
    Fixture f;
    f.server.setCommandQueueLimitsForTests(8, 100);
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    f.stopPumping(); // main "colgado": nada se despacha

    std::vector<std::uint64_t> ids;
    for (int i = 0; i < 12; ++i)
        ids.push_back(client.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.5f}));

    // Los 4 que sobran se rechazan sin main, con el código existente y el motivo en details.
    const auto early = drain(client, 3s, [](const auto& got) { return resultsIn(got).size() >= 4; });
    const auto rejected = resultsIn(early);
    REQUIRE(rejected.size() == 4);
    for (const auto& result : rejected)
    {
        CHECK(isQueueFull(result));
        const auto details = json::parse(result.error->details);
        CHECK(details.at("scope") == "client");
        CHECK(details.at("limit") == 8);
        CHECK(std::find(ids.begin() + 8, ids.end(), result.requestId) != ids.end()); // los últimos
        CHECK(result.revision == 40);
    }
    auto stats = f.server.commandQueueStats();
    CHECK(stats.pending == 8);
    CHECK(stats.peakPending == 8);
    CHECK(stats.rejectedClient == 4);
    CHECK(stats.rejectedEngine == 0);
    CHECK(f.handler.handled.load() == 0);

    // main vuelve: los 8 admitidos se despachan y la cola queda vacía.
    f.startPumping();
    const auto late = drain(client, 3s, [](const auto& got) { return resultsIn(got).size() >= 8; });
    const auto accepted = resultsIn(late);
    REQUIRE(accepted.size() == 8);
    CHECK(std::all_of(accepted.begin(), accepted.end(), [](const Result& r) { return r.ok; }));
    stats = f.server.commandQueueStats();
    CHECK(stats.pending == 0);
    CHECK(stats.dispatched == 8);

    // Con hueco otra vez, una orden nueva pasa.
    const auto id = client.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.5f});
    const auto again = client.waitForResult(id);
    REQUIRE(again.has_value());
    CHECK(again->ok);
}

TEST_CASE("ws112 server: the global cap rejects with scope engine", "[protocol][ws112][queue]")
{
    Fixture f;
    f.server.setCommandQueueLimitsForTests(8, 10);
    EngineClient a;
    EngineClient b;
    REQUIRE(a.connect(f.options("a")));
    REQUIRE(b.connect(f.options("b")));
    f.stopPumping();

    for (int i = 0; i < 8; ++i)
        a.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.5f});
    REQUIRE(drain(a, 300ms).empty()); // los 8 caben: nada vuelve todavía
    for (int i = 0; i < 5; ++i)
        b.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.5f});
    const auto rejected = resultsIn(drain(b, 3s, [](const auto& got) { return resultsIn(got).size() >= 3; }));
    REQUIRE(rejected.size() == 3);
    for (const auto& result : rejected)
    {
        REQUIRE(isQueueFull(result));
        CHECK(json::parse(result.error->details).at("scope") == "engine");
    }
    const auto stats = f.server.commandQueueStats();
    CHECK(stats.pending == 10);
    CHECK(stats.rejectedEngine == 3);
    CHECK(stats.rejectedClient == 0);
    f.startPumping();
    CHECK(resultsIn(drain(b, 3s, [](const auto& got) { return resultsIn(got).size() >= 2; })).size() == 2);
}

TEST_CASE("ws112 server: a pending ping is answered before a long backlog of commands", "[protocol][ws112][queue]")
{
    Fixture f;
    f.handler.costPerCommand = 1ms; // 200 órdenes = 200 ms de main
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    f.stopPumping();
    for (int i = 0; i < 200; ++i)
        client.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.5f});
    client.send(ClientMessage{Ping{9}});
    std::this_thread::sleep_for(100ms); // todo en la cola
    f.startPumping();

    const auto got = drain(client, 5s, [](const auto& messages) { return resultsIn(messages).size() >= 200; });
    std::size_t pongAt = got.size();
    std::size_t resultsBefore = 0;
    for (std::size_t i = 0; i < got.size(); ++i)
    {
        if (std::holds_alternative<Pong>(got[i]))
        {
            pongAt = i;
            break;
        }
        if (std::holds_alternative<Result>(got[i]))
            ++resultsBefore;
    }
    REQUIRE(pongAt < got.size());
    CHECK(std::get<Pong>(got[pongAt]).seq == 9);
    CHECK_FALSE(std::get<Pong>(got[pongAt]).busy);
    CHECK(resultsBefore == 0); // el ping sale antes que la primera orden de la cola
    CHECK(resultsIn(got).size() == 200);
}

TEST_CASE("ws112 server: a flood of 2000 commands per second keeps the heartbeat and other clients alive",
          "[protocol][ws112][queue][flood]")
{
    Fixture f;
    f.handler.costPerCommand = 1ms; // main despacha como mucho ~1 000 órdenes/s: la inundación llena la cola
    const auto o = flood(f, 3s, 2000);
    printFlood("inundación 2 000/s con tope (main a 1 ms por orden)", o);

    CHECK(o.rejected > 0);    // el cliente que inunda recibe engine.busy...
    CHECK(o.unanswered == 0); // ...y todas sus órdenes tienen respuesta
    CHECK(o.stats.peakPending <= kMaxPendingCommands);
    CHECK(o.stats.rejectedEngine == 0); // el tope por cliente salta antes que el global
    CHECK(o.ui.busyRejections == 0);    // la UI no pierde órdenes
    CHECK(o.ui.missingResults == 0);
    REQUIRE(o.ui.pongMs.size() >= 8);
    CHECK(maxOf(o.ui.pongMs) < 300.0); // el latido sigue (el cliente lo da por perdido a los 999 ms)
    // La orden de la UI espera, como mucho, el tope de la cola del otro cliente (256 x 1 ms) y algo de margen.
    CHECK(maxOf(o.ui.resultMs) < 800.0);
    CHECK(o.drainMs < 2000.0);
    CHECK(f.server.commandQueueStats().pending == 0);
}

TEST_CASE("ws112 measure: flood before and after the cap", "[.][ws112-measure]")
{
    {
        Fixture f;
        f.handler.costPerCommand = 1ms;
        // Como antes de WS-112: sin tope y sin presupuesto (todo lo recibido se despacha en el mismo pump).
        f.server.setCommandQueueLimitsForTests(std::numeric_limits<std::size_t>::max() / 4,
                                               std::numeric_limits<std::size_t>::max() / 4);
        f.server.setPumpBudgetForTests(std::chrono::hours(1));
        printFlood("ANTES (sin tope ni presupuesto)", flood(f, 3s, 2000));
    }
    {
        Fixture f;
        f.handler.costPerCommand = 1ms;
        printFlood("DESPUÉS (tope 256/1024, presupuesto 20 ms)", flood(f, 3s, 2000));
    }
}

TEST_CASE("ws112 server: while main is busy loading the network thread answers pings", "[protocol][ws112][busy]")
{
    Fixture f;
    f.handler.blockFor = 1500ms;
    f.handler.revision = 55;
    EngineClient client;
    REQUIRE(client.connect(f.options()));

    std::vector<PongSeen> pongs;
    std::uint64_t seq = 0;
    std::optional<Result> loaded;
    const auto loadId = client.sendCommand(ParamSet{PluginId{kBusyNode}, ParamId{1}, 0.5f}); // "carga en frío"
    auto nextPing = Clock::now();
    const auto end = Clock::now() + 2500ms;
    while (Clock::now() < end)
    {
        if (Clock::now() >= nextPing)
        {
            client.send(ClientMessage{Ping{++seq}});
            nextPing += std::chrono::milliseconds(kPingIntervalMs);
        }
        if (auto message = client.receive(5ms))
        {
            if (const auto* pong = std::get_if<Pong>(&*message))
                pongs.push_back({Clock::now(), *pong});
            else if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == loadId)
                loaded = *result;
        }
    }
    REQUIRE(loaded.has_value());
    CHECK(loaded->ok);
    REQUIRE(pongs.size() >= 6);
    double worstGap = 0.0;
    for (std::size_t i = 1; i < pongs.size(); ++i)
        worstGap = std::max(worstGap, msBetween(pongs[i - 1].at, pongs[i].at));
    const auto busy = std::count_if(pongs.begin(), pongs.end(), [](const PongSeen& p) { return p.pong.busy; });
    std::cout << "[ws112] carga declarada de 1,5 s: " << pongs.size() << " pong (" << busy
              << " desde red), peor hueco entre pong " << worstGap << " ms" << std::endl;
    CHECK(busy >= 3);
    CHECK(worstGap < 999.0); // el remoto web da el motor por colgado a los 999 ms sin pong
    for (const auto& p : pongs)
        if (p.pong.busy)
        {
            CHECK(p.pong.revision == 55);
            CHECK(p.pong.clockMs >= 1000);
        }
    CHECK(f.server.commandQueueStats().busyPongs == static_cast<std::uint64_t>(busy));
    CHECK_FALSE(pongs.back().pong.busy); // al acabar, vuelve a contestar main
}

TEST_CASE("ws112 server: an undeclared block or one longer than the cap still stops the pongs",
          "[protocol][ws112][busy]")
{
    const auto worstPongGap = [](Fixture& f, std::uint32_t node)
    {
        EngineClient client;
        REQUIRE(client.connect(f.options()));
        std::vector<Clock::time_point> pongs;
        std::uint64_t seq = 0;
        client.sendCommand(ParamSet{PluginId{node}, ParamId{1}, 0.5f});
        auto nextPing = Clock::now();
        const auto end = Clock::now() + 2500ms;
        while (Clock::now() < end)
        {
            if (Clock::now() >= nextPing)
            {
                client.send(ClientMessage{Ping{++seq}});
                nextPing += std::chrono::milliseconds(kPingIntervalMs);
            }
            if (auto message = client.receive(5ms); message && std::holds_alternative<Pong>(*message))
                pongs.push_back(Clock::now());
        }
        double worst = 0.0;
        for (std::size_t i = 1; i < pongs.size(); ++i)
            worst = std::max(worst, msBetween(pongs[i - 1], pongs[i]));
        return worst;
    };
    {
        Fixture f; // sin declarar: como cualquier cuelgue, el latido lo ve
        f.handler.blockFor = 1500ms;
        CHECK(worstPongGap(f, kHangNode) >= 1300.0);
        CHECK(f.server.commandQueueStats().busyPongs == 0);
    }
    {
        Fixture f; // declarado, pero más largo que el tope: a partir del tope deja de contestar
        f.handler.blockFor = 1500ms;
        f.server.setMainBusyPongMaxForTests(400ms);
        CHECK(worstPongGap(f, kBusyNode) >= 900.0);
    }
}

TEST_CASE("ws112 codec: pong carries busy only when it is true", "[protocol][ws112][codec]")
{
    Pong pong{3, 10, 20, 30};
    auto text = serialize(ServerMessage{pong});
    CHECK(json::parse(text).at("data").contains("busy") == false);
    pong.busy = true;
    text = serialize(ServerMessage{pong});
    CHECK(json::parse(text).at("data").at("busy") == true);
    ErrorInfo error;
    const auto parsed = parseServerMessage(text, error);
    REQUIRE(parsed.has_value());
    const auto& back = std::get<Pong>(*parsed);
    CHECK(back.busy);
    CHECK(back.seq == 3);
    CHECK(back.clockMs == 30);
    const auto old = parseServerMessage(R"({"type":"pong","data":{"seq":4,"revision":1,"audioBlocks":0}})", error);
    REQUIRE(old.has_value());
    CHECK_FALSE(std::get<Pong>(*old).busy);
}

TEST_CASE("ws112 diagnostics: the report carries the command queue and the worst audio gaps",
          "[protocol][ws112][diagnostics]")
{
    json state = {{"engine",
                   {{"audio",
                     {{"state", "running"},
                      {"cpuLoad", 0.1},
                      {"overruns", 0},
                      {"callbackGaps", 2},
                      {"maxGapNs", 1'400'000},
                      {"maxCallbackNs", 210'000},
                      {"peakGapNs", 9'870'000},
                      {"peakCallbackNs", 650'000}}}}}};
    DiagnosticsHost host;
    host.appVersion = "0.0.0-test";
    host.recall = {{"recalls", 12}, {"fullRecalls", 1}, {"paramsSent", 1140}, {"paramsSkipped", 12000}};
    host.commandQueue = {{"pending", 0},     {"peakPending", 256},   {"limitPerClient", 256},
                         {"limit", 1024},    {"rejectedClient", 17}, {"rejectedEngine", 0},
                         {"maxWaitMs", 260}, {"dispatched", 5000},   {"busyPongs", 4}};
    const auto report = buildDiagnosticsReport(state, host, false);
    CHECK(report.at("performance").at("maxGapNs") == 1'400'000);
    CHECK(report.at("performance").at("maxCallbackNs") == 210'000);
    CHECK(report.at("performance").at("peakGapNs") == 9'870'000);
    CHECK(report.at("performance").at("peakCallbackNs") == 650'000);
    CHECK(report.at("network").at("commandQueue").at("rejectedClient") == 17);
    CHECK(report.at("performance").at("recall").at("paramsSkipped") == 12000);
    const auto markdown = renderDiagnosticsMarkdown(report);
    CHECK(markdown.find("9.870 ms") != std::string::npos);
    CHECK(markdown.find("1.400 ms") != std::string::npos);
    CHECK(markdown.find("Cola de órdenes") != std::string::npos);
    CHECK(markdown.find("Rechazadas por el tope de un cliente | 17") != std::string::npos);
    CHECK(markdown.find("Recalls (completos por otro en vuelo) | 12 (1)") != std::string::npos);
    CHECK(markdown.find("1140 / 12000") != std::string::npos);

    // Sin servidor ni audio: los campos quedan a null y el informe no falla.
    const auto bare = buildDiagnosticsReport(json::object(), DiagnosticsHost{}, false);
    CHECK(bare.at("network").at("commandQueue").is_null());
    CHECK(bare.at("performance").at("maxGapNs").is_null());
    CHECK(bare.at("performance").at("recall").is_null());
    CHECK(renderDiagnosticsMarkdown(bare).find("Cola de órdenes") == std::string::npos);
}
