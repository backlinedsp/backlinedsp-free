// WS-114 (b), ADR-0012 invariante 1: paridad de las tres listas de lo que el modo SHOW bloquea. Este es el lado del
// motor: la barrera real (`core/src/engine/ShowMode.h`, que responde `show.locked`) contra la lista común
// `fixtures/show-policy-parity.json`. Los otros dos lados leen el mismo archivo: la UI de escritorio
// (core/ui/tests/Ws114Tests.cpp, ShowModePolicy.h) y el remoto (remote-ui/tests/showpolicy.test.ts, showPolicy.ts).
// Un comando nuevo del protocolo entra a la vez en las tres listas y en el fixture. ASCII en los nombres (ctest).

#include "backlinedsp/protocol/Codec.h"
#include "engine/ShowMode.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <set>
#include <string>

using namespace backlinedsp;
using json = nlohmann::json;

namespace
{
json loadParity()
{
    const auto path = std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "show-policy-parity.json";
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    return json::parse(in);
}
} // namespace

TEST_CASE("ws114 parity: the engine SHOW barrier agrees with the common list", "[protocol][ws114][show]")
{
    const auto parity = loadParity();
    const auto& commands = parity.at("commands");
    REQUIRE(commands.size() >= 60);
    std::set<std::string> types;
    int locked = 0;
    for (const auto& entry : commands)
    {
        const auto type = entry.at("type").get<std::string>();
        const bool expected = entry.at("locked").get<bool>();
        const json message = {{"type", type}, {"id", 1}, {"data", entry.at("data")}};
        INFO(message.dump());
        ErrorInfo error;
        const auto parsed = parseClientMessage(message.dump(), error);
        REQUIRE(parsed.has_value());
        const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
        REQUIRE(envelope != nullptr);
        CHECK(std::string(commandType(envelope->command)) == type);
        CHECK(isLockedByShowMode(envelope->command) == expected);
        types.insert(type);
        locked += expected ? 1 : 0;
    }
    CHECK(types.size() >= 60);
    CHECK(locked >= 25);
}

TEST_CASE("ws114 parity: show.set, panic.set and the continuous controls are never locked", "[protocol][ws114][show]")
{
    // Invariante 3: pánico, recall y los controles continuos funcionan en todos los modos y con SHOW.
    for (const char* type : {"panic.set", "show.set", "snapshot.recall", "param.set", "plugin.bypass", "channel.solo",
                             "editor.hide", "editor.show", "meters.subscribe", "meters.unsubscribe"})
    {
        const auto parity = loadParity();
        bool found = false;
        for (const auto& entry : parity.at("commands"))
            if (entry.at("type") == type)
            {
                found = true;
                CHECK_FALSE(entry.at("locked").get<bool>());
            }
        INFO(type);
        CHECK(found);
    }
}
