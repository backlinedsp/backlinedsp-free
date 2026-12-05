// WS-227: la vista Directo del escritorio se retira. Lógica pura, sin JUCE: la franja de modos queda con cinco
// entradas, las teclas 1 a 5 siguen y la 6 no hace nada, la paleta y las ayudas ya no hablan de Directo y una
// preferencia antigua que lo recordase se ignora sin error. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/ModeNav.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"
#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
KeyChord plain(Key k)
{
    return KeyChord{k, false, false, false};
}

bool mentionsDirecto(const std::string& text)
{
    return text.find("Directo") != std::string::npos || text.find("directo") != std::string::npos;
}
} // namespace

TEST_CASE("ws227 modes: the strip has five modes and Directo is not one of them", "[ws227][modenav]")
{
    CHECK(kModeCount == 5);
    CHECK(kModes.size() == 5);
    const std::string expected[] = {"Rack", "Cadena", "Cues", "Canales", "Mapping"};
    for (std::size_t i = 0; i < kModes.size(); ++i)
        CHECK(std::string(modeLabel(kModes[i])) == expected[i]);
    // Ni el nombre estable ni el alias antiguo llevan a ningun modo.
    CHECK_FALSE(modeFromKey("live").has_value());
    CHECK_FALSE(modeFromKey("directo").has_value());
    CHECK_FALSE(modeForDigit(6).has_value());
    CHECK_FALSE(modeFromIndex(5).has_value());
    for (const auto mode : kModes)
        CHECK(std::string(modeKey(mode)) != "live");
}

TEST_CASE("ws227 keys: 1 to 5 keep their modes and the 6 is not bound, with or without SHOW", "[ws227][keys]")
{
    const auto map = KeyMap::defaults();
    const KeyAction expected[] = {KeyAction::ShowRack, KeyAction::ShowChain, KeyAction::ShowCues,
                                  KeyAction::ShowChannels, KeyAction::ShowMapping};
    for (const bool show : {false, true})
    {
        KeyContext ctx;
        ctx.showMode = show;
        for (int digit = 1; digit <= 5; ++digit)
        {
            INFO("digit " << digit << " show " << show);
            CHECK(map.resolve(plain(digitKey(digit)), ctx).action == expected[digit - 1]);
        }
        CHECK_FALSE(map.resolve(plain(digitKey(6)), ctx).consumed());
        CHECK_FALSE(map.resolve(plain(digitKey(6)), ctx).run());
    }
    // Ninguna de las asignaciones por defecto apunta ya a una tecla 6.
    for (const auto& binding : map.bindings())
        CHECK_FALSE(binding.chord == plain(digitKey(6)));
}

TEST_CASE("ws227 palette: no command goes to Directo and no hint announces the key 6", "[ws227][palette]")
{
    for (const bool show : {false, true})
    {
        RackState state;
        state.showMode = show;
        ChannelView c;
        c.id = ChannelId{1};
        state.channels.push_back(c);
        const auto list = buildPaletteCommands(state, true, KeyMap::defaults());
        for (const auto& cmd : list)
        {
            INFO(cmd.title);
            CHECK_FALSE(mentionsDirecto(cmd.title));
            CHECK_FALSE(mentionsDirecto(cmd.alias));
            CHECK(cmd.hint != "6");
        }
    }
}

TEST_CASE("ws227 prefs: an old ui-prefs.json that remembered Directo loads without error", "[ws227][prefs]")
{
    const auto dir = std::filesystem::temp_directory_path() / ("ws227-prefs-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(dir);
    {
        // Las claves que pudo escribir una beta con Directo como ultimo modo (hoy ninguna se lee) y otras vigentes.
        std::ofstream out(dir / UiPrefs::kFileName, std::ios::trunc);
        out << R"({"density":"touch","lastMode":"live","mode":"live","view":"live","startMode":"live",)"
               R"("compactModeBar":true})";
    }
    UiPrefs prefs(dir);
    CHECK(prefs.load());
    REQUIRE(prefs.compactModeBar.has_value()); // lo vigente se conserva
    CHECK(*prefs.compactModeBar);
    REQUIRE(prefs.density.has_value());
    CHECK(*prefs.density == Density::Touch);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}
