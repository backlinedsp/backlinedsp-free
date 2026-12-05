// WS-229 (c): «Escuchar entrada» y «Escuchar sin plugin» con un clic. Un toque corto enciende y deja fijo, otro apaga;
// mantener 0,5 s o más es momentáneo (actúa mientras se aprieta); con teclado alterna. Se apaga solo al volver, cambiar
// de canal, cambiar de plugin (sólo «Escuchar sin plugin»), ocultar la pantalla, perder la conexión y quedar el canal
// sin plugins. Widgets JUCE sin ventana sobre MockEngine: nada en el escritorio, ninguna entrada simulada del sistema,
// ningún dispositivo; el umbral de 0,5 s se prueba con un reloj inyectado (nunca durmiendo). Nombres de TEST_CASE sólo
// ASCII; etiqueta [ws229].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/HoldButton.h"
#include "backlinedsp/ui/PanelSideColumns.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

/// 1 «Voz» [pl1, pl2], 2 «Bajo» [pl3].
SessionModel session()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}};
    auto bajo = makeChannel(2, "Bajo", 2, 2);
    bajo.chain = {PluginId{3}};
    s.channels = {voz, bajo};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Comp bajo")};
    s.nextId.ch = 3;
    s.nextId.pl = 4;
    return s;
}

struct Rig
{
    Rig()
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(true);
        engine->setInputListenPublished(true);
        engine->setPluginListenPublished(true);
        for (std::uint32_t n = 1; n <= 3; ++n)
            engine->setHasEditor(pl(n), true);
        RackViewOptions options;
        options.density = Density::Normal;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
        rack->setSize(1366, 768);
        rack->setVisible(true);
    }
    ~Rig()
    {
        if (rack)
            rack->floatingEditors().closeAll();
    }
    PluginScreen& open(std::uint32_t plugin)
    {
        rack->showPluginScreen(true, pl(plugin));
        REQUIRE(rack->pluginScreenVisible());
        return *rack->pluginScreen();
    }
    int inputOrders(bool on) const
    {
        int n = 0;
        for (const auto& o : engine->inputListenOrders())
            n += o.second == on ? 1 : 0;
        return n;
    }
    int pluginOrders(bool on) const
    {
        int n = 0;
        for (const auto& o : engine->pluginListenOrders())
            n += o.second == on ? 1 : 0;
        return n;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> p)
{
    const auto pf = p.toFloat();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pf, juce::ModifierKeys(), 0.0f, 0.0f,
                            0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), pf, juce::Time::getCurrentTime(), 1,
                            false);
}

void pump(int ms)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil(ms);
}

/// Reloj inyectable de un botón: `now` sólo avanza cuando la prueba lo dice.
struct FakeClock
{
    explicit FakeClock(HoldButton& b)
    {
        b.clock = [this] { return now; };
    }
    std::int64_t now = 1000;
};

/// Un contacto del ratón: abajo, `ms` de reloj, arriba.
void touch(HoldButton& b, FakeClock& clock, std::int64_t ms)
{
    b.mouseDown(mouseAt(b, {10, 10}));
    clock.now += ms;
    b.mouseUp(mouseAt(b, {10, 10}));
}
} // namespace

// ---- c-CA1: toque corto alterna, mantener es momentáneo, umbral con reloj inyectado
// ------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws229 widget: a short tap latches, another tap switches off, a long hold is momentary",
                 "[ws229][widget]")
{
    HoldButton b;
    b.setSize(120, 44);
    b.setLatching(true);
    FakeClock clock(b);
    int presses = 0, releases = 0;
    b.onPress = [&] { ++presses; };
    b.onRelease = [&] { ++releases; };

    touch(b, clock, 120); // toque corto: enciende y se queda
    CHECK(b.held());
    CHECK(b.latched());
    CHECK(presses == 1);
    CHECK(releases == 0);
    touch(b, clock, 90); // otro toque corto: apaga
    CHECK_FALSE(b.held());
    CHECK_FALSE(b.latched());
    CHECK(presses == 1);
    CHECK(releases == 1);

    b.mouseDown(mouseAt(b, {10, 10})); // mantener: actúa mientras se aprieta
    CHECK(b.held());
    clock.now += 800;
    b.mouseUp(mouseAt(b, {10, 10}));
    CHECK_FALSE(b.held()); // se apagó al soltar
    CHECK_FALSE(b.latched());
    CHECK(presses == 2);
    CHECK(releases == 2);

    touch(b, clock, 120); // y después de un momentáneo un toque corto vuelve a fijar
    CHECK(b.latched());
    // un mantener sobre un botón ya fijo lo apaga (es otro toque)
    touch(b, clock, 900);
    CHECK_FALSE(b.held());
    CHECK(releases == 3);
}

TEST_CASE_METHOD(JuceFixture, "ws229 widget: the threshold is 500 ms: 499 latches, 500 is momentary", "[ws229][widget]")
{
    HoldButton b;
    b.setSize(120, 44);
    b.setLatching(true);
    FakeClock clock(b);
    static_assert(HoldButton::kLongPressMs == 500);
    touch(b, clock, 499);
    CHECK(b.latched());
    b.release();
    touch(b, clock, 500);
    CHECK_FALSE(b.held());
    touch(b, clock, 501);
    CHECK_FALSE(b.held());
}

TEST_CASE_METHOD(JuceFixture, "ws229 widget: the keyboard toggles with Space or Enter and the key repeat does not",
                 "[ws229][widget]")
{
    HoldButton b;
    b.setSize(120, 44);
    b.setLatching(true);
    int presses = 0, releases = 0;
    b.onPress = [&] { ++presses; };
    b.onRelease = [&] { ++releases; };
    CHECK(b.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
    CHECK(b.latched());
    CHECK(b.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey))); // el auto-repetir de la tecla
    CHECK(b.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
    CHECK(b.latched());
    CHECK(presses == 1);
    CHECK(releases == 0);
    b.keyStateChanged(false); // la tecla se soltó (sin ninguna tecla abajo en las pruebas)
    CHECK(b.latched());       // soltar la tecla NO apaga: no hay momentáneo por teclado
    CHECK(b.keyPressed(juce::KeyPress(juce::KeyPress::returnKey))); // Intro alterna: apaga
    CHECK_FALSE(b.held());
    CHECK(presses == 1);
    CHECK(releases == 1);
    b.keyStateChanged(false);
    CHECK(b.keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));
    CHECK(b.latched());
}

// ---- c-CA3: robo de mouseUp, pérdida de foco y arrastre fuera del botón
// ------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws229 widget: when latched, a lost focus, mouse move or lost cause do not switch it off; momentary does",
    "[ws229][widget]")
{
    HoldButton b;
    b.setSize(120, 44);
    b.setLatching(true);
    FakeClock clock(b);
    int releases = 0;
    b.onRelease = [&] { ++releases; };
    touch(b, clock, 100);
    REQUIRE(b.latched());
    b.focusLost(juce::Component::FocusChangeType::focusChangedDirectly);
    CHECK(b.latched());
    b.mouseMove(mouseAt(b, {12, 10}));
    CHECK(b.latched());
    b.causeProbe = [] { return false; }; // ninguna causa física: fijo no depende de ninguna
    pump(700);
    CHECK(b.latched());
    CHECK(releases == 0);
    b.mouseUp(mouseAt(b, {12, 10})); // un mouseUp suelto (robado o tardío) tampoco apaga
    CHECK(b.latched());
    CHECK(releases == 0);
    b.release();
    CHECK(releases == 1);

    // momentáneo (contacto largo aún abajo): perder el foco suelta, una sola vez
    b.mouseDown(mouseAt(b, {10, 10}));
    clock.now += 900;
    b.focusLost(juce::Component::FocusChangeType::focusChangedDirectly);
    CHECK_FALSE(b.held());
    CHECK(releases == 2);
    b.mouseUp(mouseAt(b, {10, 10})); // el mouseUp tardío no repite la suelta
    CHECK(releases == 2);

    // momentáneo: el puntero ya no está capturado (movimiento sin botón) con el contacto largo
    b.mouseDown(mouseAt(b, {10, 10}));
    clock.now += 900;
    b.mouseMove(mouseAt(b, {12, 10}));
    CHECK_FALSE(b.held());
    CHECK(releases == 3);

    // la causa se pierde con un contacto corto: cuenta como soltar, o sea, fija; con uno largo, suelta
    b.mouseDown(mouseAt(b, {10, 10}));
    clock.now += 100;
    pump(700); // el vigilante ve que no hay botón abajo (sin ratón real en las pruebas)
    CHECK(b.latched());
    b.release();
    b.mouseDown(mouseAt(b, {10, 10}));
    clock.now += 900;
    pump(700);
    CHECK_FALSE(b.held());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws229 widget: hiding or disabling the button releases it and the others keep their behaviour",
                 "[ws229][widget]")
{
    HoldButton b;
    b.setSize(120, 44);
    b.setLatching(true);
    FakeClock clock(b);
    int releases = 0;
    b.onRelease = [&] { ++releases; };
    touch(b, clock, 100);
    REQUIRE(b.latched());
    b.setEnabled(false);
    CHECK_FALSE(b.held());
    CHECK(releases == 1);
    b.setEnabled(true);
    touch(b, clock, 100);
    REQUIRE(b.latched());
    b.setLatching(false); // cambiar de modo suelta lo que hubiera
    CHECK_FALSE(b.held());
    CHECK(releases == 2);
    // sin el modo fijo (el comportamiento de siempre) un toque corto es momentáneo
    b.mouseDown(mouseAt(b, {10, 10}));
    CHECK(b.held());
    b.mouseUp(mouseAt(b, {10, 10}));
    CHECK_FALSE(b.held());
    CHECK(releases == 3);
}

// ---- «Escuchar sin plugin»: un clic, renovación cada 500 ms, una sola suelta en cada causa de la lista 3a
// ---------------

TEST_CASE_METHOD(JuceFixture,
                 "ws229 widget: Listen without plugin latches, renews every 500 ms and one tap switches it off",
                 "[ws229][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& b = s.listenButton();
    REQUIRE(b.isVisible());
    FakeClock clock(b);
    touch(b, clock, 120);
    CHECK(b.latched());
    CHECK(s.listening());
    CHECK(r.pluginOrders(true) == 1);
    pump(1700);
    CHECK(r.pluginOrders(true) >= 1 + 3); // >= 3 renovaciones en 1,7 s con el botón soltado
    CHECK(r.pluginOrders(false) == 0);
    CHECK(b.latched());
    touch(b, clock, 120); // otro toque: apaga con UNA suelta
    CHECK_FALSE(s.listening());
    CHECK(r.pluginOrders(false) == 1);
    const int trues = r.pluginOrders(true);
    pump(1200);
    CHECK(r.pluginOrders(true) == trues); // el temporizador está parado
    CHECK(r.pluginOrders(false) == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws229 widget: Listen without plugin held for 0.5 s or more is momentary",
                 "[ws229][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& b = s.listenButton();
    FakeClock clock(b);
    b.mouseDown(mouseAt(b, {10, 10}));
    CHECK(s.listening());
    clock.now += 700;
    b.mouseUp(mouseAt(b, {10, 10}));
    CHECK_FALSE(s.listening());
    CHECK(r.pluginOrders(true) == 1);
    CHECK(r.pluginOrders(false) == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws229 widget: Listen without plugin switches itself off once on back, plugin or channel change, hide "
                 "and no plugins",
                 "[ws229][widget]")
{
    const auto latch = [](PluginScreen& s)
    {
        auto& b = s.listenButton();
        auto clock = std::make_shared<FakeClock>(b);
        touch(b, *clock, 100);
        b.clock = nullptr; // el reloj de la prueba muere con la lambda: nada debe llamarlo despues
        REQUIRE(s.listening());
    };
    {
        Rig r; // «Volver»
        auto& s = r.open(1);
        latch(s);
        s.close();
        CHECK_FALSE(s.listening());
        CHECK(r.pluginOrders(false) == 1);
    }
    {
        Rig r; // cambiar de plugin dentro del canal
        auto& s = r.open(1);
        latch(s);
        s.chainColumn().tapCard(1);
        REQUIRE(s.plugin() == pl(2));
        CHECK_FALSE(s.listening());
        CHECK(r.pluginOrders(false) == 1);
    }
    {
        Rig r; // cambiar de canal
        auto& s = r.open(1);
        latch(s);
        s.switchToChannel(ch(2));
        CHECK_FALSE(s.listening());
        CHECK(r.pluginOrders(false) == 1);
    }
    {
        Rig r; // ocultar la pantalla
        auto& s = r.open(1);
        latch(s);
        s.setVisible(false);
        CHECK_FALSE(s.listening());
        CHECK(r.pluginOrders(false) == 1);
        s.setVisible(true);
        CHECK(r.pluginOrders(false) == 1);
    }
    {
        Rig r; // el Rack se oculta (los hijos no reciben aviso): lo recoge el temporizador
        auto& s = r.open(1);
        latch(s);
        r.rack->setVisible(false);
        pump(1200);
        CHECK_FALSE(s.listening());
        CHECK(r.pluginOrders(false) == 1);
    }
    {
        Rig r; // perder la conexión: la época cambia y el motor ya soltó
        auto& s = r.open(1);
        latch(s);
        r.engine->simulateReconnect();
        pump(1200);
        CHECK_FALSE(s.listening());
        CHECK_FALSE(s.listenButton().held());
        const int trues = r.pluginOrders(true);
        pump(1000);
        CHECK(r.pluginOrders(true) == trues); // no se reanuda
    }
    {
        Rig r; // el canal se queda sin plugins
        auto& s = r.open(3);
        latch(s);
        REQUIRE(r.engine->removePlugin(pl(3)) == CommandResult::Ok);
        pump(1200);
        s.refresh();
        CHECK_FALSE(s.listening());
        CHECK_FALSE(s.listenButton().held());
        CHECK(r.pluginOrders(false) <= 1);
    }
}

// ---- «Escuchar entrada»
// ----------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws229 widget: Listen to input latches, renews every 500 ms and one tap switches it off",
                 "[ws229][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& b = s.inputStrip().listenButton();
    REQUIRE(s.inputStrip().listenShown());
    FakeClock clock(b);
    touch(b, clock, 120);
    CHECK(b.latched());
    CHECK(r.inputOrders(true) == 1);
    CHECK(r.engine->inputListenHeld(ch(1)));
    pump(1700);
    CHECK(r.inputOrders(true) >= 1 + 3);
    CHECK(r.inputOrders(false) == 0);
    s.refresh();
    CHECK(r.engine->state().channels[0].listenInput);
    touch(b, clock, 120);
    CHECK_FALSE(b.held());
    CHECK(r.inputOrders(false) == 1);
    CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
    const int trues = r.inputOrders(true);
    pump(1200);
    CHECK(r.inputOrders(true) == trues);
    CHECK(r.inputOrders(false) == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws229 widget: Listen to input held for 0.5 s or more is momentary", "[ws229][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& b = s.inputStrip().listenButton();
    FakeClock clock(b);
    b.mouseDown(mouseAt(b, {10, 10}));
    CHECK(r.engine->inputListenHeld(ch(1)));
    clock.now += 600;
    b.mouseUp(mouseAt(b, {10, 10}));
    CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
    CHECK(r.inputOrders(true) == 1);
    CHECK(r.inputOrders(false) == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws229 widget: Listen to input follows a plugin change in the same channel and ends on back, channel, "
                 "hide, connection",
                 "[ws229][widget]")
{
    const auto latch = [](PluginScreen& s)
    {
        auto& b = s.inputStrip().listenButton();
        auto clock = std::make_shared<FakeClock>(b);
        touch(b, *clock, 100);
        b.clock = nullptr; // el reloj de la prueba muere con la lambda: nada debe llamarlo despues
        REQUIRE(b.latched());
    };
    {
        Rig r; // cambiar de plugin del MISMO canal: sigue encendida y renovando (antes se apagaba)
        auto& s = r.open(1);
        latch(s);
        s.chainColumn().tapCard(1);
        REQUIRE(s.plugin() == pl(2));
        CHECK(s.inputStrip().listenButton().latched());
        CHECK(r.inputOrders(false) == 0);
        const int trues = r.inputOrders(true);
        pump(1200);
        CHECK(r.inputOrders(true) >= trues + 2);
        CHECK(r.inputOrders(false) == 0);
    }
    {
        Rig r; // «Volver»
        auto& s = r.open(1);
        latch(s);
        s.close();
        CHECK(r.inputOrders(false) == 1);
        CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
    }
    {
        Rig r; // cambiar de canal
        auto& s = r.open(1);
        latch(s);
        s.switchToChannel(ch(2));
        CHECK(r.inputOrders(false) == 1);
        CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
        CHECK_FALSE(s.inputStrip().listenButton().held());
    }
    {
        Rig r; // ocultar la pantalla
        auto& s = r.open(1);
        latch(s);
        s.setVisible(false);
        CHECK(r.inputOrders(false) == 1);
    }
    {
        Rig r; // perder la conexión
        auto& s = r.open(1);
        latch(s);
        r.engine->simulateReconnect();
        pump(1200);
        CHECK_FALSE(s.inputStrip().listenButton().held());
        const int trues = r.inputOrders(true);
        pump(1000);
        CHECK(r.inputOrders(true) == trues);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws229 widget: both listen buttons can be on at once and each switches off on its own",
                 "[ws229][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& in = s.inputStrip().listenButton();
    auto& pluginBtn = s.listenButton();
    FakeClock c1(in), c2(pluginBtn);
    touch(in, c1, 100);
    touch(pluginBtn, c2, 100);
    CHECK(in.latched());
    CHECK(pluginBtn.latched());
    const int inTrues = r.inputOrders(true), plTrues = r.pluginOrders(true);
    pump(1200);
    CHECK(r.inputOrders(true) >= inTrues + 2); // los dos siguen renovando
    CHECK(r.pluginOrders(true) >= plTrues + 2);
    touch(in, c1, 100); // apagar uno no apaga el otro
    CHECK_FALSE(in.held());
    CHECK(pluginBtn.latched());
    const int plAfter = r.pluginOrders(true);
    pump(1200);
    CHECK(r.pluginOrders(true) >= plAfter + 2);
    CHECK(r.inputOrders(false) == 1);
    CHECK(r.pluginOrders(false) == 0);
    s.close(); // y cerrar suelta lo que quede, una vez
    CHECK(r.pluginOrders(false) == 1);
    CHECK(r.inputOrders(false) == 1);
}

// ---- c-CA4: textos
// ---------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws229 widget: the accessible names and the help say tap to toggle, hold to listen only while pressing",
    "[ws229][widget]")
{
    Rig r;
    auto& s = r.open(1);
    const juce::String hint =
        juce::String::fromUTF8("pulsa para encender o apagar; mantén para escuchar sólo mientras aprietas");
    CHECK(s.listenButton().getTitle().contains(hint));
    CHECK(s.inputStrip().listenButton().getTitle().contains(hint));
    CHECK(s.listenButton().latching());
    CHECK(s.inputStrip().listenButton().latching());
    for (const char* id : {"plugin.listen", "panel.input-listen"})
    {
        const auto* entry = help::find(id);
        REQUIRE(entry != nullptr);
        INFO(id);
        CHECK(std::string(entry->text).size() <= 320);
        CHECK(juce::String::fromUTF8(entry->text.data(), static_cast<int>(entry->text.size()))
                  .contains(juce::String::fromUTF8("mantén para escuchar sólo mientras aprietas")));
    }
}

// ---- Defecto hallado en la revisión (SIGSEGV intermitente): cambiar de canal con «Escuchar entrada» encendida soltaba
// la escucha DENTRO de `PluginScreen::refresh()` (via `PanelInputStrip::setChannel`), y la orden reentraba en
// `refresh()` con el estado a medio actualizar. Determinista: en el instante de la suelta la pantalla aun debe estar en
// el plugin anterior.
TEST_CASE_METHOD(JuceFixture,
                 "ws229 widget: switching channel releases the input listen before the screen state changes",
                 "[ws229][widget][reentrancy]")
{
    for (const bool toEmptyChannel : {false, true})
    {
        Rig r;
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        b.press();
        REQUIRE(b.held());
        PluginId pluginAtRelease{99};
        int releases = 0;
        const auto previous = s.inputStrip().onListen;
        s.inputStrip().onListen = [&](ChannelId channel, bool on)
        {
            if (!on)
            {
                ++releases;
                pluginAtRelease = s.plugin(); // el estado que ve la pantalla en el momento de la suelta
            }
            previous(channel, on);
        };
        if (toEmptyChannel)
            s.showEmptyChannel(ch(2) /* otro canal */);
        else
            REQUIRE(s.switchToChannel(ch(2)));
        CHECK(releases == 1);
        if (!toEmptyChannel)
            CHECK(pluginAtRelease == pl(1)); // antes del arreglo: pl3 (ya dentro de refresh con el estado nuevo)
        CHECK_FALSE(b.held());
        CHECK(r.inputOrders(false) == 1);
    }
}

// ---- QA (WS-229): la copia de la vista del canal en `refreshChannelColumn`, determinista
// ---------------------------------- `MockEngine::setPoisonReplacedState(true)` deja los canales ANTIGUOS envenenados
// al reasignar el estado: quien use una referencia a `state().channels[i]` tomada antes de una orden que reasigna el
// estado lee veneno SIEMPRE. Aqui el plugin se mueve a otro canal con «Escuchar entrada» encendida:
// `PanelInputStrip::setChannel` suelta la escucha (orden que reasigna el estado) con la vista del canal nuevo como
// argumento.
TEST_CASE_METHOD(JuceFixture,
                 "ws229 widget: refreshChannelColumn does not use a channel reference across the release order",
                 "[ws229][widget][reentrancy]")
{
    Rig r;
    r.engine->setPoisonReplacedState(true);
    auto& s = r.open(1);
    auto& b = s.inputStrip().listenButton();
    b.press();
    REQUIRE(b.held());
    REQUIRE(r.engine->movePlugin(pl(1), ch(2), 0) == CommandResult::Ok); // el oyente del motor refresca la pantalla
    // (sin llamar a refresh() otra vez: lo que dejo el refresco del oyente es lo que se comprueba)
    CHECK(s.state().channel == ch(2));
    CHECK(s.inputStrip().channel() == ch(2)); // con la referencia vieja seria el id envenenado (57005)
    CHECK(s.channelColumn().channel() == ch(2));
    CHECK_FALSE(b.held());
    CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
    CHECK(r.inputOrders(false) == 1);
}

// ---- QA (WS-229): `HoldButton::enablementChanged()` es nuevo: deshabilitar un boton pulsado lo suelta, tambien sin
// modo fijo ---- Los unicos usos de `HoldButton` en el producto (PluginScreen y PanelInputStrip) son fijos; en ambos el
// boton se deshabilita cuando el canal o el plugin dejan de existir, y una escucha pegada en un boton inerte seria peor
// que soltarla.
TEST_CASE_METHOD(JuceFixture,
                 "ws229 widget: disabling a held HoldButton releases it once, also without the latching mode",
                 "[ws229][widget]")
{
    HoldButton b;
    b.setSize(120, 44);
    int presses = 0, releases = 0;
    b.onPress = [&] { ++presses; };
    b.onRelease = [&] { ++releases; };
    b.press();
    REQUIRE(b.held());
    b.setEnabled(false);
    CHECK_FALSE(b.held());
    CHECK(releases == 1);
    b.setEnabled(false); // repetir no vuelve a soltar
    CHECK(releases == 1);
    b.setEnabled(true);
    b.press(); // y el modo de siempre (sin fijo) sigue igual: momentaneo con mouseDown / mouseUp
    b.release();
    CHECK(presses == 2);
    CHECK(releases == 2);
    CHECK_FALSE(b.latching());
}
