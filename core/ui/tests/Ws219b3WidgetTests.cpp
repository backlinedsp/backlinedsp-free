// WS-219 (b3): botón «Escuchar entrada» bajo el fader de entrada de la pantalla de plugin, sobre el Rack completo con
// MockEngine (widgets JUCE sin ventana: nada en el escritorio, ninguna entrada simulada, ningún dispositivo). Cubre la
// geometría (bajo el fader, del alto de la «M», con los tres tamaños de la parte a, Normal y Táctil), que es momentáneo
// (`press()` / `release()` y el orden real de eventos de JUCE; una sola suelta al soltar, ocultar, cambiar de plugin o
// de canal, cerrar y perder el foco con la tecla mantenida), el estado (sólo se enciende con `listenInput`, también el
// de otro cliente; la entrada que no se oye no la enciende), SHOW, buses, un motor sin la clave y el nombre y la ayuda.
// Nombres de TEST_CASE sólo ASCII; etiqueta [ws219b3].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PanelSideColumns.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"

#include <catch2/catch_test_macros.hpp>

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

/// 1 «Voz» [pl1, pl2], 2 «Bajo» [pl3], 3 «Bus FX» (bus) [pl4].
SessionModel session()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}};
    auto bajo = makeChannel(2, "Bajo", 2, 2);
    bajo.chain = {PluginId{3}};
    auto bus = makeChannel(3, "Bus FX", 0, 1);
    bus.kind = ChannelKind::Bus;
    bus.chain = {PluginId{4}};
    s.channels = {voz, bajo, bus};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Comp bajo"),
                 makePlugin(4, "Reverb")};
    s.nextId.ch = 4;
    s.nextId.pl = 5;
    return s;
}

struct Rig
{
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768, bool published = true,
                 bool autoOpen = false, int naturalW = 600)
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(true);
        engine->setInputListenPublished(published);
        for (std::uint32_t n = 1; n <= 4; ++n)
        {
            engine->setHasEditor(pl(n), true);
            engine->setEditorNaturalSize(pl(n), naturalW, 536);
        }
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->onPluginScreenCreated = [autoOpen](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(autoOpen);
        };
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: sólo la marca de visibilidad que mira el temporizador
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
    /// Cuántas órdenes `true` y `false` recibió el motor simulado.
    int orders(bool on) const
    {
        int n = 0;
        for (const auto& o : engine->inputListenOrders())
            n += o.second == on ? 1 : 0;
        return n;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

bool disjoint(const juce::Rectangle<int>& a, const juce::Rectangle<int>& b)
{
    return !a.intersects(b);
}

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> p, int clicks = 1, bool dragged = false)
{
    const auto pf = p.toFloat();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pf, juce::ModifierKeys(), 0.0f, 0.0f,
                            0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), pf, juce::Time::getCurrentTime(),
                            clicks, dragged);
}

/// WS-229 (c): reloj inyectado de un HoldButton (el umbral de 0,5 s entre «toque» y «mantener» no se prueba durmiendo).
struct FakeClock
{
    explicit FakeClock(HoldButton& b)
    {
        b.clock = [this] { return now; };
    }
    std::int64_t now = 1000;
};
} // namespace

// ---- b3-CA1: geometría ----------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws219b3 widget: the button sits under the input fader with the height of the M, in every size",
                 "[ws219b3][widget][audit]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (int size = 0; size < 3; ++size)
        {
            Rig r(d, 1366, d == Density::Touch ? 900 : 768);
            auto& s = r.open(1);
            s.setFaderSizes(size, size);
            INFO("densidad " << static_cast<int>(d) << " tamano " << size);
            auto& strip = s.inputStrip();
            auto& col = s.channelColumn();
            const auto lm = layoutFor(d, currentTextScale());
            REQUIRE(strip.listenShown());
            auto& b = strip.listenButton();
            CHECK(b.getHeight() == lm.ctl);
            CHECK(b.getHeight() == col.muteToggle().getHeight()); // el alto de la «M»
            CHECK(b.getWidth() >= lm.ctl);
            CHECK(b.getY() >= strip.fader().getBottom());                           // bajo el fader
            CHECK(strip.getY() + b.getY() == col.getY() + col.muteToggle().getY()); // a la altura de la «M»
            CHECK(strip.getLocalBounds().contains(b.getBounds()));
            CHECK(disjoint(b.getBounds(), strip.fader().getBounds()));
            CHECK(disjoint(b.getBounds(), strip.meter().getBounds()));
            CHECK(disjoint(b.getBounds(), strip.captionButton().getBounds()));
            // el fader sigue acabando a la par que el de la columna derecha y el hueco del editor no cambia (parte a)
            CHECK(strip.fader().getBottom() + strip.getY() == col.fader().getBottom() + col.getY());
            const int strips[3] = {68, 96, 128}, touchStrips[3] = {82, 110, 140};
            CHECK(s.inputStripBounds().getWidth() == (d == Density::Touch ? touchStrips[size] : strips[size]));
            // con el tamaño de serie en Normal 1366 el hueco es el de siempre
            if (size == 0 && d == Density::Normal)
                CHECK(s.bodyBounds().getWidth() == 962);
            // el botón recibe el toque en toda su superficie (el fader no la invade)
            CHECK(s.getComponentAt(s.getLocalPoint(&strip, b.getBounds().getCentre())) == &b);
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws219b3 widget: it is absent with the strip folded, without the key and with the gains unknown",
                 "[ws219b3][widget]")
{
    {
        Rig r;
        auto& s = r.open(1);
        REQUIRE(s.inputStrip().listenShown());
        s.setSideCollapsed(true); // la franja se pliega con la cadena
        CHECK_FALSE(s.inputStrip().isVisible());
        CHECK_FALSE(s.inputStrip().listenShown());
        s.setSideCollapsed(false);
        CHECK(s.inputStrip().listenShown());
    }
    {
        Rig r(Density::Normal, 1366, 768, false); // un motor anterior: el hueco queda vacío
        auto& s = r.open(1);
        REQUIRE(s.inputStripShown());
        CHECK_FALSE(s.inputStrip().listenShown());
        CHECK(s.inputStrip().listenButton().getBounds().getWidth() > 0); // el plano lo reserva, pero no se ve
        CHECK(r.engine->inputListenOrders().empty());
    }
}

// ---- b3-CA2: momentáneo ---------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws219b3 widget: press and release send one true and one false, in the real event order",
                 "[ws219b3][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& b = s.inputStrip().listenButton();
    // WS-229 (c): antes, cualquier toque era momentáneo; ahora lo es mantener 0,5 s o más (un toque corto fija: ver
    // [ws229]). Este caso conserva lo que protegía (una orden `true`, ninguna extra al arrastrar, una `false`) con un
    // contacto largo de reloj inyectado.
    FakeClock clock(b);
    // el orden real de JUCE: mouseDown, mouseDrag..., mouseUp
    b.mouseDown(mouseAt(b, {10, 10}));
    CHECK(b.held());
    CHECK(r.orders(true) == 1);
    CHECK(r.engine->inputListenHeld(ch(1)));
    CHECK(r.engine->state().channels[0].listenInput); // el estado publicado la enciende
    s.refresh();
    CHECK(b.isVisible());
    b.mouseDrag(mouseAt(b, {12, 10}, 1, true));
    CHECK(r.orders(true) == 1); // arrastrar dentro no manda nada más
    clock.now += 700;           // contacto de más de 0,5 s: momentáneo
    b.mouseUp(mouseAt(b, {12, 10}, 1, true));
    CHECK_FALSE(b.held());
    CHECK(r.orders(false) == 1);
    CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
    b.mouseUp(mouseAt(b, {12, 10})); // un mouseUp suelto no repite la suelta
    CHECK(r.orders(false) == 1);
    // por la API del componente
    b.press();
    b.press(); // pulsar dos veces no duplica
    CHECK(r.orders(true) == 2);
    b.release();
    b.release();
    CHECK(r.orders(false) == 2);
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws219b3 widget: it is released exactly once on hiding, changing plugin or channel, closing and losing focus",
    "[ws219b3][widget]")
{
    {
        Rig r; // ocultar la pantalla
        auto& s = r.open(1);
        s.inputStrip().listenButton().press();
        REQUIRE(r.orders(true) == 1);
        s.setVisible(false);
        CHECK(r.orders(false) == 1);
        s.setVisible(true);
        CHECK(r.orders(false) == 1);
    }
    {
        Rig r; // WS-229 (c): cambiar de plugin del MISMO canal ya no la suelta (antes sí); «Escuchar entrada» es del
               // canal
        auto& s = r.open(1);
        s.inputStrip().listenButton().press();
        s.chainColumn().tapCard(1);
        CHECK(s.plugin() == pl(2));
        CHECK(r.orders(false) == 0);
        CHECK(s.inputStrip().listenButton().held());
        s.inputStrip().listenButton().release(); // y al soltarla sale una sola suelta
        CHECK(r.orders(false) == 1);
    }
    {
        Rig r; // cambiar de canal
        auto& s = r.open(1);
        s.inputStrip().listenButton().press();
        s.switchToChannel(ch(2));
        CHECK(s.plugin() == pl(3));
        CHECK(r.orders(false) == 1);
        CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
    }
    {
        Rig r; // cerrar la pantalla
        auto& s = r.open(1);
        s.inputStrip().listenButton().press();
        s.close();
        CHECK(r.orders(false) == 1);
        CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
    }
    {
        Rig r; // WS-229 (c): con Espacio (alterna) fijo, perder el foco ya NO la suelta (antes sí, era momentánea)
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        CHECK(b.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
        CHECK(b.held());
        CHECK(r.orders(true) == 1);
        b.focusLost(juce::Component::FocusChangeType::focusChangedDirectly);
        CHECK(b.held());
        CHECK(r.orders(false) == 0);
        b.release(); // la suelta única sigue siendo una
        b.focusLost(juce::Component::FocusChangeType::focusChangedDirectly);
        CHECK(r.orders(false) == 1);
    }
    {
        Rig r; // un canal que se apaga mientras se mantiene también suelta
        auto& s = r.open(1);
        s.inputStrip().listenButton().press();
        s.inputStrip().clearChannel();
        CHECK(r.orders(false) <= 1); // sin canal no hay a quién soltar; nunca más de una
    }
}

// ---- b3-CA3 / CA5 / CA6: estado, SHOW, buses, nombre y ayuda --------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws219b3 widget: it lights only with the published state, also when another client holds it",
                 "[ws219b3][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& b = s.inputStrip().listenButton();
    CHECK_FALSE(s.inputStrip().listenButton().held());
    r.engine->setOtherClientListening(ch(1), true);
    s.refresh();
    CHECK(b.getTitle().contains("Otro cliente"));
    CHECK(b.getTitle() == juce::String::fromUTF8("Otro cliente está escuchando la entrada de este canal"));
    // yo no la mantengo, así que soltar no manda nada
    b.release();
    CHECK(r.engine->inputListenOrders().empty());
    r.engine->setOtherClientListening(ch(1), false);
    s.refresh();
    CHECK(b.getTitle().contains("Escuchar entrada"));
    // la entrada que no se oye: la orden se rechaza, nada se enciende y el botón lo dice (no se queda encendido)
    r.engine->setInputNotAudible(ch(1), true);
    b.press();
    s.refresh();
    CHECK_FALSE(r.engine->state().channels[0].listenInput);
    CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
    b.release();
}

TEST_CASE_METHOD(JuceFixture, "ws219b3 widget: it works with SHOW, in a bus and with its accessible name and help",
                 "[ws219b3][widget]")
{
    {
        Rig r;
        r.engine->setShowMode(true); // nada la bloquea: la política de SHOW no la conoce
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        b.press();
        CHECK(r.orders(true) == 1);
        CHECK(r.engine->state().channels[0].listenInput);
        b.release();
        CHECK(r.orders(false) == 1);
    }
    {
        Rig r; // un bus (y un grupo es otro bus): también tiene el botón
        auto& s = r.open(4);
        REQUIRE(s.channelColumn().isBus());
        REQUIRE(s.inputStrip().listenShown());
        s.inputStrip().listenButton().press();
        CHECK(r.engine->inputListenHeld(ch(3)));
        s.inputStrip().listenButton().release();
        CHECK_FALSE(r.engine->inputListenHeld(ch(3)));
    }
    {
        Rig r;
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        CHECK(b.text() == "Escuchar entrada");
        CHECK(b.getTitle().contains("Escuchar entrada"));
        // WS-219 (c), decisión 5B de la revisión v3: lleva los mismos auriculares que «Escuchar sin plugin»
        CHECK(b.icon() == s.listenButton().icon());
        CHECK(b.isInteractive());
        CHECK(b.getWantsKeyboardFocus());
        const auto* entry = help::find("panel.input-listen");
        REQUIRE(entry != nullptr);
        CHECK(std::string(entry->text).size() <= 320);
        CHECK(help::idOf(b) == "panel.input-listen");
    }
}

// ---- Renovación cada 500 ms desde el temporizador de la pantalla (hilo de mensajes)
// ----------------------------------

TEST_CASE_METHOD(JuceFixture, "ws219b3 widget: the screen timer renews every 500 ms while held and stops on release",
                 "[ws219b3][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& b = s.inputStrip().listenButton();
    b.press();
    CHECK(r.orders(true) == 1);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(1700); // el bucle de mensajes mueve el temporizador
    CHECK(r.orders(true) >= 1 + 3);                                  // >= 3 renovaciones en 1,7 s
    CHECK(r.orders(false) == 0);
    b.release();
    CHECK(r.orders(false) == 1);
    const int trues = r.orders(true);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(1200);
    CHECK(r.orders(true) == trues); // soltada: el temporizador está parado
    CHECK(r.orders(false) == 1);
    // un rechazo posterior (la entrada no se oye): la orden se acepta, el temporizador la intenta una vez más y se para
    r.engine->setInputNotAudible(ch(1), true);
    b.press();
    juce::MessageManager::getInstance()->runDispatchLoopUntil(1200);
    const int afterRefusal = r.orders(true);
    CHECK(afterRefusal == trues + 2);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(800);
    CHECK(r.orders(true) == afterRefusal); // ya no renueva
    CHECK_FALSE(r.engine->state().channels[0].listenInput);
    b.release();
}

// ---- H1: plegar, ocultar y cambiar de vista con el botón pulsado suelta una vez y para el temporizador
// ---------------------

TEST_CASE_METHOD(JuceFixture, "ws219b3 widget: folding the strip with the button held releases once and stops renewing",
                 "[ws219b3][widget][fold]")
{
    Rig r;
    auto& s = r.open(1);
    s.inputStrip().listenButton().press();
    REQUIRE(r.orders(true) == 1);
    s.setSideCollapsed(true); // plegar la cadena pliega la franja
    CHECK_FALSE(s.inputStrip().isVisible());
    CHECK(r.orders(false) == 1);
    CHECK_FALSE(s.inputStrip().listenButton().held());
    CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
    const int trues = r.orders(true);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(1200);
    CHECK(r.orders(true) == trues); // el temporizador no renueva
    CHECK(r.orders(false) == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws219b3 widget: hiding the Rack with the button held releases it on the next timer turn",
                 "[ws219b3][widget]")
{
    Rig r;
    auto& s = r.open(1);
    s.inputStrip().listenButton().press();
    REQUIRE(r.orders(true) == 1);
    r.rack->setVisible(false); // el padre se oculta: los hijos no reciben aviso
    juce::MessageManager::getInstance()->runDispatchLoopUntil(1200);
    CHECK(r.orders(false) == 1);
    CHECK_FALSE(s.inputStrip().listenButton().held());
    CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
    const int trues = r.orders(true);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(800);
    CHECK(r.orders(true) == trues);
    CHECK(r.orders(false) == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws219b3 widget: an automatic fold by width with the button held releases once",
                 "[ws219b3][widget][fold]")
{
    Rig r(Density::Normal, 1366, 768, true, true,
          900); // un editor de 900 px cabe con el tamano de serie, no con el grande
    auto& s = r.open(1);
    r.engine->completeDeferredEditorShows();
    s.flushFollow();
    REQUIRE(s.foldDecision().left == SideFold::Expanded);
    s.inputStrip().listenButton().press();
    REQUIRE(r.orders(true) == 1);
    s.setFaderSize(2); // 842 px de hueco: se pliega sola la cadena y con ella la franja
    r.engine->completeDeferredEditorShows();
    s.flushFollow();
    REQUIRE(s.foldDecision().left == SideFold::Collapsed);
    CHECK_FALSE(s.inputStrip().isVisible());
    CHECK(r.orders(false) == 1);
    CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
    juce::MessageManager::getInstance()->runDispatchLoopUntil(800);
    CHECK(r.orders(false) == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws219b3 widget: destroying the screen with the button held releases it",
                 "[ws219b3][widget]")
{
    Rig r;
    auto& s = r.open(1);
    s.inputStrip().listenButton().press();
    REQUIRE(r.engine->inputListenHeld(ch(1)));
    r.rack.reset();
    CHECK(r.orders(false) == 1);
    CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
}

// ---- H2 / H4: los anuncios salen del estado publicado --------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws219b3 widget: the announcements follow the published state, not the gesture",
                 "[ws219b3][widget]")
{
    {
        Rig r; // mi pulsación: el estado pasa a true y luego a false
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        b.press();
        s.refresh();
        CHECK(r.engine->state().channels[0].listenInput); // WS-239: el estado se enseña en el botón, sin aviso
        CHECK(s.statusText().isEmpty());
        b.release();
        s.refresh();
        CHECK_FALSE(r.engine->state().channels[0].listenInput);
        CHECK(s.statusText().isEmpty());
    }
    {
        Rig r; // otro cliente la mantiene: soltar la mía no anuncia «Cadena activa otra vez» (el canal sigue en
               // escucha)
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        r.engine->setOtherClientListening(ch(1), true);
        s.refresh();
        const auto before = s.statusText();
        b.press();
        s.refresh();
        b.release();
        s.refresh();
        CHECK(r.engine->state().channels[0].listenInput); // sigue en escucha
        CHECK(s.statusText() == before);
        CHECK_FALSE(s.statusText().contains("Cadena activa"));
        r.engine->setOtherClientListening(ch(1), false);
        s.refresh();
        CHECK(s.statusText() == before); // WS-239: tampoco avisa al soltarla el otro cliente
    }
    {
        Rig r; // el rechazo llega después: no se anuncia «Escuchando…» sin que sea verdad
        r.engine->setInputNotAudible(ch(1), true);
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        b.press();
        s.refresh();
        CHECK_FALSE(s.statusText().contains("Escuchando"));
        CHECK_FALSE(r.engine->state().channels[0].listenInput);
        CHECK(r.engine->inputListenRefused(ch(1)));
        b.release();
        s.refresh();
        CHECK_FALSE(s.statusText().contains("Cadena activa"));
    }
}

// ---- H3: con ratón o dedo, perder el foco o la captura del puntero suelta -------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws219b3 widget: losing the focus or the pointer capture with the mouse held releases once",
                 "[ws219b3][widget]")
{
    {
        Rig r;
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        b.mouseDown(mouseAt(b, {10, 10}));
        REQUIRE(b.held());
        b.focusLost(juce::Component::FocusChangeType::focusChangedDirectly);
        CHECK_FALSE(b.held());
        CHECK(r.orders(false) == 1);
        b.mouseUp(mouseAt(b, {10, 10})); // el mouseUp que llega tarde no repite la suelta
        CHECK(r.orders(false) == 1);
    }
    {
        Rig r; // el puntero dejó de estar capturado: un movimiento sin botón pulsado (WS-229 c: tras un contacto largo)
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        FakeClock clock(b);
        b.mouseDown(mouseAt(b, {10, 10}));
        REQUIRE(b.held());
        clock.now += 700;
        b.mouseMove(mouseAt(b, {12, 10}));
        CHECK_FALSE(b.held());
        CHECK(r.orders(false) == 1);
    }
    {
        Rig r; // con la tecla mantenida un movimiento del ratón no suelta
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        CHECK(b.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
        b.mouseMove(mouseAt(b, {12, 10}));
        CHECK(b.held());
        b.release();
        CHECK(r.orders(false) == 1);
    }
}

// ---- H7: la causa física de la pulsación debe seguir activa ---------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws219b3 widget: a lost mouse cause releases once and stops renewing, an active one keeps holding",
                 "[ws219b3][widget][cause]")
{
    {
        Rig r; // causa activa (el botón del ratón sigue abajo): sigue pulsado y renovando
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        bool down = true;
        b.causeProbe = [&] { return down; };
        b.mouseDown(mouseAt(b, {10, 10}));
        REQUIRE(b.held());
        juce::MessageManager::getInstance()->runDispatchLoopUntil(1300);
        CHECK(b.held());
        CHECK(r.orders(false) == 0);
        CHECK(r.orders(true) >= 1 + 2);
        // la causa se pierde (mouseUp que no llegó, con el puntero fuera del botón): un solo false y se para
        down = false;
        juce::MessageManager::getInstance()->runDispatchLoopUntil(900);
        CHECK_FALSE(b.held());
        CHECK(r.orders(false) == 1);
        CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
        const int trues = r.orders(true);
        juce::MessageManager::getInstance()->runDispatchLoopUntil(900);
        CHECK(r.orders(true) == trues);
        CHECK(r.orders(false) == 1);
    }
    {
        Rig r; // WS-229 (c): con Espacio la escucha queda fija: ya no depende de que la tecla siga abajo (antes la
               // soltaba el vigilante al perderse la tecla); la suelta otra pulsación de Espacio, una sola vez
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        bool down = true;
        b.causeProbe = [&] { return down; };
        CHECK(b.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
        juce::MessageManager::getInstance()->runDispatchLoopUntil(700);
        CHECK(b.held());
        down = false;
        juce::MessageManager::getInstance()->runDispatchLoopUntil(900);
        CHECK(b.held());
        CHECK(r.orders(false) == 0);
        b.keyStateChanged(false);
        CHECK(b.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
        CHECK_FALSE(b.held());
        CHECK(r.orders(false) == 1);
    }
    {
        Rig r; // una pulsación por la API no tiene causa física: no la suelta el vigilante
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        b.causeProbe = [] { return false; };
        b.press();
        juce::MessageManager::getInstance()->runDispatchLoopUntil(900);
        CHECK(b.held());
        CHECK(b.pressCauseActive());
        b.release();
        CHECK(r.orders(false) == 1);
    }
    {
        Rig r; // sin ratón real (offscreen) la comprobación por defecto dice que no hay botón abajo: suelta (WS-229 c:
               // con un contacto largo; uno corto cuenta como un toque y queda fijo)
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        FakeClock clock(b);
        b.mouseDown(mouseAt(b, {10, 10}));
        REQUIRE(b.held());
        clock.now += 900;
        juce::MessageManager::getInstance()->runDispatchLoopUntil(700);
        CHECK_FALSE(b.held());
        CHECK(r.orders(false) == 1);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws219b3 widget: the same cause check works in Listen without plugin",
                 "[ws219b3][widget][cause]")
{
    Rig r;
    auto& s = r.open(1);
    auto& b = s.listenButton();
    int releases = 0;
    b.onRelease = [&] { ++releases; };
    bool down = true;
    b.causeProbe = [&] { return down; };
    b.mouseDown(mouseAt(b, {10, 10}));
    REQUIRE(b.held());
    juce::MessageManager::getInstance()->runDispatchLoopUntil(700);
    CHECK(b.held());
    down = false;
    juce::MessageManager::getInstance()->runDispatchLoopUntil(700);
    CHECK_FALSE(b.held());
    CHECK(releases == 1);
}

TEST_CASE("ws219b3 logic: a mouse is read by its physical button, a finger or a pen by its input source",
          "[ws219b3][cause]")
{
    using Type = juce::MouseInputSource::InputSourceType;
    CHECK(HoldButton::pointerCheckFor(Type::mouse) == HoldButton::PointerCheck::PhysicalButton);
    CHECK(HoldButton::pointerCheckFor(Type::touch) == HoldButton::PointerCheck::InputSource);
    CHECK(HoldButton::pointerCheckFor(Type::pen) == HoldButton::PointerCheck::InputSource);
}
