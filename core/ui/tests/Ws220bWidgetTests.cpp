// WS-220 (b): «Escuchar sin plugin» de la pantalla de plugin ya no edita la sesión. Sobre el Rack completo con
// MockEngine (widgets JUCE sin ventana: nada en el escritorio, ninguna entrada simulada, ningún dispositivo):
//  - motor que publica `listenBypass`: pulsar manda UNA orden `plugin.listenBypass`, el temporizador de la pantalla la
//    renueva cada 500 ms, soltar manda UNA suelta, y la interfaz no manda nunca `plugin.bypass` (el bypass guardado no
//    cambia en ningún momento); lo mismo al ocultar, navegar, cerrar, destruir la pantalla o perder la causa física;
//  - plugin ya en bypass guardado: no se manda nada; SHOW: sigue funcionando; otro cliente: enciende el botón;
//  - motor SIN la clave (anterior): el botón se comporta exactamente como antes, con `plugin.bypass`;
//  - la caducidad del motor con el botón aún pulsado se recupera con la siguiente renovación.
// Nombres de TEST_CASE sólo ASCII; etiqueta [ws220b].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainStrip.h"
#include "backlinedsp/ui/ChainTabs.h"
#include "backlinedsp/ui/PluginCardView.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/StateToggle.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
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
    explicit Rig(bool published = true)
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(true);
        engine->setInputListenPublished(true);
        engine->setPluginListenPublished(published);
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
    /// Cuántas órdenes `plugin.listenBypass` `true` / `false` recibió el motor simulado.
    int orders(bool on) const
    {
        int n = 0;
        for (const auto& o : engine->pluginListenOrders())
            n += o.second == on ? 1 : 0;
        return n;
    }
    /// Cuántas órdenes `plugin.bypass` recibió (con cualquier valor).
    int bypassOrders() const
    {
        return static_cast<int>(engine->bypassOrders().size());
    }
    bool savedBypass(std::uint32_t plugin) const
    {
        for (const auto& c : engine->state().channels)
            for (const auto& s : c.slots)
                if (s.id == pl(plugin))
                    return s.bypass;
        return false;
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

/// WS-229 (c): reloj inyectado de un HoldButton (el umbral de 0,5 s entre «toque» y «mantener» no se prueba durmiendo).
struct FakeClock
{
    explicit FakeClock(HoldButton& b)
    {
        b.clock = [this] { return now; };
    }
    std::int64_t now = 1000;
};

void pump(int ms)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil(ms); // el bucle de mensajes mueve el temporizador
}
} // namespace

// ---- b-CA1: la orden nueva, una sola, sin tocar la sesión
// -------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws220b widget: pressing sends one listenBypass, releasing one false, and never plugin.bypass",
                 "[ws220b][widget]")
{
    Rig r;
    auto& s = r.open(1);
    REQUIRE(s.state().listenBypassKnown);
    CHECK(s.listenPress());
    CHECK(s.listening());
    CHECK(r.engine->pluginListenHeld(pl(1)));
    CHECK(r.orders(true) == 1);
    CHECK(r.orders(false) == 0);
    CHECK_FALSE(r.savedBypass(1)); // la sesión no cambia en ningún momento
    s.refresh();
    CHECK(s.state().listenBypass);
    CHECK_FALSE(s.state().bypass);
    CHECK(s.listenButton().active());
    CHECK(s.listenButton().held());
    CHECK(s.bypassChip().isVisible());
    CHECK(s.bypassChip().text() == "Escuchando sin plugin");
    CHECK(s.listenButton().getTitle() == "Escuchando sin plugin: pulsa para apagar");
    CHECK(s.statusText().isEmpty()); // WS-239: el chip y el botón lo enseñan, sin aviso

    s.listenRelease();
    CHECK_FALSE(s.listening());
    CHECK_FALSE(r.engine->pluginListenHeld(pl(1)));
    CHECK(r.orders(true) == 1);
    CHECK(r.orders(false) == 1);
    CHECK_FALSE(r.savedBypass(1));
    s.refresh();
    CHECK_FALSE(s.state().listenBypass);
    CHECK_FALSE(s.listenButton().active());
    CHECK_FALSE(s.bypassChip().isVisible());
    CHECK(s.statusText().isEmpty()); // WS-239
    CHECK(r.bypassOrders() == 0);    // jamás se mandó `plugin.bypass`
    s.listenRelease();               // soltar otra vez no repite la suelta
    CHECK(r.orders(false) == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws220b widget: the toolbar bypass button looks the same while listening",
                 "[ws220b][widget]")
{
    Rig r;
    auto& s = r.open(1);
    CHECK_FALSE(s.bypassToggle().isToggled());
    REQUIRE(s.listenPress());
    s.refresh();
    CHECK(s.bypassToggle().isToggled()); // como con `plugin.bypass`: sin cambio visible
    s.listenRelease();
    s.refresh();
    CHECK_FALSE(s.bypassToggle().isToggled());
}

// ---- b-CA2: renovación cada 500 ms desde el temporizador de la pantalla
// ------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws220b widget: the screen timer renews every 500 ms while held and stops on release",
                 "[ws220b][widget][renew]")
{
    Rig r;
    auto& s = r.open(1);
    REQUIRE(s.listenPress());
    CHECK(r.orders(true) == 1);
    pump(1700);
    CHECK(r.orders(true) >= 1 + 2); // ~3 renovaciones en 1,7 s
    CHECK(r.orders(true) <= 1 + 4);
    CHECK(r.orders(false) == 0);
    CHECK(r.engine->pluginListenHeld(pl(1)));
    s.listenRelease();
    const int trues = r.orders(true);
    pump(1200);
    CHECK(r.orders(true) == trues); // soltar para el temporizador
    CHECK(r.orders(false) == 1);
    CHECK(r.bypassOrders() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws220b widget: one timer serves both listen buttons and stops only when neither is held",
                 "[ws220b][widget][renew]")
{
    Rig r;
    auto& s = r.open(1);
    REQUIRE(s.listenPress());
    s.inputStrip().listenButton().press(); // «Escuchar entrada» a la vez
    REQUIRE(r.engine->inputListenHeld(ch(1)));
    const int inputBefore = static_cast<int>(r.engine->inputListenOrders().size());
    pump(1100);
    CHECK(r.orders(true) >= 1 + 1);
    CHECK(static_cast<int>(r.engine->inputListenOrders().size()) >= inputBefore + 1);
    s.inputStrip().listenButton().release(); // suelta una: la otra sigue renovándose
    const int trues = r.orders(true);
    pump(1100);
    CHECK(r.orders(true) >= trues + 1);
    CHECK(r.engine->pluginListenHeld(pl(1)));
    s.listenRelease();
    CHECK(r.orders(false) == 1);
    CHECK(r.bypassOrders() == 0);
}

// ---- b-CA3: una sola suelta en cada causa
// --------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws220b widget: navigating, closing and destroying the screen release once",
                 "[ws220b][widget][release]")
{
    {
        Rig r; // cambiar de plugin
        auto& s = r.open(1);
        REQUIRE(s.listenPress());
        REQUIRE(s.goNext());
        CHECK_FALSE(s.listening());
        CHECK(r.orders(false) == 1);
        CHECK_FALSE(r.engine->pluginListenHeld(pl(1)));
        pump(800);
        CHECK(r.orders(true) == 1);
        CHECK(r.orders(false) == 1);
    }
    {
        Rig r; // cerrar la pantalla
        auto& s = r.open(1);
        REQUIRE(s.listenPress());
        s.close();
        CHECK(r.orders(false) == 1);
        CHECK_FALSE(r.engine->pluginListenHeld(pl(1)));
        CHECK_FALSE(r.savedBypass(1));
        pump(800);
        CHECK(r.orders(true) == 1);
    }
    {
        Rig r; // destruir la pantalla con el botón pulsado
        auto& s = r.open(1);
        REQUIRE(s.listenPress());
        REQUIRE(r.engine->pluginListenHeld(pl(1)));
        r.rack.reset();
        CHECK(r.orders(false) == 1);
        CHECK_FALSE(r.engine->pluginListenHeld(pl(1)));
        CHECK(r.bypassOrders() == 0);
    }
    {
        Rig r; // ocultar la pantalla
        auto& s = r.open(1);
        REQUIRE(s.listenPress());
        s.setVisible(false);
        CHECK(r.orders(false) == 1);
        CHECK_FALSE(r.engine->pluginListenHeld(pl(1)));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws220b widget: a lost physical cause releases once and stops renewing",
                 "[ws220b][widget][cause]")
{
    {
        Rig r; // causa activa: sigue pulsado y renovando; al perderse, una sola suelta
        auto& s = r.open(1);
        auto& b = s.listenButton();
        bool down = true;
        b.causeProbe = [&] { return down; };
        b.mouseDown(mouseAt(b, {10, 10}));
        REQUIRE(b.held());
        pump(1300);
        CHECK(b.held());
        CHECK(r.orders(false) == 0);
        CHECK(r.orders(true) >= 1 + 2);
        down = false;
        pump(900);
        CHECK_FALSE(b.held());
        CHECK(r.orders(false) == 1);
        CHECK_FALSE(r.engine->pluginListenHeld(pl(1)));
        const int trues = r.orders(true);
        pump(900);
        CHECK(r.orders(true) == trues);
        CHECK(r.orders(false) == 1);
    }
    {
        Rig r; // sin ratón real (offscreen) la comprobación por defecto dice que no hay botón abajo: suelta (WS-229 c:
               // con un contacto largo; uno corto cuenta como un toque y queda fijo)
        auto& s = r.open(1);
        auto& b = s.listenButton();
        FakeClock clock(b);
        b.mouseDown(mouseAt(b, {10, 10}));
        REQUIRE(b.held());
        clock.now += 900;
        pump(700);
        CHECK_FALSE(b.held());
        CHECK(r.orders(false) == 1);
        CHECK(r.bypassOrders() == 0);
    }
}

// ---- b-CA4: plugin ya en bypass, SHOW, otro cliente, caducidad
// -----------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws220b widget: with the plugin already bypassed nothing is sent and it stays bypassed",
                 "[ws220b][widget][bypassed]")
{
    Rig r;
    auto& s = r.open(1);
    s.toggleBypass();
    REQUIRE(r.savedBypass(1));
    const int bypassOrdersBefore = r.bypassOrders();
    CHECK_FALSE(s.listenPress());
    CHECK(s.statusText().contains("bypass"));
    CHECK(r.engine->pluginListenOrders().empty()); // ni `plugin.listenBypass`...
    s.listenRelease();
    CHECK(r.engine->pluginListenOrders().empty());
    CHECK(r.bypassOrders() == bypassOrdersBefore); // ...ni `plugin.bypass`
    CHECK(r.savedBypass(1));                       // soltar no le quita el bypass al usuario
    pump(800);
    CHECK(r.engine->pluginListenOrders().empty());
}

TEST_CASE_METHOD(JuceFixture, "ws220b widget: with SHOW the listen still works and does not touch the session",
                 "[ws220b][widget][show]")
{
    Rig r;
    auto& s = r.open(1);
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    s.refresh();
    REQUIRE(s.state().showMode);
    CHECK(s.listenPress());
    CHECK(r.engine->pluginListenHeld(pl(1)));
    CHECK_FALSE(r.savedBypass(1));
    s.listenRelease();
    CHECK_FALSE(r.engine->pluginListenHeld(pl(1)));
    CHECK(r.bypassOrders() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws220b widget: another client listening lights the button and the chip",
                 "[ws220b][widget][other]")
{
    Rig r;
    auto& s = r.open(1);
    CHECK_FALSE(s.listenButton().active());
    r.engine->setOtherClientListeningPlugin(pl(1), true);
    s.refresh();
    CHECK(s.state().listenBypass);
    CHECK_FALSE(s.listening()); // no la mantiene esta pantalla
    CHECK(s.listenButton().active());
    CHECK(s.bypassChip().isVisible());
    CHECK(s.bypassChip().text() == "Escuchando sin plugin");
    r.engine->setOtherClientListeningPlugin(pl(1), false);
    s.refresh();
    CHECK_FALSE(s.listenButton().active());
    CHECK_FALSE(s.bypassChip().isVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws220b widget: when the engine expires the hold the next renewal takes it again",
                 "[ws220b][widget][expiry]")
{
    Rig r;
    auto& s = r.open(1);
    REQUIRE(s.listenPress());
    r.engine->expirePluginListen(pl(1)); // el motor la soltó (2 s sin renovar) con el botón aún pulsado
    REQUIRE_FALSE(r.engine->pluginListenHeld(pl(1)));
    pump(700);
    CHECK(r.engine->pluginListenHeld(pl(1)));
    s.listenRelease();
    CHECK_FALSE(r.engine->pluginListenHeld(pl(1)));
    CHECK(r.bypassOrders() == 0);
}

// ---- b-CA5: compatibilidad con un motor que no conoce la orden
// ----------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws220b widget: an engine without listenBypass keeps the old plugin.bypass behaviour",
                 "[ws220b][widget][legacy]")
{
    Rig r(false);
    auto& s = r.open(1);
    REQUIRE_FALSE(s.state().listenBypassKnown);
    CHECK(s.listenPress());
    CHECK(s.listening());
    CHECK(r.savedBypass(1)); // como siempre: el bypass se pone de verdad
    CHECK(r.engine->pluginListenOrders().empty());
    s.refresh();
    CHECK(s.state().bypass);
    CHECK(s.bypassChip().isVisible());
    CHECK(s.bypassChip().text() == "Escuchando sin plugin");
    CHECK(s.listenButton().getTitle() == "Escuchando sin plugin: pulsa para apagar");
    pump(1200);
    CHECK(r.engine->pluginListenOrders().empty()); // sin renovaciones: no hay orden que renovar
    s.listenRelease();
    CHECK_FALSE(s.listening());
    CHECK_FALSE(r.savedBypass(1));
    REQUIRE(r.engine->bypassOrders().size() == 2);
    CHECK(r.engine->bypassOrders()[0].second);
    CHECK_FALSE(r.engine->bypassOrders()[1].second);
    s.refresh();
    CHECK_FALSE(s.bypassChip().isVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws220b widget: the old path also releases on close, navigation and destruction",
                 "[ws220b][widget][legacy]")
{
    {
        Rig r(false);
        auto& s = r.open(1);
        REQUIRE(s.listenPress());
        s.close();
        CHECK_FALSE(r.savedBypass(1));
    }
    {
        Rig r(false);
        auto& s = r.open(1);
        REQUIRE(s.listenPress());
        REQUIRE(s.goNext());
        CHECK_FALSE(r.savedBypass(1));
    }
    {
        Rig r(false);
        auto& s = r.open(1);
        REQUIRE(s.listenPress());
        REQUIRE(r.savedBypass(1));
        r.rack.reset();
        CHECK_FALSE(r.savedBypass(1));
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws220b widget: if the engine stops knowing the order mid-hold the screen falls back to plugin.bypass",
                 "[ws220b][widget][legacy]")
{
    Rig r;
    auto& s = r.open(1);
    REQUIRE(s.listenPress());
    REQUIRE(r.engine->pluginListenHeld(pl(1)));
    r.engine->setPluginListenPublished(false); // p. ej. otro motor tras reconectar: la renovación ya no es posible
    pump(700);
    CHECK(r.savedBypass(1)); // la escucha sigue, ahora con el camino de siempre
    s.listenRelease();
    CHECK_FALSE(r.savedBypass(1));
    CHECK_FALSE(s.listening());
}

// ---- Tarjetas: se pintan en BYP mientras se escucha; las acciones actúan sobre el bypass GUARDADO
// ----------------------

namespace
{
const ChainNodeView& nodeOf(const ChainState& st, std::uint32_t plugin)
{
    for (const auto& n : st.nodes)
        if (n.kind == ChainNodeKind::Plugin && n.plugin == pl(plugin))
            return n;
    FAIL("nodo inexistente");
    return st.nodes.front();
}

struct Cards
{
    CardState rack;
    bool rackSaved, rackTarget;
    bool nodeShown, nodeSaved;
    std::string nodeMenu;
    bool columnShown, columnSaved, columnTarget;
};

Cards readCards(Rig& r, PluginScreen& s)
{
    s.refresh();
    Cards c;
    const auto& slot = r.engine->state().channels[0].slots[0];
    c.rack = cardStateOf(slot, false);
    const auto model = makeCardModel(slot, CardContext{});
    c.rackSaved = slot.bypass;
    c.rackTarget = cardBypassTarget(model);
    const auto st = r.engine->chainState(ch(1));
    const auto& node = nodeOf(st, 1);
    c.nodeShown = node.shownBypass();
    c.nodeSaved = node.bypass;
    for (const auto& e : nodeMenuEntries(node, false, true))
        if (e.id == "bypass")
            c.nodeMenu = e.text;
    const auto cards = buildSideCards(r.engine->state(), pl(1), {});
    c.columnShown = cards[0].shownBypass();
    c.columnSaved = cards[0].bypass;
    c.columnTarget = cards[0].bypassTarget();
    return c;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws220b widget: the three cards paint BYP while listening and go back when released",
                 "[ws220b][widget][cards]")
{
    Rig r;
    auto& s = r.open(1);
    auto c = readCards(r, s);
    CHECK(c.rack == CardState::Active);
    CHECK_FALSE(c.nodeShown);
    CHECK_FALSE(c.columnShown);
    REQUIRE(s.listenPress());
    c = readCards(r, s);
    CHECK(c.rack == CardState::Bypass); // tarjeta del Rack
    CHECK(c.nodeShown);                 // nodo de la Cadena
    CHECK(c.columnShown);               // tarjeta de la columna de la pantalla de plugin
    CHECK(s.chainColumn().cards()[0].shownBypass());
    CHECK_FALSE(c.rackSaved); // lo guardado no cambia
    CHECK_FALSE(c.nodeSaved);
    CHECK_FALSE(c.columnSaved);
    // un toque en ON/BYP durante la escucha manda el opuesto del GUARDADO (activar el bypass), no «quitarlo»
    CHECK(c.rackTarget);
    CHECK(c.columnTarget);
    CHECK(c.nodeMenu == "Bypass");
    s.listenRelease();
    c = readCards(r, s);
    CHECK(c.rack == CardState::Active);
    CHECK_FALSE(c.nodeShown);
    CHECK_FALSE(c.columnShown);
    CHECK_FALSE(s.chainColumn().cards()[0].shownBypass());
}

TEST_CASE_METHOD(JuceFixture, "ws220b widget: a saved bypass looks and acts the same during a listen",
                 "[ws220b][widget][cards]")
{
    Rig r;
    auto& s = r.open(1);
    s.toggleBypass();
    REQUIRE(r.savedBypass(1));
    auto before = readCards(r, s);
    CHECK(before.rack == CardState::Bypass);
    CHECK(before.rackTarget == false);
    CHECK(before.nodeMenu == "Quitar bypass");
    r.engine->setOtherClientListeningPlugin(pl(1), true); // otro cliente escucha: nada cambia con el bypass guardado
    auto during = readCards(r, s);
    CHECK(during.rack == CardState::Bypass);
    CHECK(during.nodeShown);
    CHECK(during.columnShown);
    CHECK_FALSE(during.rackTarget); // opuesto del guardado (true) = false: quita el bypass
    CHECK_FALSE(during.columnTarget);
    CHECK(during.nodeMenu == "Quitar bypass");
    r.engine->setOtherClientListeningPlugin(pl(1), false);
    auto after = readCards(r, s);
    CHECK(after.rack == CardState::Bypass);
    CHECK(r.savedBypass(1));
}

TEST_CASE_METHOD(JuceFixture, "ws220b widget: another client listening paints BYP in the cards without a local hold",
                 "[ws220b][widget][cards]")
{
    Rig r;
    auto& s = r.open(1);
    r.engine->setOtherClientListeningPlugin(pl(1), true);
    auto c = readCards(r, s);
    CHECK(c.rack == CardState::Bypass);
    CHECK(c.nodeShown);
    CHECK(c.columnShown);
    CHECK(c.rackTarget); // tocar ON/BYP activa el bypass guardado
    r.engine->setOtherClientListeningPlugin(pl(1), false);
    c = readCards(r, s);
    CHECK(c.rack == CardState::Active);
}

TEST_CASE_METHOD(JuceFixture, "ws220b widget: with an engine without the key the cards behave as before",
                 "[ws220b][widget][cards][legacy]")
{
    Rig r(false);
    auto& s = r.open(1);
    REQUIRE(s.listenPress()); // plugin.bypass de verdad
    auto c = readCards(r, s);
    CHECK(c.rack == CardState::Bypass);
    CHECK(c.rackSaved);
    CHECK(c.nodeShown);
    CHECK(c.nodeSaved);
    CHECK(c.columnShown);
    CHECK_FALSE(c.rackTarget); // como hoy: el toque lo quitaría
    CHECK_FALSE(c.columnTarget);
    CHECK(c.nodeMenu == "Quitar bypass");
    s.listenRelease();
    c = readCards(r, s);
    CHECK(c.rack == CardState::Active);
}

// ---- Otras vistas: tira de la cadena, pestañas y botón «B» de la columna del canal
// ------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws220b widget: the chain strip slot paints the effective bypass and acts on the saved one",
                 "[ws220b][widget][views]")
{
    ChainStrip strip;
    strip.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    std::vector<SlotView> slots(1);
    slots[0].id = PluginId{1};
    slots[0].label = "EQ";
    slots[0].listenBypassKnown = true;
    strip.setSlots(ChannelId{1}, slots, true);
    strip.setSize(300, strip.preferredHeight());
    std::vector<std::pair<PluginId, bool>> got;
    strip.onBypass = [&](PluginId id, bool on) { got.emplace_back(id, on); };
    const auto find = [&]() -> std::pair<SlotComponent*, StateToggle*>
    {
        for (auto* c : strip.getChildren())
            if (auto* slot = dynamic_cast<SlotComponent*>(c))
                for (auto* k : slot->getChildren())
                    if (auto* toggle = dynamic_cast<StateToggle*>(k))
                        return {slot, toggle};
        return {nullptr, nullptr};
    };
    auto [slot, toggle] = find();
    REQUIRE(slot != nullptr);
    CHECK_FALSE(toggle->isActive());
    CHECK_FALSE(slot->getDescription().contains("Bypass activo"));
    slots[0].listenBypass = true; // se escucha sin el plugin; el guardado sigue apagado
    strip.setSlots(ChannelId{1}, slots, true);
    std::tie(slot, toggle) = find();
    CHECK(toggle->isActive());
    CHECK(slot->getDescription().contains("Bypass activo"));
    toggle->onToggle(!toggle->isActive()); // lo pintado es BYP, pero el toque manda el opuesto del GUARDADO (activarlo)
    REQUIRE(got.size() == 1);
    CHECK(got[0].second);
    // con el bypass guardado y la escucha, el toque lo quita
    got.clear();
    slots[0].bypass = true;
    strip.setSlots(ChannelId{1}, slots, true);
    std::tie(slot, toggle) = find();
    CHECK(toggle->isActive());
    toggle->onToggle(!toggle->isActive());
    REQUIRE(got.size() == 1);
    CHECK_FALSE(got[0].second);
}

TEST_CASE_METHOD(JuceFixture, "ws220b widget: the plugin tab dot follows the effective bypass",
                 "[ws220b][widget][views]")
{
    Rig r;
    auto& s = r.open(1);
    const auto dotOfTab = [&](int index)
    {
        const auto* tab = s.tabsBar().tab(index);
        REQUIRE(tab != nullptr);
        return tab->bypassDot();
    };
    s.refresh();
    CHECK_FALSE(dotOfTab(0));
    CHECK_FALSE(dotOfTab(1));
    r.engine->setOtherClientListeningPlugin(pl(2), true);
    s.refresh();
    CHECK_FALSE(dotOfTab(0));
    CHECK(dotOfTab(1)); // el plugin 2 se escucha sin plugin: punto de bypass
    CHECK_FALSE(r.savedBypass(2));
    r.engine->setOtherClientListeningPlugin(pl(2), false);
    s.refresh();
    CHECK_FALSE(dotOfTab(1));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws220b widget: the channel column B button paints the effective bypass and acts on the saved",
                 "[ws220b][widget][views]")
{
    Rig r;
    r.rack->showPluginScreen(false);
    auto* column = r.rack->column(1); // «Bajo»: un solo plugin (pl3)
    REQUIRE(column != nullptr);
    CHECK_FALSE(column->bypassToggle().isActive());
    r.engine->setOtherClientListeningPlugin(pl(3), true);
    CHECK(column->bypassToggle().isActive()); // todos sus plugins en BYP (efectivo)
    CHECK_FALSE(r.savedBypass(3));
    column->bypassToggle().toggle(); // pintado BYP, guardado ON: el toque activa el bypass guardado
    CHECK(r.savedBypass(3));
    r.engine->setOtherClientListeningPlugin(pl(3), false);
    CHECK(column->bypassToggle().isActive()); // sigue por el bypass guardado
}

// ---- Botón de bypass de la barra, chip y caída de la conexión
// --------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws220b widget: another client listening lights the toolbar bypass button, acting on the saved one",
                 "[ws220b][widget][bypass-button]")
{
    Rig r;
    auto& s = r.open(1);
    CHECK_FALSE(s.bypassToggle().isToggled());
    r.engine->setOtherClientListeningPlugin(pl(1), true);
    s.refresh();
    CHECK(s.bypassToggle().isToggled()); // pinta el efectivo, como las tarjetas
    CHECK(s.bypassToggle().getTitle().isNotEmpty());
    CHECK_FALSE(r.savedBypass(1));
    s.toggleBypass(); // actúa sobre el GUARDADO: lo activa (no «lo quita»)
    CHECK(r.savedBypass(1));
    // con el bypass guardado y la escucha de otro cliente el chip dice «En bypass», no «Escuchando sin plugin»
    s.refresh();
    CHECK(s.bypassChip().isVisible());
    CHECK(s.bypassChip().text() == "En bypass");
    r.engine->setOtherClientListeningPlugin(pl(1), false);
    s.refresh();
    CHECK(s.bypassToggle().isToggled()); // sigue por el guardado
    CHECK(s.bypassChip().text() == "En bypass");
    s.toggleBypass();
    CHECK_FALSE(r.savedBypass(1));
    s.refresh();
    CHECK_FALSE(s.bypassToggle().isToggled());
}

TEST_CASE_METHOD(JuceFixture, "ws220b widget: a new connection releases the local listens and nothing resumes them",
                 "[ws220b][widget][reconnect]")
{
    Rig r;
    auto& s = r.open(1);
    REQUIRE(s.listenPress());
    s.inputStrip().listenButton().press();
    REQUIRE(r.engine->pluginListenHeld(pl(1)));
    r.engine->simulateReconnect(); // el motor soltó las retenciones y la conexión es otra
    juce::MessageManager::getInstance()->runDispatchLoopUntil(700); // un compás del temporizador
    CHECK_FALSE(s.listening());
    CHECK_FALSE(s.listenButton().held());
    CHECK_FALSE(s.inputStrip().listenButton().held());
    s.refresh();
    CHECK_FALSE(s.listenButton().active());
    CHECK_FALSE(s.bypassChip().isVisible());
    const auto orders = r.engine->pluginListenOrders().size();
    juce::MessageManager::getInstance()->runDispatchLoopUntil(1200);
    CHECK(r.engine->pluginListenOrders().size() == orders); // sin renovaciones
    CHECK_FALSE(r.engine->pluginListenHeld(pl(1)));
    CHECK_FALSE(r.engine->inputListenHeld(ch(1)));
    CHECK(r.bypassOrders() == 0);
}
