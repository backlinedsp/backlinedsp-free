// WS-260 (e5): la interfaz habla con los módulos del motor (ADR-0015 I2). `IRackSource::engineModules()` (lo que dice
// `welcome.modules` y `modules.<id>` del documento) y `sendExtensionCommand` (órdenes `<módulo>.<orden>` con respuesta
// única en update()), sobre un servidor de mentira que anota las órdenes de módulo, y una `ExtensionView` en un Rack
// sin shell que recibe `RackChange::modules` y lee el estado por `ExtensionContext`. La demostración (`ws260e5 demo`)
// lanza el ejecutable de prueba `backlinedsp-ws260-module-host` (motor sin audio con el módulo `test.probe`) como
// proceso hijo, con timeout, datos en build/tmp-ws-260/e5/ y puerto 29965. Sin ventanas de escritorio, dispositivos de
// audio ni entrada simulada. Nombres de TEST_CASE sólo ASCII; etiqueta [ws260e5].

#include "ExtTestSupport.h"
#include "OutcomeSupport.h"
#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/extension/ExtensionRegistry.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "backlinedsp/ui/rack/StateProjection.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <optional>
#include <random>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
constexpr const char* kToken = "tok-ws260e5-0123456789";

struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

constexpr const char* kStateWithModules = R"({"channelOrder":["ch1"],
    "channels":{"ch1":{"name":"A","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,"chain":[]}},
    "plugins":{},"snapshotOrder":[],"snapshots":{},"activeSnapshot":null,
    "engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":false},
    "session":{"name":"Modulos"},
    "modules":{"test.probe":{"counter":1,"started":true}}})";

constexpr const char* kStateWithoutModules = R"({"channelOrder":["ch1"],
    "channels":{"ch1":{"name":"A","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,"chain":[]}},
    "plugins":{},"snapshotOrder":[],"snapshots":{},"activeSnapshot":null,
    "engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":false},
    "session":{"name":"Sin modulos"}})";

/// El servidor de mentira: un módulo `test.probe` que atiende `echo`, `fail`, `core`, `hold` (no contesta) y `publish`
/// (cambia `modules.test.probe` con un delta, como haría un módulo real desde main). Cualquier otra orden sale bien.
class ProbeHandler : public CommandHandler
{
public:
    explicit ProbeHandler(bool withModules) : withModules_(withModules)
    {
    }

    std::variant<Welcome, ErrorInfo> onHello(const ClientInfo&, const Hello&) override
    {
        Welcome welcome;
        welcome.engineVersion = "test";
        welcome.product = "Fake";
        welcome.instanceId = withModules_ ? "fake-with" : "fake-without";
        welcome.limits = kReferenceLimits;
        if (withModules_)
            welcome.modules = {"test.probe"};
        return welcome;
    }
    Pong makePong(std::uint64_t seq) override
    {
        return Pong{seq, 1, 0};
    }
    StateFull makeStateFull() override
    {
        return StateFull{1, withModules_ ? kStateWithModules : kStateWithoutModules};
    }
    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        result.revision = revision_;
        if (std::holds_alternative<AudioListDevices>(envelope.command))
            result.data = R"({"backends":[]})";
        if (const auto* ext = std::get_if<ExtensionCommand>(&envelope.command))
        {
            {
                std::lock_guard lock(mutex);
                received.push_back(*ext);
            }
            if (ext->name == "test.probe.echo")
                result.data = ext->data;
            else if (ext->name == "test.probe.fail")
            {
                result.ok = false;
                result.error =
                    ErrorInfo{ErrorCode::Internal, "La orden de prueba falla a proposito", {}, "test.probe.failed"};
            }
            else if (ext->name == "test.probe.core")
            {
                result.ok = false;
                result.error = ErrorInfo{ErrorCode::ProtocolUnknownType, "Tipo de orden desconocido", {}, {}};
            }
            else if (ext->name == "test.probe.hold")
            {
                std::lock_guard lock(mutex);
                held.push_back(std::move(reply)); // no contesta: la orden queda en vuelo
                return;
            }
            else if (ext->name == "test.probe.publish")
            {
                Delta delta;
                delta.revision = ++revision_;
                delta.ops.push_back(DeltaOp{DeltaOpKind::Replace, "/modules/test.probe", ext->data});
                if (server != nullptr)
                    server->broadcast(delta);
                result.revision = revision_;
                result.data = R"({"published":true})";
            }
        }
        else if (coreFailsWithModuleCode && std::holds_alternative<ChannelSet>(envelope.command))
        {
            result.ok = false; // una orden de core cuyo error trae un código de módulo (camino genérico)
            result.error = ErrorInfo{ErrorCode::Internal, "Falla de prueba", {}, "test.probe.failed"};
        }
        reply(std::move(result));
    }
    void onDisconnected(const ClientInfo&, bool) override
    {
    }

    std::atomic<bool> coreFailsWithModuleCode{false};

    std::size_t receivedCount()
    {
        std::lock_guard lock(mutex);
        return received.size();
    }
    std::size_t heldCount()
    {
        std::lock_guard lock(mutex);
        return held.size();
    }
    ExtensionCommand receivedAt(std::size_t index)
    {
        std::lock_guard lock(mutex);
        return received.at(index);
    }

    ProtocolServer* server = nullptr;

private:
    bool withModules_;
    std::uint64_t revision_ = 1;
    std::mutex mutex;
    std::vector<ExtensionCommand> received;
    std::vector<ReplyFn> held;
};

/// Un motor de mentira: servidor + hilo de pump.
struct FakeEngine
{
    explicit FakeEngine(bool withModules) : handler(withModules)
    {
        ServerConfig config;
        config.firstPort = nextPort();
        config.lastPort = static_cast<std::uint16_t>(config.firstPort + 4);
        config.localToken = kToken;
        config.instanceId = "fake";
        config.engineVersion = "test";
        config.extensionPrefixes = withModules ? std::vector<std::string>{"test.probe."} : std::vector<std::string>{};
        handler.server = &server;
        started = server.start(config, handler);
        REQUIRE(started.ok);
        pumper = std::make_unique<PumpThread>([this] { server.pump(); });
    }
    ~FakeEngine()
    {
        pumper.reset();
        server.stop();
    }
    ProbeHandler handler;
    ProtocolServerImpl server;
    ServerStartResult started;
    std::unique_ptr<PumpThread> pumper;
};

/// Lo que dejan las respuestas de las órdenes de módulo.
struct Replies
{
    int calls = 0;
    ExtensionReply last;
    std::thread::id thread;
    std::function<void(const ExtensionReply&)> callback()
    {
        return [this](const ExtensionReply& reply)
        {
            ++calls;
            last = reply;
            thread = std::this_thread::get_id();
        };
    }
};

struct Rig
{
    explicit Rig(bool withModules = true, bool captureChanges = true) : engine(withModules)
    {
        if (captureChanges)
            source.setListener([this](const RackChange& change) { changes.push_back(change); });
        source.setOutcomeListener([this](const CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.connect("127.0.0.1", engine.started.port, kToken);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    }
    ~Rig()
    {
        source.disconnect();
        engine.pumper.reset();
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
    int modulesChanges() const
    {
        int n = 0;
        for (const auto& c : changes)
            n += c.modules ? 1 : 0;
        return n;
    }

    FakeEngine engine;
    ProtocolRackSource source;
    std::vector<RackChange> changes;
    std::vector<CommandOutcome> outcomes;
    double clock = 0.0;
};
} // namespace

TEST_CASE("ws260e5 projection: modules.<id> is projected and a delta on /modules is irrelevant to the Rack",
          "[ws260e5][projection]")
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{1, kStateWithModules}));
    const auto projected = mirror.project(kReferenceLimits);
    REQUIRE(projected.modules.size() == 1);
    CHECK(json::parse(projected.modules.at("test.probe")) == json{{"counter", 1}, {"started", true}});

    Delta delta;
    delta.revision = 2;
    delta.ops.push_back(DeltaOp{DeltaOpKind::Replace, "/modules/test.probe/counter", "2"});
    const auto applied = mirror.applyDelta(delta);
    CHECK(applied.kind == DeltaApplied::Kind::Applied);
    CHECK(applied.modules);
    CHECK_FALSE(applied.relevant); // el Rack no cambia
    CHECK_FALSE(applied.details);
    CHECK_FALSE(applied.scanner);
    CHECK_FALSE(applied.control);
    CHECK(json::parse(mirror.project(kReferenceLimits).modules.at("test.probe")) ==
          json{{"counter", 2}, {"started", true}});

    Delta other; // un delta de otra cosa no marca `modules`
    other.revision = 3;
    other.ops.push_back(DeltaOp{DeltaOpKind::Replace, "/channels/ch1/mute", "true"});
    const auto applied2 = mirror.applyDelta(other);
    CHECK_FALSE(applied2.modules);
    CHECK(applied2.relevant);

    StateMirror without; // sin la clave (la Free o un motor anterior): vacío
    REQUIRE(without.applyFull(StateFull{1, kStateWithoutModules}));
    CHECK(without.project(kReferenceLimits).modules.empty());
}

TEST_CASE("ws260e5 modules: welcome and state reach engineModules and a delta marks no Rack field",
          "[ws260e5][modules]")
{
    Rig r;
    CHECK(r.source.engineModules().active == std::vector<std::string>{"test.probe"});
    REQUIRE(r.source.engineModules().state.count("test.probe") == 1);
    CHECK(json::parse(r.source.engineModules().state.at("test.probe")) == json{{"counter", 1}, {"started", true}});
    CHECK(r.modulesChanges() >= 1); // la conexión nueva ya avisó
    r.changes.clear();

    Replies replies;
    REQUIRE(r.source.sendExtensionCommand("test.probe.publish", R"({"counter":2,"started":true})",
                                          replies.callback()) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return replies.calls == 1 && r.modulesChanges() >= 1; }));
    CHECK(json::parse(r.source.engineModules().state.at("test.probe")) == json{{"counter", 2}, {"started", true}});
    for (const auto& change : r.changes)
        if (change.modules)
        {
            CHECK_FALSE(change.top);
            CHECK(change.channels.empty());
            CHECK_FALSE(change.snapshots);
            CHECK(change.chains.empty());
            CHECK(change.plugins.empty());
            CHECK_FALSE(change.io);
            CHECK_FALSE(change.control);
            CHECK_FALSE(change.usage);
            CHECK_FALSE(change.session);
        }
}

TEST_CASE("ws260e5 send: the order reaches the engine with its data and the reply arrives once", "[ws260e5][send]")
{
    Rig r;
    Replies echo;
    REQUIRE(r.source.sendExtensionCommand("test.probe.echo", R"({"x":1})", echo.callback()) == CommandResult::Ok);
    CHECK(echo.calls == 0); // la respuesta sólo sale en update()
    REQUIRE(r.waitFor([&] { return echo.calls == 1; }));
    r.run(150ms); // si saliera otra vez, se vería aquí
    CHECK(echo.calls == 1);
    CHECK(echo.last.ok);
    CHECK(echo.last.errorCode.empty());
    CHECK(json::parse(echo.last.data) == json{{"x", 1}});
    REQUIRE(r.engine.handler.receivedCount() == 1);
    CHECK(r.engine.handler.receivedAt(0).name == "test.probe.echo");
    CHECK(r.engine.handler.receivedAt(0).data == R"({"x":1})");

    Replies spaced; // los datos viajan compactos; vacío = {}
    REQUIRE(r.source.sendExtensionCommand("test.probe.echo", R"({ "a" : [1, 2] })", spaced.callback()) ==
            CommandResult::Ok);
    Replies empty;
    REQUIRE(r.source.sendExtensionCommand("test.probe.echo", "", empty.callback()) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return spaced.calls == 1 && empty.calls == 1; }));
    CHECK(r.engine.handler.receivedAt(1).data == R"({"a":[1,2]})");
    CHECK(r.engine.handler.receivedAt(2).data == "{}");

    Replies fail; // un error de módulo: su código, no el de core
    REQUIRE(r.source.sendExtensionCommand("test.probe.fail", "{}", fail.callback()) == CommandResult::Ok);
    Replies core; // un error de core: el de core
    REQUIRE(r.source.sendExtensionCommand("test.probe.core", "{}", core.callback()) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return fail.calls == 1 && core.calls == 1; }));
    r.run(100ms);
    CHECK(fail.calls == 1);
    CHECK_FALSE(fail.last.ok);
    CHECK(fail.last.errorCode == "test.probe.failed");
    CHECK(fail.last.message == "La orden de prueba falla a proposito");
    CHECK_FALSE(core.last.ok);
    CHECK(core.last.errorCode == "protocol.unknownType");
}

TEST_CASE("ws260e5 send: a module reply never goes through the generic outcome path", "[ws260e5][send]")
{
    Rig r;
    Replies fail;
    REQUIRE(r.source.sendExtensionCommand("test.probe.fail", "{}", fail.callback()) == CommandResult::Ok);
    REQUIRE(r.source.setMute(ChannelId{1}, true) == CommandResult::Ok); // una orden de core, para comparar
    REQUIRE(r.waitFor([&] { return fail.calls == 1 && !r.outcomes.empty(); }));
    r.run(150ms);
    REQUIRE(r.outcomes.size() == 1); // sólo la de core: ningún aviso de error genérico por la orden del módulo
    CHECK(r.outcomes[0].type == "channel.set");
    CHECK(r.outcomes[0].ticket == 0);
}

TEST_CASE("ws260e5 send: the reply is delivered from update() on the calling thread, not from the network thread",
          "[ws260e5][send]")
{
    Rig r;
    Replies echo;
    REQUIRE(r.source.sendExtensionCommand("test.probe.echo", "{}", echo.callback()) == CommandResult::Ok);
    // El servidor ya contestó pero nadie llamó a update(): la respuesta no se ha entregado.
    const auto deadline = std::chrono::steady_clock::now() + 6000ms;
    while (r.engine.handler.receivedCount() < 1 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(2ms);
    REQUIRE(r.engine.handler.receivedCount() == 1);
    std::this_thread::sleep_for(150ms);
    CHECK(echo.calls == 0);
    REQUIRE(r.waitFor([&] { return echo.calls == 1; }));
    CHECK(echo.thread == std::this_thread::get_id());
}

TEST_CASE("ws260e5 send: nothing is sent and the callback never runs for the rejected cases", "[ws260e5][send]")
{
    Replies replies;
    {
        ProtocolRackSource lonely; // sin conexión
        CHECK(lonely.sendExtensionCommand("test.probe.echo", "{}", replies.callback()) == CommandResult::Invalid);
    }
    {
        Rig none(false); // un motor sin módulos, como la Free
        CHECK(none.source.engineModules().active.empty());
        CHECK(none.source.sendExtensionCommand("test.probe.echo", "{}", replies.callback()) ==
              CommandResult::Unsupported);
        none.run(100ms);
        CHECK(none.engine.handler.receivedCount() == 0);
    }
    Rig r;
    auto send = [&](std::string type, std::string data)
    { return r.source.sendExtensionCommand(std::move(type), std::move(data), replies.callback()); };
    CHECK(send("echo", "{}") == CommandResult::Invalid);             // tipo mal formado
    CHECK(send("test.probe", "{}") == CommandResult::Invalid);       // sin orden
    CHECK(send("Test.probe.echo", "{}") == CommandResult::Invalid);  // mayúscula inicial
    CHECK(send("test.probe.ec ho", "{}") == CommandResult::Invalid); // carácter no válido
    CHECK(send("test.probe.echo.", "{}") == CommandResult::Invalid);
    CHECK(send("test.probe.echo", "[1]") == CommandResult::Invalid); // los datos no son un objeto
    CHECK(send("test.probe.echo", "\"x\"") == CommandResult::Invalid);
    CHECK(send("test.probe.echo", "12") == CommandResult::Invalid);
    CHECK(send("test.probe.echo", "{no es json") == CommandResult::Invalid);
    CHECK(send("other.mod.echo", "{}") == CommandResult::Unsupported);   // módulo no activo
    CHECK(send("test.probex.echo", "{}") == CommandResult::Unsupported); // el prefijo es el módulo entero
    CHECK(send("test.pro.echo", "{}") == CommandResult::Unsupported);
    // Centinela: las órdenes viajan por una sola conexión y en orden; cuando llega la suya, nada más salió antes.
    Replies sentinel;
    REQUIRE(r.source.sendExtensionCommand("test.probe.echo", "{}", sentinel.callback()) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return sentinel.calls == 1; }));
    CHECK(r.engine.handler.receivedCount() == 1);
    CHECK(replies.calls == 0);
}

TEST_CASE("ws260e5 lost: a dropped connection with the order in flight answers connection.lost once", "[ws260e5][lost]")
{
    Rig r;
    Replies held;
    REQUIRE(r.source.sendExtensionCommand("test.probe.hold", "{}", held.callback()) == CommandResult::Ok);
    const auto deadline = std::chrono::steady_clock::now() + 6000ms;
    while (r.engine.handler.heldCount() < 1 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(2ms);
    REQUIRE(r.engine.handler.heldCount() == 1);
    REQUIRE(r.source.engineModules().active.size() == 1);
    r.changes.clear();

    FakeEngine without(false); // el siguiente motor no trae módulos
    r.source.connect("127.0.0.1", without.started.port, kToken);
    REQUIRE(r.waitFor([&] { return held.calls == 1; }));
    r.run(150ms);
    CHECK(held.calls == 1);
    CHECK_FALSE(held.last.ok);
    CHECK(held.last.errorCode == "connection.lost");
    CHECK(held.last.message == "Se perdió la conexión con el motor antes de recibir la respuesta");
    REQUIRE(r.waitFor([&] { return r.source.state().connection == ConnectionStatus::Connected; }));
    REQUIRE(r.waitFor([&] { return r.source.engineModules().active.empty(); }));
    CHECK(r.source.engineModules().state.empty());
    CHECK(r.modulesChanges() >= 1);
    CHECK(r.source.sendExtensionCommand("test.probe.echo", "{}", held.callback()) == CommandResult::Unsupported);
    CHECK(held.calls == 1);
}

TEST_CASE("ws260e5 lost: disconnect() with orders in flight answers each one with connection.lost and then refuses",
          "[ws260e5][lost]")
{
    Rig r;
    Replies a, b;
    REQUIRE(r.source.sendExtensionCommand("test.probe.hold", "{}", a.callback()) == CommandResult::Ok);
    REQUIRE(r.source.sendExtensionCommand("test.probe.echo", "{}", b.callback()) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return b.calls == 1; })); // la segunda contestó; la primera sigue en vuelo
    CHECK(a.calls == 0);
    r.source.disconnect();
    REQUIRE(r.waitFor([&] { return a.calls == 1; }));
    r.run(100ms);
    CHECK(a.calls == 1);
    CHECK(b.calls == 1);
    CHECK(a.last.errorCode == "connection.lost");
    CHECK(r.source.sendExtensionCommand("test.probe.echo", "{}", a.callback()) == CommandResult::Invalid);
}

TEST_CASE("ws260e5 destroy: the pending replies are dropped without being called when the source is destroyed",
          "[ws260e5][lost]")
{
    Replies held;
    {
        Rig r;
        REQUIRE(r.source.sendExtensionCommand("test.probe.hold", "{}", held.callback()) == CommandResult::Ok);
        const auto deadline = std::chrono::steady_clock::now() + 6000ms;
        while (r.engine.handler.heldCount() < 1 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(2ms);
        REQUIRE(r.engine.handler.heldCount() == 1);
    } // la fuente se destruye con la orden en vuelo: el `connection.lost` ya no tiene a quién entregarse
    std::this_thread::sleep_for(100ms);
    CHECK(held.calls == 0);
}

TEST_CASE("ws260e5 modules: a lost connection empties engineModules and says so", "[ws260e5][modules]")
{
    Rig r;
    REQUIRE(r.source.engineModules().active.size() == 1);
    r.changes.clear();
    r.source.disconnect();
    REQUIRE(r.waitFor([&] { return r.source.engineModules().active.empty(); }));
    CHECK(r.source.engineModules().state.empty());
    CHECK(r.modulesChanges() == 1);
    r.run(100ms);
    CHECK(r.modulesChanges() == 1); // una sola vez
    Replies replies;
    CHECK(r.source.sendExtensionCommand("test.probe.echo", "{}", replies.callback()) == CommandResult::Invalid);

    Rig dropped; // y también cuando el motor se cae por su cuenta
    REQUIRE(dropped.source.engineModules().active.size() == 1);
    dropped.changes.clear();
    dropped.engine.pumper.reset();
    dropped.engine.server.stop();
    REQUIRE(dropped.waitFor([&] { return dropped.source.engineModules().active.empty(); }));
    CHECK(dropped.source.engineModules().state.empty());
    CHECK(dropped.modulesChanges() >= 1);
}

TEST_CASE("ws260e5 modules: right after reconnecting, orders never use the previous connection's module list",
          "[ws260e5][modules]")
{
    Rig r;
    REQUIRE(r.source.engineModules().active.size() == 1);
    FakeEngine without(false);
    r.source.connect("127.0.0.1", without.started.port, kToken);
    // Sin ningún update(): esperar a que el hilo de red dé la conexión nueva por viva.
    const auto deadline = std::chrono::steady_clock::now() + 6000ms;
    while (!r.source.isConnected() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(1ms);
    REQUIRE(r.source.isConnected());
    Replies replies;
    CHECK(r.source.sendExtensionCommand("test.probe.echo", "{}", replies.callback()) == CommandResult::Unsupported);
    r.run(100ms);
    CHECK(replies.calls == 0);
    CHECK(without.handler.receivedCount() == 0);
}

TEST_CASE("ws260e5 lost: every order sent right before the connection changes is answered exactly once",
          "[ws260e5][lost]")
{
    Rig r;
    std::vector<Replies> replies(50);
    for (auto& each : replies)
        REQUIRE(r.source.sendExtensionCommand("test.probe.echo", "{}", each.callback()) == CommandResult::Ok);
    FakeEngine without(false);
    r.source.connect("127.0.0.1", without.started.port, kToken); // unas habrán salido y otras seguirán en la salida
    REQUIRE(r.waitFor(
        [&]
        {
            for (const auto& each : replies)
                if (each.calls == 0)
                    return false;
            return true;
        }));
    r.run(200ms);
    for (const auto& each : replies)
        CHECK(each.calls == 1); // la respuesta o `connection.lost`, nunca ninguna ni dos
}

TEST_CASE("ws260e5 send: a full outcome queue never drops the reply of a module order", "[ws260e5][send]")
{
    Rig r;
    std::vector<Replies> replies(300); // más que la cola del buzón (256), sin llamar a update() entretanto
    for (auto& each : replies)
        REQUIRE(r.source.sendExtensionCommand("test.probe.echo", "{}", each.callback()) == CommandResult::Ok);
    std::this_thread::sleep_for(600ms); // el servidor contesta todas; ninguna se ha entregado todavía
    REQUIRE(r.waitFor(
        [&]
        {
            for (const auto& each : replies)
                if (each.calls == 0)
                    return false;
            return true;
        }));
    r.run(100ms);
    int notOnce = 0;
    for (const auto& each : replies)
        notOnce += each.calls == 1 ? 0 : 1;
    CHECK(notOnce == 0);
}

TEST_CASE("ws260e5 send: no callback, a callback that sends another order, and a module code on the generic path",
          "[ws260e5][send]")
{
    Rig r;
    // Sin callback: la orden sale y la respuesta se descarta.
    REQUIRE(r.source.sendExtensionCommand("test.probe.echo", "{}", nullptr) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return r.engine.handler.receivedCount() == 1; }));
    r.run(100ms);

    // Un callback que manda otra orden (reentrada): las dos respuestas llegan, cada una una vez.
    Replies second;
    Replies first;
    bool sentSecond = false;
    REQUIRE(r.source.sendExtensionCommand("test.probe.echo", "{}",
                                          [&](const ExtensionReply& reply)
                                          {
                                              ++first.calls;
                                              first.last = reply;
                                              sentSecond =
                                                  r.source.sendExtensionCommand("test.probe.echo", R"({"n":2})",
                                                                                second.callback()) == CommandResult::Ok;
                                          }) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return first.calls == 1 && second.calls == 1; }));
    r.run(100ms);
    CHECK(sentSecond);
    CHECK(first.calls == 1);
    CHECK(second.calls == 1);
    CHECK(json::parse(second.last.data) == json{{"n", 2}});

    // El código de módulo también llega por el camino genérico (una orden de core que lo trae).
    r.engine.handler.coreFailsWithModuleCode = true;
    REQUIRE(r.source.setMute(ChannelId{1}, true) == CommandResult::Ok);
    // WS-316: la respuesta de SU orden (`channel.set`), no la primera ni la última de la lista.
    const bool answered =
        r.waitFor([&] { return backlinedsp::testing::findOutcome(r.outcomes, "channel.set") != nullptr; });
    CAPTURE(backlinedsp::testing::describeOutcomes(r.outcomes));
    REQUIRE(answered);
    const auto answer = *backlinedsp::testing::findOutcome(r.outcomes, "channel.set");
    CHECK(answer.errorCode == "test.probe.failed");
    CHECK(answer.ticket == 0);
}

TEST_CASE("ws260e5 link: every CommandSending has its CommandFinished and a rejection before sending emits nothing",
          "[ws260e5][send]")
{
    std::vector<LinkEvent> events;
    const auto count = [&](LinkEvent::Kind kind)
    {
        return static_cast<int>(
            std::count_if(events.begin(), events.end(), [&](const LinkEvent& e) { return e.kind == kind; }));
    };
    {
        ProtocolRackSource lonely; // sin conexión: rechazo determinista, sin ningún aviso
        lonely.setLinkObserver([&](const LinkEvent& event) { events.push_back(event); });
        Replies replies;
        CHECK(lonely.sendExtensionCommand("test.probe.echo", "{}", replies.callback()) == CommandResult::Invalid);
        CHECK(lonely.setMute(ChannelId{1}, true) != CommandResult::Ok);
        CHECK(events.empty());
    }
    Rig r;
    r.source.setLinkObserver([&](const LinkEvent& event) { events.push_back(event); });
    Replies echo;
    REQUIRE(r.source.sendExtensionCommand("test.probe.echo", "{}", echo.callback()) == CommandResult::Ok);
    Replies fail;
    REQUIRE(r.source.sendExtensionCommand("test.probe.fail", "{}", fail.callback()) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return echo.calls == 1 && fail.calls == 1; }));
    CHECK(count(LinkEvent::Kind::CommandSending) == 2);
    CHECK(count(LinkEvent::Kind::CommandFinished) == 2); // la respuesta y el error cierran cada par
    // Un rechazo por otro motivo antes de enviar (datos que no son un objeto) tampoco deja un par a medias.
    CHECK(r.source.sendExtensionCommand("test.probe.echo", "[1]", echo.callback()) == CommandResult::Invalid);
    CHECK(count(LinkEvent::Kind::CommandSending) == 2);
}

namespace
{
/// Lo que la vista de prueba ve; vive más que la vista.
struct ViewLog
{
    int changes = 0;
    int moduleChanges = 0;
    ext::ExtensionContext* context = nullptr;
    std::vector<std::string> activeSeen;
    std::map<std::string, std::string, std::less<>> stateSeen;
};

class ProbeView final : public ext::ExtensionView
{
public:
    explicit ProbeView(std::shared_ptr<ViewLog> log) : log_(std::move(log))
    {
        setTitle("Vista de modulos");
    }
    int layoutFor(int) override
    {
        return 60;
    }
    void handleChange(const RackChange& change) override
    {
        ++log_->changes;
        if (!change.modules)
            return;
        ++log_->moduleChanges;
        log_->activeSeen = log_->context->engineModules().active;
        log_->stateSeen = log_->context->engineModules().state;
    }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(colour(tokens().surface3));
    }

private:
    std::shared_ptr<ViewLog> log_;
};

class ProbeExtension final : public ext::UiExtension
{
public:
    explicit ProbeExtension(std::shared_ptr<ViewLog> log) : log_(std::move(log))
    {
    }
    [[nodiscard]] std::string_view id() const noexcept override
    {
        return "ws260e5.view";
    }
    [[nodiscard]] ext::Availability availability() const noexcept override
    {
        return ext::Availability::Available;
    }
    std::vector<ext::CutsTabContribution> cutsTabs() override
    {
        ext::CutsTabContribution tab;
        tab.id = "ws260e5.tab";
        tab.title = "Modulos";
        tab.accessibleName = "Pestana de prueba de modulos";
        tab.helpId = "ws260e5.tab";
        tab.create = [log = log_](ext::ExtensionContext& context) -> std::unique_ptr<ext::ExtensionView>
        {
            log->context = &context;
            return std::make_unique<ProbeView>(log);
        };
        return {std::move(tab)};
    }
    [[nodiscard]] std::vector<help::Entry> helpEntries() const override
    {
        return {{"ws260e5.tab", "Pestana de prueba de modulos."}};
    }

private:
    std::shared_ptr<ViewLog> log_;
};
} // namespace

TEST_CASE("ws260e5 view: an ExtensionView gets RackChange::modules and reads engineModules from its context",
          "[ws260e5][view]")
{
    JuceFixture juce;
    Rig r(true, false); // el RackView toma el oyente de la fuente
    auto log = std::make_shared<ViewLog>();
    RackViewOptions options;
    options.animate = false;
    options.extensions = {std::make_shared<ProbeExtension>(log)};
    RackView rack(r.source, options); // sin shell: el Rack usa su contexto mínimo
    rack.setSize(1366, 768);
    rack.setVisible(true);
    r.run(50ms);

    rack.openCutsPanelOn("ws260e5.tab"); // abre el panel de cortes en la pestaña de la extensión: crea su vista
    REQUIRE(rack.cutsPanel().isOpen());
    REQUIRE(rack.cutsPanel().extensionView("ws260e5.tab") != nullptr);
    REQUIRE(log->context != nullptr);
    CHECK(log->context->engineModules().active == std::vector<std::string>{"test.probe"}); // el contexto lee la fuente
    const int before = log->moduleChanges;

    Replies publish;
    REQUIRE(log->context->sendExtensionCommand("test.probe.publish", R"({"counter":9,"started":true})",
                                               publish.callback()) == CommandResult::Ok); // por el contexto
    REQUIRE(r.waitFor([&] { return publish.calls == 1 && log->moduleChanges > before; }));
    CHECK(log->activeSeen == std::vector<std::string>{"test.probe"});
    REQUIRE(log->stateSeen.count("test.probe") == 1);
    CHECK(json::parse(log->stateSeen.at("test.probe")) == json{{"counter", 9}, {"started", true}});
}

namespace
{
/// Vista que protege su callback con un `SafePointer` (el patrón que pide el contrato de sendExtensionCommand).
class AskingView final : public ext::ExtensionView
{
public:
    explicit AskingView(std::shared_ptr<int> touched) : touched_(std::move(touched))
    {
    }
    int layoutFor(int) override
    {
        return 10;
    }
    void ask(ext::ExtensionContext& context, std::shared_ptr<int> callbackRuns)
    {
        context.sendExtensionCommand(
            "test.probe.echo", "{}",
            [safe = juce::Component::SafePointer<AskingView>(this), callbackRuns](const ExtensionReply&)
            {
                ++*callbackRuns;
                if (safe != nullptr) // la vista ya no existe: no se toca nada de ella
                    safe->onReply();
            });
    }
    void onReply()
    {
        ++*touched_;
    }

private:
    std::shared_ptr<int> touched_;
};
} // namespace

TEST_CASE("ws260e5 view destroyed: the reply of a destroyed view reaches a protected callback and touches nothing",
          "[ws260e5][view]")
{
    JuceFixture juce;
    Rig r;
    ui::testing::NullExtensionContext context(&r.source);
    auto touched = std::make_shared<int>(0);
    auto callbackRuns = std::make_shared<int>(0);
    auto view = std::make_unique<AskingView>(touched);
    view->ask(context, callbackRuns);
    view.reset(); // la vista se destruye con la orden en vuelo
    REQUIRE(r.waitFor([&] { return *callbackRuns == 1; }));
    r.run(100ms);
    CHECK(*callbackRuns == 1); // el callback llega: la fuente sigue viva
    CHECK(*touched == 0);      // y no tocó la vista
}

#if defined(WS260E5_MODULE_HOST_EXE) && defined(WS260E5_TMP_DIR)
TEST_CASE("ws260e5 demo: the real engine with the test.probe module answers orders and publishes its state",
          "[ws260e5][demo]")
{
    namespace fs = std::filesystem;
    constexpr std::uint16_t kDemoPort = 29965;
    const fs::path work = WS260E5_TMP_DIR; // build/tmp-ws-260/e5: lo único que esta prueba crea y borra
    const fs::path data = work / "data";
    fs::create_directories(data);
    std::error_code ignored;
    fs::remove(data / "engine.json", ignored); // uno viejo de una vuelta anterior engañaría a la espera

    const auto previous = getEnv("BACKLINEDSP_DATA_DIR");
    setEnv("BACKLINEDSP_DATA_DIR", data.string()); // nunca la carpeta de datos real
    struct Restore
    {
        std::string previous;
        ~Restore()
        {
            if (previous.empty())
                unsetEnv("BACKLINEDSP_DATA_DIR");
            else
                setEnv("BACKLINEDSP_DATA_DIR", previous);
        }
    } restore{previous};

    juce::StringArray args;
    args.add(juce::String(WS260E5_MODULE_HOST_EXE));
    args.add("--port=" + juce::String(static_cast<int>(kDemoPort)));
    args.add("--timeout-s=40");
    juce::ChildProcess host;
    REQUIRE(host.start(args, 0)); // sin tuberías: proceso de consola, sin ventana
    struct Reaper
    {
        juce::ChildProcess& process;
        ~Reaper()
        {
            if (process.isRunning())
                process.kill(); // por su handle, nunca por nombre
        }
    } reaper{host};

    std::optional<EngineDiscoveryInfo> info;
    const auto deadline = std::chrono::steady_clock::now() + 20000ms;
    while (!info && std::chrono::steady_clock::now() < deadline)
    {
        info = readDiscoveryFile();
        if (!info)
            std::this_thread::sleep_for(100ms);
    }
    REQUIRE(info.has_value());
    REQUIRE(info->port == kDemoPort);
    std::printf("[ws260e5 demo] motor de prueba arriba: puerto %u, datos en %s\n", static_cast<unsigned>(info->port),
                data.generic_string().c_str());

    ProtocolRackSource source; // sin ventana
    std::vector<RackChange> changes;
    source.setListener([&](const RackChange& change) { changes.push_back(change); });
    double clock = 0.0;
    const auto waitFor = [&](auto done, std::chrono::milliseconds timeout = 10000ms)
    {
        const auto limit = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < limit)
        {
            clock += 0.01;
            source.update(clock);
            if (done())
                return true;
            std::this_thread::sleep_for(5ms);
        }
        return false;
    };
    source.connect("127.0.0.1", info->port, info->token);
    REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));

    const auto& modules = source.engineModules();
    std::printf("[ws260e5 demo] welcome.modules = %s\n",
                modules.active.empty() ? "(vacio)" : modules.active[0].c_str());
    REQUIRE(modules.active == std::vector<std::string>{"test.probe"});
    REQUIRE(modules.state.count("test.probe") == 1);
    std::printf("[ws260e5 demo] modules.test.probe al conectar = %s\n", modules.state.at("test.probe").c_str());
    CHECK(json::parse(modules.state.at("test.probe")).value("started", false));

    Replies echo;
    REQUIRE(source.sendExtensionCommand("test.probe.echo", R"({"x":1})", echo.callback()) == CommandResult::Ok);
    REQUIRE(waitFor([&] { return echo.calls == 1; }));
    std::printf("[ws260e5 demo] test.probe.echo {\"x\":1} -> ok=%d data=%s\n", echo.last.ok ? 1 : 0,
                echo.last.data.c_str());
    CHECK(echo.last.ok);
    const auto echoed = json::parse(echo.last.data);
    CHECK(echoed.at("data") == json{{"x", 1}});
    CHECK(echoed.at("caller").at("kind") == "desktop");

    Replies fail;
    REQUIRE(source.sendExtensionCommand("test.probe.fail", "{}", fail.callback()) == CommandResult::Ok);
    Replies coreError;
    REQUIRE(source.sendExtensionCommand("test.probe.coreError", "{}", coreError.callback()) == CommandResult::Ok);
    REQUIRE(waitFor([&] { return fail.calls == 1 && coreError.calls == 1; }));
    std::printf("[ws260e5 demo] test.probe.fail -> ok=%d errorCode=%s message=%s\n", fail.last.ok ? 1 : 0,
                fail.last.errorCode.c_str(), fail.last.message.c_str());
    std::printf("[ws260e5 demo] test.probe.coreError -> ok=%d errorCode=%s\n", coreError.last.ok ? 1 : 0,
                coreError.last.errorCode.c_str());
    CHECK_FALSE(fail.last.ok);
    CHECK(fail.last.errorCode == "test.probe.failed");
    CHECK(coreError.last.errorCode == "notFound.snapshot");

    Replies unknown; // un módulo que el motor no tiene: ni sale
    CHECK(source.sendExtensionCommand("no.such.echo", "{}", unknown.callback()) == CommandResult::Unsupported);

    // El contador del módulo sube cada segundo (postToMain): el estado llega como RackChange::modules.
    const auto first = json::parse(source.engineModules().state.at("test.probe")).value("counter", -1);
    changes.clear();
    REQUIRE(waitFor([&]
                    { return json::parse(source.engineModules().state.at("test.probe")).value("counter", -1) > first; },
                    15000ms));
    const auto next = json::parse(source.engineModules().state.at("test.probe")).value("counter", -1);
    std::printf("[ws260e5 demo] modules.test.probe.counter: %lld -> %lld (RackChange::modules recibidos: %d)\n",
                static_cast<long long>(first), static_cast<long long>(next),
                [&]
                {
                    int n = 0;
                    for (const auto& c : changes)
                        n += c.modules ? 1 : 0;
                    return n;
                }());
    for (const auto& change : changes)
        if (change.modules)
        {
            CHECK_FALSE(change.top);
            CHECK(change.channels.empty());
            CHECK_FALSE(change.snapshots);
        }
    CHECK(unknown.calls == 0);

    // Fin ordenado: el motor se apaga con engine.shutdown (otra conexión: la fuente de la UI no tiene esa orden).
    source.disconnect();
    EngineClient::Options clientOptions;
    clientOptions.port = info->port;
    clientOptions.token = info->token;
    EngineClient client;
    REQUIRE(client.connect(clientOptions));
    REQUIRE(client.sendRaw(R"({"type":"engine.shutdown","id":1,"data":{"save":false}})"));
    const bool ended = host.waitForProcessToFinish(15000);
    std::printf("[ws260e5 demo] engine.shutdown: el motor de prueba %s\n", ended ? "termino solo" : "hubo que matarlo");
    CHECK(ended);
}
#endif
