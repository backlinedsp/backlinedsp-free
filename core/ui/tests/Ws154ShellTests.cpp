// WS-154: el modo ayuda dentro de la ventana principal (AppShell) sobre MockEngine, sin ventana. Esc sale del modo
// ayuda aunque el Rack no tenga el foco, y no se come la tecla cuando no hay modo ayuda (el resto de teclas sigue su
// camino). Nunca hay entrada simulada del sistema. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/KeyBridge.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct Rig
{
    Rig()
    {
        std::string error;
        REQUIRE(
            MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, kReferenceLimits, mock, error));
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(*mock, o);
        shell->setSize(1280, 760);
        shell->setTextFocusProbe([] { return false; });
        shell->refresh(now);
    }
    std::unique_ptr<MockEngine> mock;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws154 shell: Escape leaves the help mode and is not consumed otherwise",
                 "[ws154][shell]")
{
    Rig r;
    const juce::KeyPress esc(juce::KeyPress::escapeKey);
    CHECK_FALSE(r.shell->rack().helpMode());
    CHECK_FALSE(r.shell->keyPressed(esc)); // sin modo ayuda la tecla sigue su camino

    r.shell->rack().modeBar().helpButton().onClick();
    REQUIRE(r.shell->rack().helpMode());
    CHECK(r.shell->keyPressed(esc));
    CHECK_FALSE(r.shell->rack().helpMode());
    CHECK_FALSE(r.shell->rack().helpLayer().isVisible());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws154 shell: with a layer open, Escape leaves the help mode first and then closes the layer",
                 "[ws154][shell]")
{
    // WS-160: la ayuda ya funciona en las capas de la ventana, así que el primer Esc sale del modo ayuda (antes era de
    // la capa y el modo se quedaba) y el segundo cierra la capa.
    Rig r;
    r.shell->rack().setHelpMode(true);
    r.shell->openPairing();
    REQUIRE(r.shell->pairingVisible());
    CHECK(r.shell->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(r.shell->rack().helpMode());
    CHECK(r.shell->pairingVisible());
    (void)r.shell->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
    CHECK_FALSE(r.shell->pairingVisible());
    CHECK_FALSE(
        r.shell->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))); // sin modo ayuda ni capa: sigue su camino
}
