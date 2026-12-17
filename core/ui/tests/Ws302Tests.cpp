// WS-302: niveles fijos de ProtocolRackSource para capturas de test. Sin congelar, los accesores devuelven lo de
// siempre; congelado, la tabla; con std::nullopt, vuelve a lo de siempre. Y una guarda: nada del producto (core/ui/src
// y los ejecutables de cada edición) llama a `setFrozenLevels`. Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <sstream>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace fs = std::filesystem;

TEST_CASE("ws302 frozen levels: default, frozen table and back to default", "[ws302]")
{
    ProtocolRackSource source; // sin conexión: los niveles son los de «sin dato»
    const auto before = source.meters(ChannelId{3});
    REQUIRE(source.outputMeters().empty());
    REQUIRE_FALSE(source.pluginMeter(PluginId{1}).has_value());
    REQUIRE(source.cpuPercent() == 0.0f);

    FrozenLevels levels;
    levels.channel = [](ChannelId id)
    {
        ChannelMeters m;
        m.in.peakDb = -10.0f - static_cast<float>(id.value);
        m.in.rmsDb = -20.0f;
        m.out = m.in;
        return m;
    };
    levels.outputs = {MeterLevels{-6.0f, -12.0f}, MeterLevels{-7.0f, -13.0f}};
    levels.plugin = MeterLevels{-9.0f, -15.0f};
    levels.cpuPercent = 7.0f;
    source.setFrozenLevels(levels);

    CHECK(source.meters(ChannelId{3}).in.peakDb == Catch::Approx(-13.0f));
    CHECK(source.meters(ChannelId{3}).out.rmsDb == Catch::Approx(-20.0f));
    REQUIRE(source.outputMeters().size() == 2);
    CHECK(source.outputMeters()[1].peakDb == Catch::Approx(-7.0f));
    REQUIRE(source.pluginMeter(PluginId{99}).has_value());
    CHECK(source.pluginMeter(PluginId{99})->rmsDb == Catch::Approx(-15.0f));
    CHECK(source.cpuPercent() == Catch::Approx(7.0f));

    source.setFrozenLevels(std::nullopt);
    const auto after = source.meters(ChannelId{3});
    CHECK(after.in.peakDb == before.in.peakDb);
    CHECK(after.out.rmsDb == before.out.rmsDb);
    CHECK(source.outputMeters().empty());
    CHECK_FALSE(source.pluginMeter(PluginId{1}).has_value());
    CHECK(source.cpuPercent() == 0.0f);
}

namespace
{
fs::path repoRoot()
{
    return fs::path(BACKLINEDSP_TEST_FIXTURES_DIR).parent_path().parent_path().parent_path();
}

std::string readAll(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}
} // namespace

TEST_CASE("ws302 frozen levels: no product code calls setFrozenLevels", "[ws302]")
{
    const fs::path repo = repoRoot();
    const fs::path testsDir = (repo / "core" / "ui" / "tests").lexically_normal();
    int scanned = 0;
    std::string offenders;
    for (const char* dir : {"core", "free", "pro"})
    {
        const auto root = repo / dir;
        if (!fs::exists(root))
            continue;
        for (const auto& entry : fs::recursive_directory_iterator(root))
        {
            const auto ext = entry.path().extension().string();
            if (!entry.is_regular_file() || (ext != ".cpp" && ext != ".h" && ext != ".mm" && ext != ".hpp"))
                continue;
            const auto name = entry.path().filename();
            if (name == "ProtocolRackSource.cpp" || name == "ProtocolRackSource.h") // su declaración y su definición
                continue;
            const auto parent = entry.path().parent_path().lexically_normal();
            if (parent == testsDir) // el arnés de capturas y estas pruebas
                continue;
            ++scanned;
            if (readAll(entry.path()).find("setFrozenLevels") != std::string::npos)
                offenders += entry.path().string() + "\n";
        }
    }
    CHECK(scanned > 100);
    INFO("llaman a setFrozenLevels:\n" << offenders);
    CHECK(offenders.empty());
}

// C3: la tabla español -> inglés de la sesión de ejemplo está en el arnés de C++ (`kSessionNames`) y copiada en el
// script de Node (`NAMES_EN`). Las dos deben ser idénticas.
TEST_CASE("ws302 names: the C++ and the Node tables of session names are identical", "[ws302]")
{
    const auto repo = repoRoot();
    const auto cpp = readAll(repo / "core" / "ui" / "tests" / "Ws286Captures.cpp");
    const auto mjs = readAll(repo / "remote-ui" / "scripts" / "capture-ws286.mjs");

    const auto cppStart = cpp.find("kSessionNames[] = {");
    REQUIRE(cppStart != std::string::npos);
    const auto cppBlock = cpp.substr(cppStart, cpp.find("\n};", cppStart) - cppStart);
    std::map<std::string, std::string> fromCpp;
    const std::regex cppPair(R"re(\{"([^"]+)",\s*"([^"]+)"\})re");
    for (std::sregex_iterator it(cppBlock.begin(), cppBlock.end(), cppPair), end; it != end; ++it)
        fromCpp[(*it)[1]] = (*it)[2];

    const auto mjsStart = mjs.find("const NAMES_EN = {");
    REQUIRE(mjsStart != std::string::npos);
    const auto mjsBlock = mjs.substr(mjsStart, mjs.find("\n};", mjsStart) - mjsStart);
    std::map<std::string, std::string> fromMjs;
    const std::regex mjsPair(R"re('([^']+)':\s*'([^']+)')re");
    for (std::sregex_iterator it(mjsBlock.begin(), mjsBlock.end(), mjsPair), end; it != end; ++it)
        fromMjs[(*it)[1]] = (*it)[2];

    CHECK(fromCpp.size() >= 20);
    CHECK(fromCpp == fromMjs);
}
