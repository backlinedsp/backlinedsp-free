// WS-227: demostración de uso real, sin ventana ni entrada del sistema. Recorre la franja con las cinco acciones (clic
// en el botón de cada modo) y las teclas 1 a 6 por AppShell::keyPressed, e imprime el estado resultante tras cada paso.
// La tecla 6 no cambia nada. Además, `view:live` vuelve al Rack desde cualquier modo. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/KeyBridge.h"
#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <iostream>
#include <memory>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct Shell
{
    Shell()
    {
        std::string error;
        REQUIRE(
            MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, EditionLimits::unlimited(), mock, error));
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(*mock, o);
        shell->setSize(1366, 768);
        shell->setTextFocusProbe([] { return false; });
        shell->refresh(0);
    }
    bool digit(int n)
    {
        return shell->keyPressed(keyPressFromChord(KeyChord{digitKey(n), false, false, false}));
    }
    RackView& rack()
    {
        return shell->rack();
    }
    std::string state(const char* step)
    {
        int toggled = 0;
        std::string lit;
        for (const auto m : kModes)
            if (rack().modeBar().modeButton(m).isToggled())
            {
                ++toggled;
                lit = modeLabel(m);
            }
        return std::string(step) + " -> modo=" + modeLabel(rack().currentMode()) + " resaltado=" + lit + " (" +
               std::to_string(toggled) + ") botones=" + std::to_string(kModes.size());
    }
    std::unique_ptr<MockEngine> mock;
    std::unique_ptr<AppShell> shell;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws227 shell: walk the strip with the five actions and the key 6 does nothing",
                 "[ws227][shell][demo]")
{
    Shell s;
    std::cout << "WS-227 demostracion (offscreen, MockEngine)\n" << s.state("arranque") << "\n";
    CHECK(s.rack().currentMode() == Mode::Rack);
    for (const auto m : kModes)
    {
        s.rack().modeBar().modeButton(m).onClick();
        std::cout << s.state((std::string("clic ") + modeLabel(m)).c_str()) << "\n";
        CHECK(s.rack().currentMode() == m);
        // La tecla 6 no cambia nada ni se consume.
        const bool consumed = s.digit(6);
        std::cout << s.state("  tecla 6") << " consumida=" << (consumed ? "si" : "no") << "\n";
        CHECK_FALSE(consumed);
        CHECK(s.rack().currentMode() == m);
    }
    for (int n = 1; n <= 5; ++n)
    {
        CHECK(s.digit(n));
        std::cout << s.state((std::string("tecla ") + std::to_string(n)).c_str()) << "\n";
        CHECK(s.rack().currentMode() == kModes[static_cast<std::size_t>(n - 1)]);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws227 shell: view live returns to the Rack from any mode", "[ws227][shell][actions]")
{
    for (const auto m : {Mode::Chain, Mode::Cues, Mode::Channels, Mode::Mapping})
    {
        Shell s;
        s.rack().modeBar().modeButton(m).onClick();
        REQUIRE(s.rack().currentMode() == m);
        INFO(modeLabel(m));
        CHECK(s.rack().runAction("view:live") == "ok");
        CHECK(s.rack().currentMode() == Mode::Rack);
        CHECK(s.rack().rackVisible());
        CHECK_FALSE(s.rack().mappingVisible());
        CHECK_FALSE(s.rack().chainVisible());
        CHECK_FALSE(s.rack().snapshotsVisible());
        CHECK_FALSE(s.rack().channelsVisible());
    }
}
