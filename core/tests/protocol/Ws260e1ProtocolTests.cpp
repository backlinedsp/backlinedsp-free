// WS-260 (e1): compatibilidad del cable frente a un motor real (sin modulos) y, mas abajo, el protocolo de las ordenes
// de modulo (`ExtensionCommand`, filtro del hilo de red, `ErrorInfo::moduleCode`). Los casos «compat» pasan igual antes
// y despues de implementar e1. Nunca se abre audio ni se escanea nada. Nombres de TEST_CASE en ASCII.

#include "Ws025Support.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <mutex>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace std::chrono_literals;

namespace
{
/// Motor real sin modulos y con audio apagado.
struct CompatEngine
{
    CompatEngine()
        : engine(routingSession(),
                 [](EngineOptions& options)
                 {
                     options.audio = EngineAudioMode::Off;
                     options.autosave = false;
                     options.reopenLastSession = false;
                 })
    {
    }

    EngineClient::Options clientOptions() const
    {
        EngineClient::Options options;
        options.port = engine.started.port;
        options.token = engine.discovery->token;
        return options;
    }

    TestEngine engine;
};

/// `result` de un tipo desconocido con id: ok:false, revision 0, protocol.unknownType y el texto del codec.
void checkUnknownTypeResult(const std::optional<Result>& result, std::uint64_t id, const std::string& type)
{
    REQUIRE(result.has_value());
    CHECK(result->requestId == id);
    CHECK_FALSE(result->ok);
    CHECK(result->revision == 0);
    REQUIRE(result->error.has_value());
    CHECK(result->error->code == ErrorCode::ProtocolUnknownType);
    CHECK(result->error->message == "tipo de mensaje desconocido: " + type);
    CHECK(result->error->details.empty());
    // Re-serializado con el codec: la forma exacta del cable.
    CHECK(serialize(ServerMessage{*result}) ==
          R"({"data":{"error":{"code":"protocol.unknownType","message":"tipo de mensaje desconocido: )" + type +
              R"("},"ok":false,"revision":0},"id":)" + std::to_string(id) + R"(,"type":"result"})");
}
} // namespace

TEST_CASE("ws260e1 compat: an unknown type with id gets a result with unknownType (a)", "[ws260e1][compat]")
{
    CompatEngine e;
    REQUIRE(e.engine.client.sendRaw(R"({"type":"does.not.exist","id":10,"data":{}})"));
    checkUnknownTypeResult(e.engine.client.waitForResult(10), 10, "does.not.exist");
}

TEST_CASE("ws260e1 compat: a one-word unknown type with id gets the same result (b)", "[ws260e1][compat]")
{
    CompatEngine e;
    REQUIRE(e.engine.client.sendRaw(R"({"type":"nope","id":11,"data":{}})"));
    checkUnknownTypeResult(e.engine.client.waitForResult(11), 11, "nope");
}

TEST_CASE("ws260e1 compat: a three-segment type without id gets a loose error (c)", "[ws260e1][compat]")
{
    CompatEngine e;
    REQUIRE(e.engine.client.sendRaw(R"({"type":"a.b.c","data":{}})"));
    const auto message = e.engine.client.receive(3s);
    REQUIRE(message.has_value());
    const auto* error = std::get_if<ErrorMessage>(&*message);
    REQUIRE(error != nullptr);
    CHECK(error->error.code == ErrorCode::ProtocolUnknownType);
    CHECK(error->error.message == "tipo de mensaje desconocido: a.b.c");
    CHECK(serialize(ServerMessage{*error}) ==
          R"({"data":{"code":"protocol.unknownType","message":"tipo de mensaje desconocido: a.b.c"},"type":"error"})");
}

TEST_CASE("ws260e1 compat: a three-segment type with id as first message is a handshake error (d)", "[ws260e1][compat]")
{
    CompatEngine e;
    EngineClient raw;
    REQUIRE(raw.open(e.clientOptions()));
    REQUIRE(raw.sendRaw(R"({"type":"a.b.c","id":12,"data":{}})"));
    const auto message = raw.receive(3s);
    REQUIRE(message.has_value());
    const auto* error = std::get_if<ErrorMessage>(&*message);
    REQUIRE(error != nullptr);
    CHECK(error->error.code == ErrorCode::ProtocolHandshakeRequired);
    CHECK(error->error.message == "El primer mensaje debe ser hello (tipo de mensaje desconocido: a.b.c)");
    CHECK(raw.waitClosed(3s));
}

TEST_CASE("ws260e1 compat: data that is not an object is a bad message even with a module-like type (e)",
          "[ws260e1][compat]")
{
    CompatEngine e;
    REQUIRE(e.engine.client.sendRaw(R"({"type":"a.b.c","id":12,"data":[]})"));
    const auto result = e.engine.client.waitForResult(12);
    REQUIRE(result.has_value());
    CHECK_FALSE(result->ok);
    REQUIRE(result->error.has_value());
    CHECK(result->error->code == ErrorCode::ProtocolBadMessage);
}

// ---------------------------------------------------------------------------------------------------------------------
// Lo nuevo de e1 (CA-e1-3 a CA-e1-6): fallan antes de implementar, pasan despues.
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("ws260e1 codec: a module command round-trips and keeps its data text", "[ws260e1][codec]")
{
    // El codec escribe las claves ordenadas (nlohmann::json): el texto de ida y vuelta es el que ya viene ordenado.
    const std::string text = R"({"data":{"a":[1,2],"b":1},"id":5,"type":"test.probe.echo"})";
    ErrorInfo error;
    const auto parsed = parseClientMessage(text, error);
    REQUIRE(parsed.has_value());
    const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
    REQUIRE(envelope != nullptr);
    CHECK(envelope->requestId == 5);
    const auto* extension = std::get_if<ExtensionCommand>(&envelope->command);
    REQUIRE(extension != nullptr);
    CHECK(extension->name == "test.probe.echo");
    CHECK(json::parse(extension->data) == json::parse(R"({"b":1,"a":[1,2]})"));
    CHECK(commandType(envelope->command) == "test.probe.echo");
    CHECK(serialize(*parsed) == text);

    // Con las claves en otro orden, el contenido es el mismo (sólo cambia el orden del texto).
    const auto unsorted = parseClientMessage(R"({"type":"test.probe.echo","id":5,"data":{"b":1,"a":[1,2]}})", error);
    REQUIRE(unsorted.has_value());
    CHECK(serialize(*unsorted) == text);
}

TEST_CASE("ws260e1 codec: types that are not module commands stay unknown", "[ws260e1][codec]")
{
    const std::string tooLong = "a.b." + std::string(125, 'c'); // 129 caracteres
    REQUIRE(tooLong.size() == 129);
    for (const std::string type : {std::string("nope"), std::string("a.b"), std::string("A.b.c"), std::string("a..b.c"),
                                   std::string("a.b.c."), std::string("a.b.\xC3\xA7"), std::string("a.1b.c"), tooLong})
    {
        INFO(type);
        ErrorInfo error;
        const auto text = json{{"type", type}, {"id", 1}, {"data", json::object()}}.dump();
        CHECK_FALSE(parseClientMessage(text, error).has_value());
        CHECK(error.code == ErrorCode::ProtocolUnknownType);
        CHECK(error.message == "tipo de mensaje desconocido: " + type);
    }
    // Sin id: un tipo con forma de modulo tampoco se envuelve.
    ErrorInfo error;
    CHECK_FALSE(parseClientMessage(R"({"type":"test.probe.echo","data":{}})", error).has_value());
    CHECK(error.code == ErrorCode::ProtocolUnknownType);
    // Exactamente 128 caracteres si vale.
    const std::string longest = "a.b." + std::string(124, 'c');
    REQUIRE(longest.size() == 128);
    const auto okText = json{{"type", longest}, {"id", 1}, {"data", json::object()}}.dump();
    CHECK(parseClientMessage(okText, error).has_value());
}

TEST_CASE("ws260e1 codec: a core type is never wrapped", "[ws260e1][codec]")
{
    ErrorInfo error;
    CHECK_FALSE(
        parseClientMessage(R"({"type":"param.set","id":2,"data":{"nodeId":"zz","paramId":"1","value":0.1}})", error)
            .has_value());
    CHECK(error.code == ErrorCode::ProtocolBadMessage);

    const auto parsed = parseClientMessage(R"({"type":"session.recent.remove","id":3,"data":{"path":"x"}})", error);
    REQUIRE(parsed.has_value());
    const auto& command = std::get<CommandEnvelope>(*parsed).command;
    CHECK(std::holds_alternative<SessionRecentRemove>(command));
    CHECK_FALSE(std::holds_alternative<ExtensionCommand>(command));
}

TEST_CASE("ws260e1 codec: isExtensionCommandType and commandType", "[ws260e1][codec]")
{
    static_assert(isExtensionCommandType("a.b.c"));
    static_assert(isExtensionCommandType("test.license.state"));
    static_assert(isExtensionCommandType("test.diag.runNow2"));
    static_assert(!isExtensionCommandType("a.b"));
    static_assert(!isExtensionCommandType(""));
    static_assert(!isExtensionCommandType("a.b.c."));
    static_assert(!isExtensionCommandType(".a.b.c"));
    static_assert(isExtensionCommandType("a.bC.dE")); // dentro del segmento si hay mayusculas
    static_assert(!isExtensionCommandType("a.B.c"));  // pero cada segmento empieza por minuscula
    static_assert(!isExtensionCommandType("A.b.c"));
    static_assert(!isExtensionCommandType("a.b-c.d"));
    CHECK(commandType(Command{ExtensionCommand{"a.b.c", "{}"}}) == "a.b.c");
    CHECK(commandType(Command{SessionRecentClear{}}) == "session.recent.clear");
}

TEST_CASE("ws260e1 codec: moduleCode travels in code and is read back", "[ws260e1][codec]")
{
    Result result;
    result.requestId = 9;
    result.ok = false;
    result.error = ErrorInfo{ErrorCode::Internal, "Hace falta una licencia", R"({"feature":"x"})", "license.required"};
    const auto text = serialize(ServerMessage{result});
    CHECK(text == R"({"data":{"error":{"code":"license.required","details":{"feature":"x"},)"
                  R"("message":"Hace falta una licencia"},"ok":false,"revision":0},"id":9,"type":"result"})");

    ErrorInfo parseError;
    const auto parsed = parseServerMessage(text, parseError);
    REQUIRE(parsed.has_value());
    const auto& back = std::get<Result>(*parsed);
    REQUIRE(back.error.has_value());
    CHECK(back.error->code == ErrorCode::Internal);
    CHECK(back.error->moduleCode == "license.required");
    CHECK(back.error->message == "Hace falta una licencia");
    CHECK(json::parse(back.error->details) == json{{"feature", "x"}});

    // Un codigo de core: moduleCode vacio y el JSON de siempre.
    Result core;
    core.requestId = 4;
    core.error = ErrorInfo{ErrorCode::LimitRemoteClients, "Solo 1 cliente remoto", R"({"used":1,"max":1})"};
    const auto coreText = serialize(ServerMessage{core});
    CHECK(coreText == R"({"data":{"error":{"code":"limit.remoteClients","details":{"max":1,"used":1},)"
                      R"("message":"Solo 1 cliente remoto"},"ok":false,"revision":0},"id":4,"type":"result"})");
    const auto coreBack = parseServerMessage(coreText, parseError);
    REQUIRE(coreBack.has_value());
    const auto& coreResult = std::get<Result>(*coreBack);
    CHECK(coreResult.error->code == ErrorCode::LimitRemoteClients);
    CHECK(coreResult.error->moduleCode.empty());
}

namespace
{
class CountingHandler : public CommandHandler
{
public:
    std::variant<Welcome, ErrorInfo> onHello(const ClientInfo&, const Hello&) override
    {
        Welcome welcome;
        welcome.engineVersion = "test";
        welcome.product = "Fake";
        welcome.instanceId = "fake-instance";
        welcome.limits = kReferenceLimits;
        return welcome;
    }
    Pong makePong(std::uint64_t seq) override
    {
        return Pong{seq, 1, 1};
    }
    StateFull makeStateFull() override
    {
        return StateFull{1, R"({"hello":"world"})"};
    }
    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        {
            std::lock_guard lock(mutex);
            if (const auto* extension = std::get_if<ExtensionCommand>(&envelope.command))
                received.push_back(*extension);
            ++commands;
        }
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        reply(std::move(result));
    }
    void onDisconnected(const ClientInfo&, bool) override
    {
    }

    std::mutex mutex;
    std::vector<ExtensionCommand> received;
    int commands = 0;
};

struct ProbeServer
{
    ProbeServer()
    {
        ServerConfig config;
        config.firstPort = testPort();
        config.lastPort = static_cast<std::uint16_t>(config.firstPort + 4);
        config.localToken = "tok-ws260-0123456789";
        config.instanceId = "fake-instance";
        config.engineVersion = "test";
        config.extensionPrefixes = {"test.probe."};
        const auto started = server.start(config, handler);
        REQUIRE(started.ok);
        port = started.port;
        pumper = std::make_unique<PumpThread>([this] { server.pump(); });
    }
    ~ProbeServer()
    {
        pumper.reset();
        server.stop();
    }
    EngineClient::Options options() const
    {
        EngineClient::Options o;
        o.port = port;
        o.token = "tok-ws260-0123456789";
        return o;
    }
    CountingHandler handler;
    ProtocolServerImpl server;
    std::unique_ptr<PumpThread> pumper;
    std::uint16_t port = 0;
};
} // namespace

TEST_CASE("ws260e1 server: only commands with an active module prefix reach the handler", "[ws260e1][server]")
{
    ProbeServer s;
    EngineClient client;
    REQUIRE(client.connect(s.options()));

    REQUIRE(client.sendRaw(R"({"type":"test.probe.echo","id":20,"data":{"x":1}})"));
    const auto ok = client.waitForResult(20);
    REQUIRE(ok.has_value());
    CHECK(ok->ok);
    {
        std::lock_guard lock(s.handler.mutex);
        REQUIRE(s.handler.received.size() == 1);
        CHECK(s.handler.received[0].name == "test.probe.echo");
        CHECK(json::parse(s.handler.received[0].data) == json{{"x", 1}});
    }

    int next = 30;
    for (const std::string type :
         {std::string("other.mod.echo"), std::string("test.probex.echo"), std::string("test.probe")})
    {
        INFO(type);
        const auto id = static_cast<std::uint64_t>(next++);
        REQUIRE(client.sendRaw(json{{"type", type}, {"id", id}, {"data", json::object()}}.dump()));
        const auto result = client.waitForResult(id);
        checkUnknownTypeResult(result, id, type);
    }
    std::lock_guard lock(s.handler.mutex);
    CHECK(s.handler.received.size() == 1);
    CHECK(s.handler.commands == 1);
}

TEST_CASE("ws260e1 server: before hello a module command is rejected like an unknown type", "[ws260e1][server]")
{
    ProbeServer s;
    EngineClient raw;
    REQUIRE(raw.open(s.options()));
    REQUIRE(raw.sendRaw(R"({"type":"other.mod.echo","id":12,"data":{}})"));
    const auto message = raw.receive(3s);
    REQUIRE(message.has_value());
    const auto* error = std::get_if<ErrorMessage>(&*message);
    REQUIRE(error != nullptr);
    CHECK(error->error.code == ErrorCode::ProtocolHandshakeRequired);
    CHECK(error->error.message == "El primer mensaje debe ser hello (tipo de mensaje desconocido: other.mod.echo)");
    CHECK(raw.waitClosed(3s));
}
