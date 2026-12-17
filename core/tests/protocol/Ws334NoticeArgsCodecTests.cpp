// WS-334 (a1): `Notice::args` en el códec. Opcional: sólo se escribe si no está vacío y al leer sólo se acepta un
// objeto; otro tipo se ignora sin perder el resto del aviso. Nombres de TEST_CASE en ASCII (ctest/Windows).
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/protocol/Messages.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <string>

using namespace backlinedsp;

namespace
{
Notice roundTrip(const Notice& in, std::string* wire = nullptr)
{
    const auto text = serialize(ServerMessage{in});
    if (wire != nullptr)
        *wire = text;
    ErrorInfo error;
    const auto parsed = parseServerMessage(text, error);
    REQUIRE(parsed.has_value());
    const auto* notice = std::get_if<Notice>(&*parsed);
    REQUIRE(notice != nullptr);
    return *notice;
}
} // namespace

TEST_CASE("ws334 codec: notice args round trip", "[protocol][ws334]")
{
    SECTION("an empty object is written and read back")
    {
        Notice in{NoticeLevel::Warning, "engine.internalError", "El motor tuvo un error interno."};
        in.args = "{}";
        std::string wire;
        const auto out = roundTrip(in, &wire);
        CHECK(out.args == "{}");
        CHECK(nlohmann::json::parse(wire).at("data").contains("args"));
    }
    SECTION("an object with a cause")
    {
        Notice in{NoticeLevel::Error, "plugin.loadFailed", "No se pudo cargar Faulty: no acepta 2 canales a 96000 Hz."};
        in.args = R"({"plugin":"Faulty","cause":{"code":"plugin.rejected","args":{"count":2,"rate":96000}}})";
        const auto out = roundTrip(in);
        CHECK(nlohmann::json::parse(out.args) == nlohmann::json::parse(in.args));
        CHECK(out.message == in.message);
    }
    SECTION("a notice without args does not write the field")
    {
        Notice in{NoticeLevel::Info, "solo.cleared", "Solos liberados"};
        std::string wire;
        const auto out = roundTrip(in, &wire);
        CHECK(out.args.empty());
        CHECK_FALSE(nlohmann::json::parse(wire).at("data").contains("args"));
    }
    SECTION("args that is unreadable or not an object is not written")
    {
        for (const char* bad : {"[1,2]", "5", "\"texto\"", "{no es json"})
        {
            Notice in{NoticeLevel::Info, "plugin.noState", "hola"};
            in.args = bad;
            std::string wire;
            const auto out = roundTrip(in, &wire);
            INFO(bad);
            CHECK(out.args.empty());
            CHECK_FALSE(nlohmann::json::parse(wire).at("data").contains("args"));
        }
    }
    SECTION("args that is not an object is ignored without losing the notice")
    {
        const std::string wire =
            R"({"type":"notice","data":{"level":"warning","code":"plugin.noState","message":"hola","args":"texto"}})";
        ErrorInfo error;
        const auto parsed = parseServerMessage(wire, error);
        REQUIRE(parsed.has_value());
        const auto& notice = std::get<Notice>(*parsed);
        CHECK(notice.args.empty());
        CHECK(notice.code == "plugin.noState");
        CHECK(notice.message == "hola");
    }
}

TEST_CASE("ws334 codec: a text argument with quotes, backslash, braces and accents survives the round trip",
          "[protocol][ws334]")
{
    backlinedsp::i18n::resetForTests();
    const std::string name = "Vocal \"A\\B\" {count} {{x}} ñ ~ é";
    Notice in{NoticeLevel::Warning, "plugin.noState", name + " no entregó su estado: se conserva el último conocido."};
    in.args = nlohmann::json{{"plugin", name}}.dump();
    const auto out = roundTrip(in);
    CHECK(nlohmann::json::parse(out.args).at("plugin").get<std::string>() == name);
    CHECK(backlinedsp::i18n::trJson("engine.notice." + out.code, out.args) == out.message);
}
