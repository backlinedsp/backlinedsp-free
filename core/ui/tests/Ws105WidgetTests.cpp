// WS-105: Mayús+Intro abre la pantalla del plugin y la tecla Menú abre el menú de la tarjeta. Las teclas se prueban con
// KeyPress construidos en código: sin ventanas reales, sin dispositivos y sin entrada simulada del sistema. Nombres de
// TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/ChainStrip.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct Counters
{
    int activated = 0, menu = 0, opened = 0;
};

void wire(PluginCard& card, Counters& c)
{
    card.onActivate = [&] { ++c.activated; };
    card.onMenu = [&] { ++c.menu; };
    card.onOpenScreen = [&] { ++c.opened; };
}

juce::KeyPress shiftReturn()
{
    return {juce::KeyPress::returnKey, juce::ModifierKeys::shiftModifier, 0};
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws105 card: shift+return opens the plugin screen and does not toggle the panel",
                 "[ws105][card][keys]")
{
    PluginCard card;
    Counters c;
    wire(card, c);
    CHECK(card.keyPressed(shiftReturn()));
    CHECK(c.opened == 1);
    CHECK(c.activated == 0);
    CHECK(c.menu == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws105 card: plain return and space keep toggling the panel and never open the screen",
                 "[ws105][card][keys]")
{
    PluginCard card;
    Counters c;
    wire(card, c);
    CHECK(card.keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));
    CHECK(card.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
    CHECK(c.activated == 2);
    CHECK(c.opened == 0);
    // Ctrl+Intro no es un atajo de la tarjeta.
    CHECK_FALSE(card.keyPressed(juce::KeyPress(juce::KeyPress::returnKey, juce::ModifierKeys::ctrlModifier, 0)));
    CHECK(c.opened == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws105 card: the menu key opens the card menu like shift+F10", "[ws105][card][keys]")
{
    PluginCard card;
    Counters c;
    wire(card, c);
    CHECK(card.keyPressed(juce::KeyPress(PluginCard::menuKeyCode)));
    CHECK(c.menu == 1);
    CHECK(card.keyPressed(juce::KeyPress(juce::KeyPress::F10Key, juce::ModifierKeys::shiftModifier, 0)));
    CHECK(c.menu == 2);
    CHECK(c.activated == 0);
    CHECK(c.opened == 0);
    // Sin enlace con el menú no hay fallo.
    PluginCard bare;
    CHECK(bare.keyPressed(juce::KeyPress(PluginCard::menuKeyCode)));
}

TEST_CASE_METHOD(JuceFixture, "ws105 rack: in SHOW the menu key reaches the strip menu and the entries stay locked",
                 "[ws105][widgets][show]")
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    EditionLimits limits;
    limits.pluginInstances = EditionLimits::kUnlimited;
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, limits, engine, error));
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 700);
    REQUIRE(view.runAction("show:1") == "ok");

    auto& zone = view.column(1)->cards();
    const auto plugin = engine->state().channels[1].slots[0].id;
    auto* card = zone.cardFor(plugin);
    REQUIRE(card != nullptr);
    PluginId asked{};
    zone.onMenu = [&](PluginId id, juce::Component*) { asked = id; };
    CHECK(card->keyPressed(juce::KeyPress(PluginCard::menuKeyCode)));
    CHECK(asked == plugin);

    // Las entradas que el menú ofrece en SHOW son las de siempre: atenuadas y con «(bloqueado)».
    int dimmed = 0;
    for (const auto& e : slotMenuEntries(false, true))
        if (e.dimmed)
        {
            ++dimmed;
            CHECK(e.text.contains("(bloqueado)"));
        }
    CHECK(dimmed == 6);

    // Mayús+Intro llega a la zona y pide la pantalla del plugin también en SHOW (abrirla no cambia el rack).
    PluginId opened{};
    zone.onOpenScreen = [&](PluginId id) { opened = id; };
    CHECK(card->keyPressed(shiftReturn()));
    CHECK(opened == plugin);
}
