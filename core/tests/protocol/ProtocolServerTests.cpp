// Tests del servidor del protocolo (WS-017) con un CommandHandler de mentira: handshake, token, Origin, latido, cola
// acotada, errores de comando y HTTP en el mismo puerto que el WebSocket.

#include "ProtocolTestSupport.h"
#include "protocol/EngineClient.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <mutex>
#include <thread>

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace backlinedsp;
using namespace std::chrono_literals;
using json = nlohmann::json;

namespace
{
constexpr const char* kToken = "tok-test-0123456789";

class FakeHandler : public CommandHandler
{
public:
    std::variant<Welcome, ErrorInfo> onHello(const ClientInfo& client, const Hello&) override
    {
        std::lock_guard lock(mutex);
        if (client.name == "reject-me")
            return ErrorInfo{ErrorCode::LimitRemoteClients, "Solo 1 cliente remoto", R"({"used":1,"max":1})"};
        Welcome welcome;
        welcome.engineVersion = "test";
        welcome.product = "Fake";
        welcome.instanceId = "fake-instance";
        welcome.limits = kReferenceLimits;
        return welcome;
    }

    Pong makePong(std::uint64_t seq) override
    {
        return Pong{seq, revision.load(), 123};
    }

    StateFull makeStateFull() override
    {
        return StateFull{revision.load(), R"({"hello":"world"})"};
    }

    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        Result result;
        result.requestId = envelope.requestId;
        result.revision = revision.load();
        if (const auto* set = std::get_if<ParamSet>(&envelope.command); set && set->nodeId == PluginId{99})
        {
            result.ok = false;
            result.error = ErrorInfo{ErrorCode::NotFoundNode, "No existe pl99", {}};
        }
        else
            result.ok = true;
        reply(std::move(result));
    }

    void onDisconnected(const ClientInfo&, bool saidBye) override
    {
        std::lock_guard lock(mutex);
        disconnects.push_back(saidBye);
    }

    std::atomic<std::uint64_t> revision{7};
    std::mutex mutex;
    std::vector<bool> disconnects;
};

struct Fixture
{
    explicit Fixture(std::vector<std::string> origins = {})
    {
        ServerConfig config;
        config.firstPort = testing::testPort();
        config.lastPort = static_cast<std::uint16_t>(config.firstPort + 4);
        config.localToken = kToken;
        config.instanceId = "fake-instance";
        config.engineVersion = "test";
        config.allowedOrigins = std::move(origins);
        const auto started = server.start(config, handler);
        REQUIRE(started.ok);
        port = started.port;
        httpPort = started.httpPort;
        pumper = std::make_unique<testing::PumpThread>([this] { server.pump(); });
    }

    ~Fixture()
    {
        pumper.reset();
        server.stop();
    }

    EngineClient::Options options() const
    {
        EngineClient::Options o;
        o.port = port;
        o.token = kToken;
        return o;
    }

    FakeHandler handler;
    ProtocolServerImpl server;
    std::unique_ptr<testing::PumpThread> pumper;
    std::uint16_t port = 0;
    std::uint16_t httpPort = 0;
};
} // namespace

TEST_CASE("Server: handshake with token gives welcome and state.full", "[protocol][server]")
{
    Fixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    REQUIRE(client.welcome().has_value());
    CHECK(client.welcome()->product == "Fake");
    CHECK(client.welcome()->instanceId == "fake-instance");
    CHECK(client.welcome()->clientId > 0);
    CHECK(client.welcome()->limits == kReferenceLimits);
    REQUIRE(client.lastStateFull().has_value());
    CHECK(client.lastStateFull()->revision == 7);
    CHECK(json::parse(client.lastStateFull()->state) == json{{"hello", "world"}});
}

TEST_CASE("Server: handshake without a valid token is rejected and closed", "[protocol][server]")
{
    Fixture f;
    for (const std::string token : {std::string{}, std::string("wrong-token")})
    {
        EngineClient client;
        auto options = f.options();
        options.token = token;
        CHECK_FALSE(client.connect(options));
        REQUIRE(client.lastError().has_value());
        CHECK(client.lastError()->code == ErrorCode::AuthInvalidToken);
        CHECK(client.waitClosed(3s));
    }
}

TEST_CASE("Server: a message before hello is rejected", "[protocol][server]")
{
    Fixture f;
    EngineClient client;
    REQUIRE(client.open(f.options()));
    client.sendCommand(StateGet{});
    const auto reply = client.receive(3s);
    REQUIRE(reply.has_value());
    const auto* error = std::get_if<ErrorMessage>(&*reply);
    REQUIRE(error != nullptr);
    CHECK(error->error.code == ErrorCode::ProtocolHandshakeRequired);
    CHECK(client.waitClosed(3s));
}

TEST_CASE("Server: browser Origin not in the allow list is rejected", "[protocol][server]")
{
    Fixture f({"http://tablet.local:9470"});

    EngineClient evil;
    auto evilOptions = f.options();
    evilOptions.origin = "http://evil.example";
    CHECK_FALSE(evil.connect(evilOptions));
    REQUIRE(evil.lastError().has_value());
    CHECK(evil.lastError()->code == ErrorCode::AuthOriginRejected);

    EngineClient allowed;
    auto allowedOptions = f.options();
    allowedOptions.origin = "http://tablet.local:9470";
    CHECK(allowed.connect(allowedOptions));

    EngineClient native; // ixwebsocket envia Origin de loopback (http://127.0.0.1:puerto): se admite
    CHECK(native.connect(f.options()));
}

TEST_CASE("Server: a different major protocol version is rejected", "[protocol][server]")
{
    Fixture f;
    EngineClient client;
    auto options = f.options();
    options.version = ProtocolVersion{2, 0};
    CHECK_FALSE(client.connect(options));
    REQUIRE(client.lastError().has_value());
    CHECK(client.lastError()->code == ErrorCode::ProtocolVersionMismatch);
}

TEST_CASE("Server: handler can reject hello with a typed error", "[protocol][server]")
{
    Fixture f;
    EngineClient client;
    auto options = f.options();
    options.name = "reject-me";
    CHECK_FALSE(client.connect(options));
    REQUIRE(client.lastError().has_value());
    CHECK(client.lastError()->code == ErrorCode::LimitRemoteClients);
    CHECK(client.waitClosed(3s));
}

TEST_CASE("Server: ping is answered from main with the current revision", "[protocol][server]")
{
    Fixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));

    client.send(ClientMessage{Ping{5}});
    auto reply = client.receive(3s);
    REQUIRE(reply.has_value());
    const auto* pong = std::get_if<Pong>(&*reply);
    REQUIRE(pong != nullptr);
    CHECK(pong->seq == 5);
    CHECK(pong->revision == 7);
    CHECK(pong->audioBlocks == 123);

    f.handler.revision = 12;
    client.send(ClientMessage{Ping{6}});
    reply = client.receive(3s);
    REQUIRE(reply.has_value());
    CHECK(std::get<Pong>(*reply).revision == 12);
}

TEST_CASE("Server: a client that stops sending pings is dropped", "[protocol][server]")
{
    Fixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    client.send(ClientMessage{Ping{1}});
    REQUIRE(client.receive(3s).has_value());
    // Sin mas pings, a los 3 intervalos (~1 s) el motor corta la conexion.
    CHECK(client.waitClosed(4s));
}

TEST_CASE("Server: invalid commands get a result with a typed error", "[protocol][server]")
{
    Fixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));

    // Tipo desconocido, con id: result de error (no un error suelto).
    client.sendRaw(R"({"type":"does.not.exist","id":10,"data":{}})");
    auto result = client.waitForResult(10);
    REQUIRE(result.has_value());
    CHECK_FALSE(result->ok);
    REQUIRE(result->error.has_value());
    CHECK(result->error->code == ErrorCode::ProtocolUnknownType);

    // Campo mal formado.
    client.sendRaw(R"({"type":"param.set","id":11,"data":{"nodeId":"zz","paramId":"1","value":0.5}})");
    result = client.waitForResult(11);
    REQUIRE(result.has_value());
    CHECK(result->error->code == ErrorCode::ProtocolBadMessage);

    // Sin id no hay a quien contestar: llega un `error`.
    client.sendRaw(R"({"type":"param.set","data":{}})");
    const auto message = client.receive(3s);
    REQUIRE(message.has_value());
    CHECK(std::holds_alternative<ErrorMessage>(*message));

    // Un error del handler tambien llega como result, con el id del cliente.
    const auto id = client.sendCommand(ParamSet{PluginId{99}, ParamId{1}, 0.5f});
    result = client.waitForResult(id);
    REQUIRE(result.has_value());
    CHECK_FALSE(result->ok);
    CHECK(result->error->code == ErrorCode::NotFoundNode);
}

TEST_CASE("Server: state.get returns a fresh state.full before its result", "[protocol][server]")
{
    Fixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    f.handler.revision = 40;
    const auto id = client.sendCommand(StateGet{});
    std::vector<ServerMessage> seen;
    const auto result = client.waitForResult(id, &seen);
    REQUIRE(result.has_value());
    CHECK(result->ok);
    REQUIRE(seen.size() == 1);
    CHECK(std::get<StateFull>(seen[0]).revision == 40);
}

TEST_CASE("Server: full outbox drops deltas and resends state.full", "[protocol][server]")
{
    Fixture f;
    f.server.setOutboxCapacityForTests(4);
    EngineClient client;
    REQUIRE(client.connect(f.options()));

    // Cliente lento: el escritor no vacia su cola.
    f.server.pauseWritersForTests(true);
    f.handler.revision = 100;
    for (std::uint64_t i = 1; i <= 20; ++i)
    {
        Delta delta;
        delta.revision = 100 + i;
        delta.ops.push_back({DeltaOpKind::Replace, "/x", std::to_string(i)});
        f.server.broadcast(delta);
    }
    f.handler.revision = 120;
    std::this_thread::sleep_for(50ms); // deja que el hilo de pump atienda el desbordamiento
    f.server.pauseWritersForTests(false);

    int deltas = 0;
    std::optional<StateFull> resync;
    const auto end = std::chrono::steady_clock::now() + 3s;
    while (!resync && std::chrono::steady_clock::now() < end)
    {
        const auto message = client.receive(200ms);
        if (!message)
            continue;
        if (std::holds_alternative<Delta>(*message))
            ++deltas;
        else if (const auto* full = std::get_if<StateFull>(&*message))
            resync = *full;
    }
    REQUIRE(resync.has_value());
    CHECK(resync->revision == 120);
    CHECK(deltas < 20); // los deltas excedentes se descartaron

    // Despues del state.full los deltas vuelven a fluir.
    Delta next;
    next.revision = 121;
    next.ops.push_back({DeltaOpKind::Replace, "/x", "1"});
    f.server.broadcast(next);
    const auto after = client.receive(3s);
    REQUIRE(after.has_value());
    CHECK(std::get<Delta>(*after).revision == 121);
}

TEST_CASE("Server: HTTP health and state share the WebSocket port", "[protocol][server]")
{
    Fixture f;
    CHECK(f.httpPort == f.port);

    // Un WebSocket abierto no impide atender HTTP en el mismo puerto.
    EngineClient client;
    REQUIRE(client.connect(f.options()));

    const auto health = httpGet("127.0.0.1", f.port, "/api/health");
    REQUIRE(health.status == 200);
    const auto body = json::parse(health.body);
    CHECK(body.at("ok").get<bool>());
    CHECK(body.at("instanceId") == "fake-instance");
    CHECK(body.at("protocolVersion") == "1.0");

    const auto noToken = httpGet("127.0.0.1", f.port, "/api/state");
    CHECK(noToken.status == 401);

    const auto state = httpGet("127.0.0.1", f.port, "/api/state", kToken);
    REQUIRE(state.status == 200);
    const auto stateJson = json::parse(state.body);
    CHECK(stateJson.at("revision") == 7);
    CHECK(stateJson.at("state") == json{{"hello", "world"}});

    const auto badOrigin = httpGet("127.0.0.1", f.port, "/api/state", kToken, "http://evil.example");
    CHECK(badOrigin.status == 403);
    CHECK(httpGet("127.0.0.1", f.port, "/nope").status == 404);
}

TEST_CASE("Server: bye marks a clean disconnect and a plain close marks a crash", "[protocol][server]")
{
    Fixture f;
    {
        EngineClient polite;
        REQUIRE(polite.connect(f.options()));
        polite.send(ClientMessage{Bye{"user-quit"}});
        std::this_thread::sleep_for(50ms);
        polite.close();
    }
    {
        EngineClient abrupt;
        REQUIRE(abrupt.connect(f.options()));
        abrupt.close();
    }
    const auto end = std::chrono::steady_clock::now() + 3s;
    while (std::chrono::steady_clock::now() < end)
    {
        {
            std::lock_guard lock(f.handler.mutex);
            if (f.handler.disconnects.size() == 2)
                break;
        }
        std::this_thread::sleep_for(10ms);
    }
    std::lock_guard lock(f.handler.mutex);
    REQUIRE(f.handler.disconnects.size() == 2);
    CHECK(f.handler.disconnects[0]);
    CHECK_FALSE(f.handler.disconnects[1]);
}

TEST_CASE("Server: second server takes the next free port of the range", "[protocol][server]")
{
    Fixture first;
    FakeHandler handler;
    ProtocolServerImpl second;
    ServerConfig config;
    config.firstPort = first.port;
    config.lastPort = static_cast<std::uint16_t>(first.port + 3);
    config.localToken = kToken;
    const auto started = second.start(config, handler);
    REQUIRE(started.ok);
    CHECK(started.port == first.port + 1);
    second.stop();
}

#if !defined(_WIN32)
// --- WS-240: sondeo del puerto en POSIX ------------------------------------------------------------------------------
// Un puerto en TIME_WAIT (conexión recién cerrada por otro proceso) está libre; uno con un oyente de verdad, ocupado,
// también si el oyente está en 0.0.0.0 con SO_REUSEADDR (en macOS un bind con SO_REUSEADDR a 127.0.0.1 pasaría).
// Sólo sockets propios en 127.0.0.1/0.0.0.0 de puertos de test (29470+), nunca 9470.
namespace
{
class RawSocket
{
public:
    RawSocket() : fd_(::socket(AF_INET, SOCK_STREAM, 0))
    {
    }
    explicit RawSocket(int fd) : fd_(fd)
    {
    }
    ~RawSocket()
    {
        close();
    }
    RawSocket(const RawSocket&) = delete;
    RawSocket& operator=(const RawSocket&) = delete;

    int fd() const
    {
        return fd_;
    }
    void close()
    {
        if (fd_ >= 0)
            ::close(fd_);
        fd_ = -1;
    }

private:
    int fd_;
};

sockaddr_in addressOf(const char* host, std::uint16_t port)
{
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    inet_pton(AF_INET, host, &address.sin_addr);
    return address;
}

/// 0 si se pudo enlazar 127.0.0.1:port sin SO_REUSEADDR; si no, el errno.
int plainBindError(std::uint16_t port)
{
    RawSocket probe;
    const auto address = addressOf("127.0.0.1", port);
    return ::bind(probe.fd(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0 ? 0 : errno;
}

ServerConfig singlePortConfig(std::uint16_t first, std::uint16_t last)
{
    ServerConfig config;
    config.firstPort = first;
    config.lastPort = last;
    config.localToken = kToken;
    return config;
}
} // namespace

TEST_CASE("Server: a port left in TIME_WAIT by a closed connection is free", "[protocol][server][port]")
{
    std::uint16_t port = 0;
    {
        // Oyente + conexión; el lado servidor cierra primero, así que ese extremo (127.0.0.1:port) queda en TIME_WAIT.
        // El oyente lleva SO_REUSEADDR porque el puerto puede estar ya en TIME_WAIT por un test anterior (ctest lanza
        // cada test en un proceso y todos empiezan en 29470); si alguien escucha de verdad en él, se prueba el
        // siguiente.
        RawSocket listener;
        const int reuse = 1;
        ::setsockopt(listener.fd(), SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        sockaddr_in address{};
        for (int attempt = 0; attempt < 10 && port == 0; ++attempt)
        {
            const auto candidate = testing::testPort();
            address = addressOf("127.0.0.1", candidate);
            if (::bind(listener.fd(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0)
                port = candidate;
        }
        REQUIRE(port != 0);
        REQUIRE(::listen(listener.fd(), 1) == 0);
        RawSocket client;
        REQUIRE(::connect(client.fd(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
        RawSocket accepted(::accept(listener.fd(), nullptr, nullptr));
        REQUIRE(accepted.fd() >= 0);
        accepted.close();
        std::this_thread::sleep_for(50ms);
        client.close();
        std::this_thread::sleep_for(50ms);
    }
    // Condición previa: el puerto está de verdad en TIME_WAIT (un bind sin SO_REUSEADDR lo rechaza). Sin esto el test
    // no probaría nada.
    REQUIRE(plainBindError(port) == EADDRINUSE);

    FakeHandler handler;
    ProtocolServerImpl server;
    const auto started = server.start(singlePortConfig(port, port), handler);
    INFO(started.error);
    REQUIRE(started.ok);
    CHECK(started.port == port);
    server.stop();
}

TEST_CASE("Server: a port with a real listener is busy, on 127.0.0.1 and on 0.0.0.0", "[protocol][server][port]")
{
    for (const char* host : {"127.0.0.1", "0.0.0.0"})
    {
        INFO("oyente en " << host);
        RawSocket listener;
        const int reuse = 1; // como ixwebsocket: el caso que un bind de sondeo con SO_REUSEADDR no ve en macOS
        ::setsockopt(listener.fd(), SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        std::uint16_t port = 0;
        for (int attempt = 0; attempt < 10 && port == 0; ++attempt)
        {
            const auto candidate = testing::testPort();
            const auto address = addressOf(host, candidate);
            if (::bind(listener.fd(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0)
                port = candidate;
        }
        REQUIRE(port != 0);
        REQUIRE(::listen(listener.fd(), 4) == 0);

        FakeHandler handler;
        {
            ProtocolServerImpl server;
            const auto started = server.start(singlePortConfig(port, port), handler);
            CHECK_FALSE(started.ok); // un solo puerto en el rango y está ocupado
            server.stop();
        }
        {
            ProtocolServerImpl server;
            const auto started = server.start(singlePortConfig(port, static_cast<std::uint16_t>(port + 1)), handler);
            REQUIRE(started.ok);
            CHECK(started.port == port + 1); // salta al siguiente, como con el motor instalado en 9470
            server.stop();
        }
    }
}
#endif
