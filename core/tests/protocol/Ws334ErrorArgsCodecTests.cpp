// WS-334 (fase 2a1, c4): `ErrorInfo::args` en el códec. Es propio (no reutiliza `details`): opcional, sólo se escribe
// si se lee como un objeto y al leer sólo se acepta un objeto; otro tipo se ignora sin perder el resto del error. Vale
// en `result.error` y en el `error` del saludo. Nombres de TEST_CASE en ASCII (ctest/Windows).
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/protocol/Messages.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <string>

using namespace backlinedsp;
using json = nlohmann::json;

namespace
{
Result roundTripResult(const Result& in, std::string* wire = nullptr)
{
    const auto text = serialize(ServerMessage{in});
    if (wire != nullptr)
        *wire = text;
    ErrorInfo error;
    const auto parsed = parseServerMessage(text, error);
    REQUIRE(parsed.has_value());
    const auto* result = std::get_if<Result>(&*parsed);
    REQUIRE(result != nullptr);
    return *result;
}

Result failed(ErrorInfo info)
{
    Result result;
    result.requestId = 7;
    result.ok = false;
    result.error = std::move(info);
    return result;
}
} // namespace

TEST_CASE("ws334 codec: error args round trip in result.error", "[protocol][ws334]")
{
    SECTION("args and details travel apart")
    {
        ErrorInfo info{ErrorCode::LimitChannels, "Has alcanzado el límite de 4 canales de esta edición.",
                       R"({"used":4,"max":4})"};
        info.args = R"({"max":4})";
        std::string wire;
        const auto out = roundTripResult(failed(info), &wire);
        REQUIRE(out.error.has_value());
        CHECK(json::parse(out.error->args) == json{{"max", 4}});
        CHECK(json::parse(out.error->details) == json{{"used", 4}, {"max", 4}});
        CHECK(out.error->message == info.message);
        const auto written = json::parse(wire).at("data").at("error");
        CHECK(written.at("args") == json{{"max", 4}});
        CHECK(written.at("details") == json{{"used", 4}, {"max", 4}});
    }
    SECTION("an object with a form and a cause")
    {
        ErrorInfo info{ErrorCode::PluginLoadFailed, "No se pudo cargar Faulty: no acepta 2 canales a 96000 Hz", {}};
        info.args = R"({"plugin":"Faulty","cause":{"code":"plugin.rejected","args":{"count":2,"rate":96000}}})";
        const auto out = roundTripResult(failed(info));
        REQUIRE(out.error.has_value());
        CHECK(json::parse(out.error->args) == json::parse(info.args));
    }
    SECTION("an error without args does not write the field")
    {
        ErrorInfo info{ErrorCode::ProtocolBadMessage, "width debe ser 1 o 2", {}};
        std::string wire;
        const auto out = roundTripResult(failed(info), &wire);
        REQUIRE(out.error.has_value());
        CHECK(out.error->args.empty());
        CHECK_FALSE(json::parse(wire).at("data").at("error").contains("args"));
    }
    SECTION("args that is unreadable or not an object is not written")
    {
        for (const char* bad : {"[1,2]", "5", "\"texto\"", "{no es json"})
        {
            ErrorInfo info{ErrorCode::RoutingCycle, "ciclo", {}};
            info.args = bad;
            std::string wire;
            const auto out = roundTripResult(failed(info), &wire);
            REQUIRE(out.error.has_value());
            INFO(bad);
            CHECK(out.error->args.empty());
            CHECK_FALSE(json::parse(wire).at("data").at("error").contains("args"));
            CHECK(out.error->message == "ciclo");
        }
    }
}

TEST_CASE("ws334 codec: reading accepts args only as an object", "[protocol][ws334]")
{
    const auto parse = [](const std::string& errorJson)
    {
        const std::string text =
            R"({"type":"result","id":3,"data":{"ok":false,"revision":0,"error":)" + errorJson + "}}";
        ErrorInfo error;
        const auto parsed = parseServerMessage(text, error);
        REQUIRE(parsed.has_value());
        const auto* result = std::get_if<Result>(&*parsed);
        REQUIRE(result != nullptr);
        REQUIRE(result->error.has_value());
        return *result->error;
    };
    const auto good = parse(R"({"code":"routing.cycle","message":"ciclo","args":{"channel":"ch1"}})");
    CHECK(good.code == ErrorCode::RoutingCycle);
    CHECK(json::parse(good.args) == json{{"channel", "ch1"}});
    for (const char* bad : {R"([1])", R"("x")", "7", "null"})
    {
        const auto error = parse(std::string(R"({"code":"routing.cycle","message":"ciclo","args":)") + bad + "}");
        INFO(bad);
        CHECK(error.args.empty());
        CHECK(error.message == "ciclo");
        CHECK(error.code == ErrorCode::RoutingCycle);
    }
    CHECK(parse(R"({"code":"routing.cycle","message":"ciclo"})").args.empty()); // un cliente antiguo
}

TEST_CASE("ws334 codec: the handshake error carries args too", "[protocol][ws334]")
{
    ErrorMessage in;
    in.error = ErrorInfo{ErrorCode::LimitRemoteClients,
                         "Has alcanzado el límite de 1 clientes remotos de esta edición.", R"({"used":1,"max":1})"};
    in.error.args = R"({"max":1})";
    const auto text = serialize(ServerMessage{in});
    ErrorInfo error;
    const auto parsed = parseServerMessage(text, error);
    REQUIRE(parsed.has_value());
    const auto* message = std::get_if<ErrorMessage>(&*parsed);
    REQUIRE(message != nullptr);
    CHECK(json::parse(message->error.args) == json{{"max", 1}});
    CHECK(message->error.code == ErrorCode::LimitRemoteClients);
}
