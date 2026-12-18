// WS-249 (a): las sesiones vistas desde la fuente del protocolo (ProtocolRackSource) y la proyeccion del estado, sobre
// un servidor de mentira que graba las ordenes `session.*`: las claves `session.recent` y `session.recovered` del
// documento (con y sin ellas: un motor anterior no las trae), las ordenes que se mandan, SHOW y que sin necesidad no se
// manda nada. Sin ventanas, dispositivos ni entrada simulada. Nombres de TEST_CASE en ASCII; etiqueta [ws249a].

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
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
constexpr const char* kToken = "tok-ws249a-0123456789ab";

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

/// Sesion recuperada de un autoguardado, con dos recientes (una que no se encuentra) y SHOW apagado.
constexpr const char* kRecovered = R"({"channelOrder":["ch1"],
    "channels":{"ch1":{"name":"A","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,"chain":[]}},
    "plugins":{},"snapshotOrder":[],"snapshots":{},"activeSnapshot":null,
    "engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":false},
    "session":{"id":"s1","name":"Gira norte","path":"C:/Sesiones/Gira norte.backline","dirty":true,"readOnly":false,
      "recent":[{"path":"C:/Sesiones/Gira norte.backline","name":"Gira norte","exists":true,"usedAt":"2026-11-22T10:00:00Z"},
                {"path":"C:/Sesiones/Borrada.backline","name":"Borrada","exists":false}],
      "recovered":{"at":1763900000000,"original":"C:/Sesiones/Gira norte.backline"}}})";

/// Un motor anterior: sin `recent` ni `recovered`.
constexpr const char* kOld = R"({"channelOrder":["ch1"],
    "channels":{"ch1":{"name":"A","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,"chain":[]}},
    "plugins":{},"snapshotOrder":[],"snapshots":{},"activeSnapshot":null,
    "engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":false},
    "session":{"name":"Anterior"}})";

std::string withShow(std::string document)
{
    const std::string off = "\"showLocked\":false";
    document.replace(document.find(off), off.size(), "\"showLocked\":true");
    return document;
}

class SessionHandler : public CommandHandler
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
        return StateFull{1, state};
    }
    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        result.revision = 1;
        {
            std::lock_guard lock(mutex);
            if (std::holds_alternative<SessionNew>(envelope.command) ||
                std::holds_alternative<SessionLoad>(envelope.command) ||
                std::holds_alternative<SessionSave>(envelope.command) ||
                std::holds_alternative<SessionRevert>(envelope.command) ||
                std::holds_alternative<SessionRecentRemove>(envelope.command) ||
                std::holds_alternative<SessionRecentClear>(envelope.command))
                received.push_back(envelope.command);
        }
        if (std::holds_alternative<AudioListDevices>(envelope.command))
            result.data = R"({"backends":[]})";
        reply(std::move(result));
    }
    void onDisconnected(const ClientInfo&, bool) override
    {
    }
    std::size_t count()
    {
        std::lock_guard lock(mutex);
        return received.size();
    }
    Command at(std::size_t index)
    {
        std::lock_guard lock(mutex);
        return received.at(index);
    }
    std::string state = kRecovered;

private:
    std::mutex mutex;
    std::vector<Command> received;
};

struct Rig
{
    explicit Rig(const std::string& document = kRecovered)
    {
        handler.state = document;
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

    SessionHandler handler;
    ProtocolServerImpl server;
    ServerStartResult started;
    std::unique_ptr<PumpThread> pumper;
    ProtocolRackSource source;
    double clock = 0.0;
};
} // namespace

TEST_CASE("ws249a projection: session.recent and session.recovered become rack state; an older engine shows none",
          "[ws249a][projection]")
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{1, kRecovered}));
    const auto rack = projectRackState(mirror.project(kReferenceLimits), {});
    CHECK(rack.showName == "Gira norte");
    CHECK(rack.sessionPath == "C:/Sesiones/Gira norte.backline");
    REQUIRE(rack.recentSessions.size() == 2);
    CHECK(rack.recentSessions[0].name == "Gira norte");
    CHECK(rack.recentSessions[0].exists);
    CHECK(rack.recentSessions[1].path == "C:/Sesiones/Borrada.backline");
    CHECK_FALSE(rack.recentSessions[1].exists);
    CHECK(rack.recentSessions[0].usedAt == "2026-11-22T10:00:00Z"); // ronda 3: la fecha de uso
    CHECK(rack.recentSessions[1].usedAt.empty());                   // sin campo = sin fecha, no se inventa
    CHECK(rack.sessionRecovered);
    CHECK(rack.sessionRecoveredAtMs == 1763900000000);
    CHECK(rack.sessionRecoveredOriginal == "C:/Sesiones/Gira norte.backline");

    StateMirror old;
    REQUIRE(old.applyFull(StateFull{1, kOld}));
    const auto before = projectRackState(old.project(kReferenceLimits), {});
    CHECK(before.recentSessions.empty());
    CHECK_FALSE(before.sessionRecovered);
    CHECK(before.sessionRecoveredOriginal.empty());
}

TEST_CASE(
    "ws249a projection: after session.recoveryKept the engine publishes recovered null and the UI sees no recovery",
    "[ws249a][projection]")
{
    // Ronda 4 de motor: tras `session.recoveryKept`, `recovered` es null (la sesión nueva o cargada no figura como
    // recuperada). La interfaz no debe ofrecer «Volver a la versión guardada».
    std::string document = kRecovered;
    const std::string recovered = R"("recovered":{"at":1763900000000,"original":"C:/Sesiones/Gira norte.backline"})";
    document.replace(document.find(recovered), recovered.size(), R"("recovered":null)");
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{1, document}));
    const auto rack = projectRackState(mirror.project(kReferenceLimits), {});
    CHECK_FALSE(rack.sessionRecovered);
    CHECK(rack.sessionRecoveredAtMs == 0);
    CHECK(rack.sessionRecoveredOriginal.empty());
    CHECK(rack.recentSessions.size() == 2); // lo demás de la sesión sigue publicándose
}

TEST_CASE("ws249a source: each session order is sent once with its path", "[ws249a][source]")
{
    Rig r;
    CHECK(r.source.newSession() == CommandResult::Ok);
    CHECK(r.source.loadSession("C:/Sesiones/Otra.backline") == CommandResult::Ok);
    CHECK(r.source.saveSessionAs("C:/Sesiones/Copia.backline") == CommandResult::Ok);
    CHECK(r.source.revertSession() == CommandResult::Ok); // la sesion viene de un autoguardado
    CHECK(r.source.removeRecentSession("C:/Sesiones/Borrada.backline") == CommandResult::Ok);
    CHECK(r.source.clearRecentSessions() == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return r.handler.count() == 6; }));
    CHECK(std::holds_alternative<SessionNew>(r.handler.at(0)));
    CHECK(std::get<SessionLoad>(r.handler.at(1)).path == "C:/Sesiones/Otra.backline");
    REQUIRE(std::get<SessionSave>(r.handler.at(2)).path.has_value());
    CHECK(*std::get<SessionSave>(r.handler.at(2)).path == "C:/Sesiones/Copia.backline");
    CHECK(std::holds_alternative<SessionRevert>(r.handler.at(3)));
    CHECK(std::get<SessionRecentRemove>(r.handler.at(4)).path == "C:/Sesiones/Borrada.backline");
    CHECK(std::holds_alternative<SessionRecentClear>(r.handler.at(5)));
}

TEST_CASE("ws249a source: empty paths are invalid and nothing useless is sent", "[ws249a][source]")
{
    Rig r(kOld);
    CHECK(r.source.loadSession("") == CommandResult::Invalid);
    CHECK(r.source.saveSessionAs("") == CommandResult::Invalid);
    CHECK(r.source.removeRecentSession("") == CommandResult::Invalid);
    CHECK(r.source.revertSession() == CommandResult::NoChange);                      // no viene de un autoguardado
    CHECK(r.source.clearRecentSessions() == CommandResult::NoChange);                // ya estan vacias
    CHECK(r.source.removeRecentSession("C:/x.backline") == CommandResult::NoChange); // no esta
    r.run(200ms);
    CHECK(r.handler.count() == 0);
}

TEST_CASE("ws249a source: SHOW blocks new, open and revert but not save as or the recent list",
          "[ws249a][source][show]")
{
    Rig r(withShow(kRecovered));
    REQUIRE(r.source.state().showMode);
    CHECK(r.source.newSession() == CommandResult::Locked);
    CHECK(r.source.loadSession("C:/Sesiones/Otra.backline") == CommandResult::Locked);
    CHECK(r.source.revertSession() == CommandResult::Locked);
    CHECK(r.source.saveSessionAs("C:/Sesiones/Copia.backline") == CommandResult::Ok);
    CHECK(r.source.clearRecentSessions() == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return r.handler.count() == 2; }));
    r.run(200ms);
    CHECK(r.handler.count() == 2);
}
