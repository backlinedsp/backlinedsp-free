// Tests de WS-195 (parte a): los campos nuevos de la sesión empiezan vacíos y no cambian lo que se escribe; la sesión
// de hoy con todo lo conocido vuelve a salir byte a byte; eraseUnknownKey. Nombres de test en ASCII.

#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/session/SessionIo.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;
using namespace backlinedsp;

namespace
{
std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}
} // namespace

TEST_CASE("ws195a golden session with everything known is rewritten byte for byte", "[ws195][ws195a][session]")
{
    // El golden es la salida de `session.save` del motor EMPAQUETADO de la beta.20 (main antes de WS-195), no del
    // actual: audio con input/output, plugins con ref.path, state y
    // params (ausentes en la maquina: missing), bus group, outBus, envio con from, nodos, routing, inputGainDb,
    // latencyBudgetMs, control con todas las acciones y osc, cues con trigger, color, plugins y sends, nextId.nd.
    const auto golden = readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-golden-known.backline");
    REQUIRE_FALSE(golden.empty());
    const auto parsed = parseSession(golden);
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.issues.empty());
    CHECK(serializeSession(*parsed.session) == golden);
    // Dos vueltas dan lo mismo (la lectura no deja estado que cambie la segunda escritura).
    const auto again = parseSession(serializeSession(*parsed.session));
    REQUIRE(again.session.has_value());
    CHECK(serializeSession(*again.session) == golden);
}

TEST_CASE("ws195a golden of a loaded session leaves every new field empty", "[ws195][ws195a][session]")
{
    const auto parsed = parseSession(readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-golden-known.backline"));
    REQUIRE(parsed.session.has_value());
    const auto& session = *parsed.session;
    CHECK(session.audio.unknown.empty());
    CHECK(session.audio.deviceHintUnknown.empty());
    CHECK(session.nextIdUnknown.empty());
    CHECK(session.control.unknown.empty());
    CHECK(session.control.oscUnknown.empty());
    CHECK(session.control.foreignBindings.empty());
    for (const auto& binding : session.control.bindings)
    {
        CHECK(binding.unknown.empty());
        CHECK(binding.actionUnknown.empty());
    }
    for (const auto& channel : session.channels)
        CHECK(channel.foreign == ForeignRouting{});
    for (const auto& plugin : session.plugins)
        CHECK(plugin.refUnknown.empty());
}

TEST_CASE("ws195a new fields do not change the default control map", "[ws195][ws195a][control]")
{
    ControlMap map;
    CHECK(isDefault(map));
    map.unknown = "{\"vc\":1}";
    CHECK_FALSE(isDefault(map));
    map = {};
    map.foreignBindings.push_back("{}");
    CHECK_FALSE(isDefault(map));
}

TEST_CASE("ws195a eraseUnknownKey removes a key and keeps the order of the others", "[ws195][ws195a][session]")
{
    UnknownKeys unknown = R"({"zeta":1,"alfa":{"x":2},"medio":"m"})";
    eraseUnknownKey(unknown, "alfa");
    CHECK(unknown == R"({"zeta":1,"medio":"m"})");
    eraseUnknownKey(unknown, "zeta");
    CHECK(unknown == R"({"medio":"m"})");
}

TEST_CASE("ws195a eraseUnknownKey leaves the text empty when the last key goes", "[ws195][ws195a][session]")
{
    UnknownKeys unknown = R"({"solo":true})";
    eraseUnknownKey(unknown, "solo");
    CHECK(unknown.empty());
}

TEST_CASE("ws195a eraseUnknownKey does nothing with a missing key, empty text or a non object",
          "[ws195][ws195a][session]")
{
    UnknownKeys unknown = R"({"a":1})";
    eraseUnknownKey(unknown, "b");
    CHECK(unknown == R"({"a":1})");

    UnknownKeys empty;
    eraseUnknownKey(empty, "a");
    CHECK(empty.empty());

    UnknownKeys list = "[1,2]";
    eraseUnknownKey(list, "a");
    CHECK(list == "[1,2]");

    UnknownKeys garbage = "no es json";
    eraseUnknownKey(garbage, "a");
    CHECK(garbage == "no es json");
}
