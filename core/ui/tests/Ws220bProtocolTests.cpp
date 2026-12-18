// WS-220 (b): «Escuchar sin plugin» vista desde la fuente del protocolo (ProtocolRackSource) y la proyección del
// estado, sobre un servidor de mentira que graba las órdenes `plugin.listenBypass` y `plugin.bypass`: la clave
// `listenBypass` del documento (con y sin ella, encendida por otro cliente), la orden al pulsar, que repetir `true` es
// la renovación (la manda el temporizador de la pantalla de plugin; aquí se repite a mano), una sola suelta, que un
// motor sin la clave o que contesta «orden desconocida» devuelve Unsupported (la pantalla usa entonces `plugin.bypass`)
// sin mandar nada, y que sin conexión o con un plugin inexistente no se manda nada. Sin ventanas, dispositivos ni
// entrada simulada. Nombres de TEST_CASE en ASCII; etiqueta [ws220b].

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "backlinedsp/ui/rack/StateProjection.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <mutex>
#include <random>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
constexpr const char* kToken = "tok-ws220b-0123456789";

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

/// pl1 con la clave apagada, pl2 con ella encendida (otro cliente), pl3 como un motor anterior (sin la clave).
constexpr const char* kState = R"({"channelOrder":["ch1"],
    "channels":{"ch1":{"name":"A","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,
                       "chain":["pl1","pl2","pl3"]}},
    "plugins":{"pl1":{"label":"EQ","bypass":false,"missing":false,"listenBypass":false},
               "pl2":{"label":"Comp","bypass":false,"missing":false,"listenBypass":true},
               "pl3":{"label":"Sat","bypass":false,"missing":false}},
    "snapshotOrder":[],"snapshots":{},"activeSnapshot":null,
    "engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":false},
    "session":{"name":"Escucha"}})";

class ListenHandler : public CommandHandler
{
public:
    std::variant<Welcome, ErrorInfo> onHello(const ClientInfo&, const Hello&) override
    {
        Welcome welcome;
        welcome.engineVersion = "test";
        welcome.product = "Fake";
        welcome.instanceId = "fake";
        welcome.limits = kReferenceLimits;
        return welcome;
    }
    Pong makePong(std::uint64_t seq) override
    {
        return Pong{seq, 1, 0};
    }
    StateFull makeStateFull() override
    {
        return StateFull{1, kState};
    }
    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        result.revision = 1;
        if (const auto* listen = std::get_if<PluginListenBypass>(&envelope.command))
        {
            std::lock_guard lock(mutex);
            orders.push_back(*listen);
            if (unknown) // un motor anterior contesta «orden desconocida»
            {
                result.ok = false;
                result.error = ErrorInfo{ErrorCode::ProtocolUnknownType, "Tipo de orden desconocido", {}};
            }
            else if (listen->on)
                result.data = R"({"leaseMs":2000})";
        }
        if (const auto* bypass = std::get_if<PluginBypass>(&envelope.command))
        {
            std::lock_guard lock(mutex);
            bypasses.push_back(*bypass);
        }
        if (std::holds_alternative<AudioListDevices>(envelope.command))
            result.data = R"({"backends":[]})";
        reply(std::move(result));
    }
    void onDisconnected(const ClientInfo&, bool) override
    {
    }
    int count(bool on)
    {
        std::lock_guard lock(mutex);
        int n = 0;
        for (const auto& o : orders)
            n += o.on == on ? 1 : 0;
        return n;
    }
    int bypassCount()
    {
        std::lock_guard lock(mutex);
        return static_cast<int>(bypasses.size());
    }
    std::atomic<bool> unknown{false};

private:
    std::mutex mutex;
    std::vector<PluginListenBypass> orders;
    std::vector<PluginBypass> bypasses;
};

struct Rig
{
    Rig()
    {
        ServerConfig config;
        config.firstPort = nextPort();
        config.lastPort = static_cast<std::uint16_t>(config.firstPort + 4);
        config.localToken = kToken;
        config.instanceId = "fake";
        config.engineVersion = "test";
        started = server.start(config, handler);
        REQUIRE(started.ok);
        pumper = std::make_unique<PumpThread>([this] { server.pump(); });
        source.connect("127.0.0.1", started.port, kToken);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    }
    ~Rig()
    {
        source.disconnect();
        pumper.reset();
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 6000ms)
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline)
        {
            clock += 0.01;
            source.update(clock);
            if (done())
                return true;
            std::this_thread::sleep_for(2ms);
        }
        return false;
    }
    void run(std::chrono::milliseconds span)
    {
        waitFor([] { return false; }, span);
    }
    /// Centinela: una pulsación y una suelta válidas sobre pl1. Las órdenes viajan por una sola conexión y en orden,
    /// así que cuando el servidor ve la suelta del centinela, cualquier orden mandada antes ya habría llegado: sirve
    /// para afirmar que algo NO se mandó sin dormir un tiempo fijo. Cuenta como UNA pulsación y UNA suelta más.
    void sentinel()
    {
        const int falsesBefore = handler.count(false);
        REQUIRE(waitFor([&] { return source.setPluginListen(PluginId{1}, true) == CommandResult::Ok; }));
        REQUIRE(source.setPluginListen(PluginId{1}, false) == CommandResult::Ok);
        REQUIRE(waitFor([&] { return handler.count(false) == falsesBefore + 1; }));
    }
    const SlotView& slot(std::uint32_t id) const
    {
        for (const auto& c : source.state().channels)
            for (const auto& s : c.slots)
                if (s.id.value == id)
                    return s;
        FAIL("plugin inexistente");
        return source.state().channels.front().slots.front();
    }

    ListenHandler handler;
    ProtocolServerImpl server;
    ServerStartResult started;
    std::unique_ptr<PumpThread> pumper;
    ProtocolRackSource source;
    double clock = 0.0;
};
} // namespace

TEST_CASE("ws220b projection: the listenBypass key is known only when the document carries it", "[ws220b][projection]")
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{1, kState}));
    const auto rack = projectRackState(mirror.project(kReferenceLimits), {});
    REQUIRE(rack.channels.size() == 1);
    REQUIRE(rack.channels[0].slots.size() == 3);
    const auto& slots = rack.channels[0].slots;
    CHECK(slots[0].listenBypassKnown);
    CHECK_FALSE(slots[0].listenBypass);
    CHECK(slots[1].listenBypassKnown);
    CHECK(slots[1].listenBypass);            // lo mantiene otro cliente
    CHECK_FALSE(slots[2].listenBypassKnown); // un motor anterior: sin clave
    CHECK_FALSE(slots[2].listenBypass);
    for (const auto& s : slots)
        CHECK_FALSE(s.bypass); // el bypass guardado es otra cosa
}

TEST_CASE("ws220b source: pressing sends one order, repeating true renews it and releasing sends one false",
          "[ws220b][source]")
{
    Rig r;
    REQUIRE(r.slot(1).listenBypassKnown);
    CHECK(r.source.setPluginListen(PluginId{1}, true) == CommandResult::Ok);
    CHECK(r.source.pluginListenRenewals() == 0);
    for (int i = 0; i < 3; ++i) // lo que hace el temporizador de la pantalla cada 500 ms
        CHECK(r.source.setPluginListen(PluginId{1}, true) == CommandResult::Ok);
    CHECK(r.source.pluginListenRenewals() == 3);
    REQUIRE(r.waitFor([&] { return r.handler.count(true) == 4; }));
    CHECK(r.handler.count(false) == 0);
    CHECK(r.source.setPluginListen(PluginId{1}, false) == CommandResult::Ok);
    CHECK(r.source.setPluginListen(PluginId{1}, false) == CommandResult::NoChange); // una sola suelta
    REQUIRE(r.waitFor([&] { return r.handler.count(false) == 1; }));
    r.sentinel();                        // si hubiera salido alguna orden de más, habría llegado antes que el centinela
    CHECK(r.handler.count(false) == 2);  // la suelta + la del centinela
    CHECK(r.handler.count(true) == 5);   // las 4 + la del centinela
    CHECK(r.handler.bypassCount() == 0); // nunca `plugin.bypass`
}

TEST_CASE("ws220b source: a plugin without the key or a missing one sends nothing", "[ws220b][source]")
{
    Rig r;
    CHECK(r.source.setPluginListen(PluginId{3}, true) == CommandResult::Unsupported); // motor anterior
    CHECK(r.source.setPluginListen(PluginId{9}, true) == CommandResult::NotFound);
    CHECK(r.source.setPluginListen(PluginId{1}, false) == CommandResult::NoChange); // soltar sin retener
    r.sentinel();
    CHECK(r.handler.count(true) == 1); // sólo la del centinela
    CHECK(r.handler.count(false) == 1);
    CHECK(r.slot(2).listenBypass); // la de otro cliente se ve encendida
}

namespace
{
/// Pulsa repetidamente hasta que la fuente da el veredicto «orden desconocida» (Unsupported). Devuelve cuántas órdenes
/// aceptó (Ok) y espera, sin dormir un tiempo fijo, a hechos observables: que TODAS lleguen al servidor y que TODAS
/// sus respuestas de error vuelvan a la fuente (el recuento sale del escuchador de resultados).
int pressUntilUnknownAndDrain(Rig& r)
{
    int outcomes = 0;
    r.source.setOutcomeListener(
        [&](const CommandOutcome& o)
        {
            if (o.type == "plugin.listenBypass")
                ++outcomes;
        });
    int accepted = 0;
    REQUIRE(r.waitFor(
        [&]
        {
            const auto result = r.source.setPluginListen(PluginId{1}, true);
            accepted += result == CommandResult::Ok ? 1 : 0;
            return result == CommandResult::Unsupported;
        }));
    REQUIRE(accepted >= 1);
    REQUIRE(r.waitFor([&] { return r.handler.count(true) == accepted; }));
    REQUIRE(r.waitFor([&] { return outcomes == accepted; }));
    r.source.setOutcomeListener({});
    return accepted;
}
} // namespace

TEST_CASE("ws220b source: an engine answering unknown order makes later presses unsupported", "[ws220b][source]")
{
    Rig r;
    r.handler.unknown = true;
    const int accepted = pressUntilUnknownAndDrain(r);
    // ya no se manda nada: cada intento devuelve Unsupported en el acto y el servidor no ve ninguna orden más
    for (int i = 0; i < 5; ++i)
        CHECK(r.source.setPluginListen(PluginId{1}, true) == CommandResult::Unsupported);
    CHECK(r.source.setPluginListen(PluginId{1}, false) == CommandResult::Unsupported);
    CHECK(r.handler.count(true) == accepted);
    CHECK(r.handler.count(false) == 0);
}

TEST_CASE("ws220b source: without a connection nothing is sent", "[ws220b][source]")
{
    Rig r;
    r.source.disconnect();
    // `disconnect()` espera al hilo de red: al volver ya no hay conexión por la que mandar nada
    CHECK(r.source.setPluginListen(PluginId{1}, true) != CommandResult::Ok);
    // al volver la conexión, el centinela llega y es lo único que el servidor ha visto
    r.source.connect("127.0.0.1", r.started.port, kToken);
    REQUIRE(
        r.waitFor([&] { return r.source.hasState() && r.source.state().connection == ConnectionStatus::Connected; }));
    r.sentinel();
    CHECK(r.handler.count(true) == 1);
    CHECK(r.handler.count(false) == 1);
}

TEST_CASE("ws220b source: a new connection forgets the unknown-order verdict", "[ws220b][source]")
{
    Rig r;
    r.handler.unknown = true;
    pressUntilUnknownAndDrain(
        r); // todas las respuestas del motor «viejo» ya llegaron: ninguna se mezcla con la nueva conexión
    // otra conexión (podría ser otro motor, ahora sí compatible): vuelve a probarse
    r.handler.unknown = false;
    r.source.disconnect();
    r.source.connect("127.0.0.1", r.started.port, kToken);
    REQUIRE(
        r.waitFor([&] { return r.source.hasState() && r.source.state().connection == ConnectionStatus::Connected; }));
    const int before = r.handler.count(true);
    REQUIRE(r.waitFor([&] { return r.source.setPluginListen(PluginId{1}, true) == CommandResult::Ok; }));
    REQUIRE(r.waitFor([&] { return r.handler.count(true) > before; }));
    CHECK(r.source.setPluginListen(PluginId{1}, false) == CommandResult::Ok);
}

TEST_CASE("ws220b projection: the chain node is painted as bypass while the document says it is listened",
          "[ws220b][projection]")
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{1, kState}));
    const auto projected = mirror.project(kReferenceLimits);
    const auto st = projectChainState(projected, ChannelId{1});
    REQUIRE(st.valid);
    int seen = 0;
    for (const auto& n : st.nodes)
        if (n.kind == ChainNodeKind::Plugin)
        {
            ++seen;
            CHECK_FALSE(n.bypass);
            CHECK(n.shownBypass() == (n.plugin.value == 2)); // sólo pl2 lo escucha otro cliente
        }
    CHECK(seen == 3);
}
