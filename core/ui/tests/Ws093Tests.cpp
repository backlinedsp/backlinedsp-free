// WS-093: preferencia «Reducir movimiento» (UiPrefs y resolveAppearance). Lógica pura, sin JUCE ni ventanas. Nombres de
// TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace fs = std::filesystem;

namespace
{
fs::path freshDir(const char* tag)
{
    const auto dir =
        fs::temp_directory_path() / (std::string("ws093-") + tag + "-" +
                                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir);
    return dir;
}
} // namespace

TEST_CASE("ws093 prefs: reduce motion is off by default and resolveAppearance leaves it off", "[ws093][prefs]")
{
    CHECK_FALSE(Appearance{}.reduceMotion);
    CHECK_FALSE(resolveAppearance({}, UiPrefs{}).reduceMotion);
    UiPrefs prefs;
    CHECK_FALSE(prefs.reduceMotion.has_value());
}

TEST_CASE("ws093 prefs: reduce motion persists across save and load and survives other preferences", "[ws093][prefs]")
{
    const auto dir = freshDir("persist");
    {
        UiPrefs prefs(dir);
        prefs.reduceMotion = true;
        prefs.density = Density::Touch; // otra preferencia conviviendo en el mismo archivo
        REQUIRE(prefs.save());
    }
    {
        UiPrefs loaded(dir);
        REQUIRE(loaded.load());
        REQUIRE(loaded.reduceMotion.has_value());
        CHECK(*loaded.reduceMotion);
        CHECK(resolveAppearance({}, loaded).reduceMotion);
        CHECK(resolveAppearance({}, loaded).density == Density::Touch);
        loaded.reduceMotion = false;
        REQUIRE(loaded.save());
    }
    UiPrefs again(dir);
    REQUIRE(again.load());
    REQUIRE(again.reduceMotion.has_value());
    CHECK_FALSE(*again.reduceMotion);
    CHECK_FALSE(resolveAppearance({}, again).reduceMotion);

    // Un valor que no es booleano se ignora (sin preferencia = apagado).
    {
        std::ofstream(UiPrefs(dir).file(), std::ios::binary) << R"({"version":1,"reduceMotion":"si"})";
        UiPrefs bad(dir);
        REQUIRE(bad.load());
        CHECK_FALSE(bad.reduceMotion.has_value());
        CHECK_FALSE(resolveAppearance({}, bad).reduceMotion);
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
}
