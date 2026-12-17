// WS-209 (a): botón de acceso rápido a la pantalla de plugin en la cabecera de la tira del Rack, sobre el Rack completo
// con MockEngine (widgets JUCE sin ventana: nada en el escritorio, ninguna entrada simulada, ningún dispositivo). Cubre
// la colocación del botón (objetivos táctiles, sin solapes, el título conserva sitio), el último plugin tocado desde
// cada origen (pantalla, mini-panel, ojo, Cadena), Atrás, el canal vacío (biblioteca y «Elegir»), SHOW, la ayuda y que
// el toque en el plugin sigue abriendo las acciones rápidas. Nombres de TEST_CASE sólo ASCII.

#include "AlertsProbe.h"
#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChannelColumn.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

/// 1 «Voz» [pl1 EQ voz, pl2 Comp voz, pl3 Gate], 2 «Vacio» sin plugins, 3 «Bajo» [pl4 EQ bajo, pl5 Comp bajo],
/// 4 «Multi» con dos ramas en paralelo (pl6, pl7: canal no lineal).
SessionModel quickSession()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}, PluginId{3}};
    auto vacio = makeChannel(2, "Vacio", 2, 2);
    auto bajo = makeChannel(3, "Bajo", 3, 3);
    bajo.chain = {PluginId{4}, PluginId{5}};
    auto multi = makeChannel(4, "Multi", 4, 4);
    for (std::uint32_t n = 6; n < 8; ++n)
    {
        multi.chain.push_back(PluginId{n});
        multi.routing.push_back(link(epIn(), epPlugin(n)));
        multi.routing.push_back(link(epPlugin(n), epPre()));
    }
    s.channels = {voz, vacio, bajo, multi};
    s.plugins = {makePlugin(1, "EQ voz"),  makePlugin(2, "Comp voz"),  makePlugin(3, "Gate"),
                 makePlugin(4, "EQ bajo"), makePlugin(5, "Comp bajo"), makePlugin(6, "Rama A"),
                 makePlugin(7, "Rama B")};
    s.nextId.ch = 5;
    s.nextId.pl = 8;
    return s;
}

struct Rig
{
    explicit Rig(Density d = Density::Normal, int width = 0, int height = 0, bool library = true) : density(d)
    {
        engine = std::make_unique<MockEngine>(quickSession(), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        if (library)
            rack->setPluginLibrary(engine.get());
        // Sin editor abierto solo y sin pedir el primer plano: la pantalla de plugin no toca ninguna ventana real.
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        rack->setSize(width > 0 ? width : 1366, height > 0 ? height : 768);
    }

    ChannelColumn* column(std::uint32_t channel) const
    {
        const auto& chs = engine->state().channels;
        for (int i = 0; i < static_cast<int>(chs.size()); ++i)
            if (chs[static_cast<std::size_t>(i)].id == ch(channel))
                return rack->column(i);
        return nullptr;
    }
    /// El toque en el botón de la cabecera del canal.
    void tapPanel(std::uint32_t channel) const
    {
        auto* c = column(channel);
        REQUIRE(c != nullptr);
        REQUIRE(c->nameButton().isVisible());
        c->nameButton().onClick();
    }
    PluginId shown() const
    {
        return rack->pluginScreenVisible() ? rack->pluginScreen()->plugin() : PluginId{};
    }

    Density density;
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

int expectedTarget(Density d)
{
    return d == Density::Touch ? 56 : 44;
}
} // namespace

// ---- a-CA2 / a-CA5: colocación, objetivos y ayuda ------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws209a widget: the button sits left of the menu, meets the touch target and never overlaps",
                 "[ws209][ws209a][widget][strip]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const auto size :
             {std::pair<int, int>{1000, 700}, std::pair<int, int>{1366, 768}, std::pair<int, int>{1920, 1080}})
        {
            Rig r(d, size.first, size.second);
            for (int i = 0; i < r.rack->columnCount(); ++i)
            {
                auto& c = *r.rack->column(i);
                INFO("columna " << i + 1 << " densidad=" << static_cast<int>(d) << " " << size.first);
                // WS-225 (a2): el botón es el NOMBRE: cubre todo el título, con el alto de la cabecera, a la izquierda
                // de «⋯»
                auto& panel = c.nameButton();
                REQUIRE(panel.isVisible());
                CHECK(panel.getBounds() == c.titleBounds());
                CHECK(panel.getHeight() >= expectedTarget(d));
                // Objetivo táctil: el área del nombre mide al menos `ctl` (44 / 56 px) también en la tira más estrecha
                CHECK(panel.getWidth() >= expectedTarget(d));
                CHECK(panel.getRight() <= c.menuButton().getX());
                CHECK(c.menuButton().getRight() <= c.getWidth());
                CHECK(panel.getX() >= 0);
                CHECK(c.titleBounds().getRight() <= c.menuButton().getX());
                if (c.graphIcon().isVisible())
                {
                    CHECK(c.graphIcon().getRight() <= c.menuButton().getX());
                    CHECK(c.titleBounds().getRight() <= c.graphIcon().getX());
                    CHECK(c.graphIcon().getWidth() >= expectedTarget(d));
                    CHECK_FALSE(c.graphIcon().getBounds().intersects(c.titleBounds()));
                    CHECK(c.titleBounds().getWidth() >= expectedTarget(d)); // el grafo sólo con sitio para el nombre
                }
                CHECK(c.titleBounds().getWidth() > 0);
            }
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws209a widget: the graph icon of a branching channel hides when the title would be crushed",
                 "[ws209][ws209a][widget][strip]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        // Ancho de tira mínimo (la ventana más estrecha que admite el Rack): el icono de grafo cede el sitio al nombre.
        Rig narrow(d, 1000, 700);
        auto* multi = narrow.column(4);
        REQUIRE(multi != nullptr);
        CHECK(multi->nameButton().isVisible()); // el botón nuevo nunca cede
        CHECK(multi->menuButton().isVisible());
        const auto b = stripHeaderButtons(multi->getWidth(), multi->metrics().stripPad, multi->metrics().ctl,
                                          multi->titleBounds().getX(), true, true);
        CHECK(multi->graphIcon().isVisible() == b.graph);
        CHECK(multi->titleBounds().getWidth() == b.titleWidth);

        // Con una ventana ancha, el canal con ramas lleva los tres botones.
        Rig wide(d, 1920, 1080);
        auto* wideMulti = wide.column(4);
        REQUIRE(wideMulti != nullptr);
        CHECK(wideMulti->nameButton().isVisible());
        CHECK(wideMulti->view().shape != ChannelShape::Linear);
    }
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws209a widget: the button has a descriptive name, help that covers the empty screen and sits in the strip header",
    "[ws209][ws209a][widget][help]")
{
    const auto* entry = help::find("rack.channel-open-panel");
    REQUIRE(entry != nullptr);
    CHECK(juce::String::fromUTF8(std::string(entry->text).c_str()).length() <= 320);
    CHECK(std::string(entry->text).find("pantalla de plugin") != std::string::npos);
    // C1 (QA): con SHOW abre la pantalla igual y en un canal vacio solo explica el bloqueo
    CHECK(std::string(entry->text).find("Con SHOW abre la pantalla igual") != std::string::npos);
    CHECK(std::string(entry->text).find("bloqueado") != std::string::npos);
    CHECK(std::string(entry->text).find("Funciona tambi\xC3\xA9n con SHOW") == std::string::npos);

    Rig r;
    auto* c = r.column(1);
    REQUIRE(c != nullptr);
    CHECK(help::idOf(c->nameButton()) == "rack.channel-open-panel");
    CHECK(c->nameButton().getTitle() == juce::String::fromUTF8("Abrir Voz")); // WS-225 (a2): «Abrir <nombre>»
    // «⋯» y el icono de grafo conservan su ayuda
    CHECK(help::idOf(c->menuButton()) == "rack.channel-menu");
}

TEST_CASE_METHOD(JuceFixture, "ws209a widget: an inactive channel (over the edition limit) has no button",
                 "[ws209][ws209a][widget][strip]")
{
    // El mock con límite de 2 canales deja los demás inactivos.
    auto limited = std::make_unique<MockEngine>(quickSession(), EditionLimits{2, 2});
    RackViewOptions options;
    options.animate = false;
    RackView rack(*limited, options);
    rack.setSize(1366, 768);
    bool anyInactive = false;
    for (int i = 0; i < rack.columnCount(); ++i)
    {
        auto& c = *rack.column(i);
        if (!c.view().active)
        {
            anyInactive = true;
            CHECK_FALSE(c.nameButton().isVisible());
            CHECK(c.menuButton().isVisible());
        }
        else
            CHECK(c.nameButton().isVisible());
    }
    CHECK(anyInactive);
}

// ---- a-CA3: abre el último plugin tocado ---------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws209a widget: without any touch the button opens the first plugin with origin Rack",
                 "[ws209][ws209a][widget][nav]")
{
    Rig r;
    CHECK_FALSE(r.rack->pluginScreenVisible());
    r.tapPanel(1);
    REQUIRE(r.rack->pluginScreenVisible());
    CHECK(r.shown() == PluginId{1});
    CHECK(r.rack->currentMode() == Mode::Rack);
    // Atrás vuelve al Rack
    CHECK(r.rack->closeLayer());
    CHECK_FALSE(r.rack->pluginScreenVisible());
    CHECK(r.rack->currentMode() == Mode::Rack);
    CHECK(r.rack->rackVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws209a widget: after touching a plugin in the screen the button reopens that plugin",
                 "[ws209][ws209a][widget][nav]")
{
    Rig r;
    r.rack->showPluginScreen(true, pl(3)); // la tarjeta (o cualquier origen) lo muestra
    REQUIRE(r.shown() == pl(3));
    r.rack->closeLayer();
    r.tapPanel(1);
    CHECK(r.shown() == pl(3));
    r.rack->closeLayer();

    // ◀ del panel: pl2; al volver, el botón abre pl2
    r.rack->showPluginScreen(true, pl(3));
    REQUIRE(r.rack->pluginScreen()->goPrevious());
    REQUIRE(r.shown() == pl(2));
    r.rack->closeLayer();
    r.tapPanel(1);
    CHECK(r.shown() == pl(2));
    // ▶ cambia otra vez
    REQUIRE(r.rack->pluginScreen()->goNext());
    r.rack->closeLayer();
    r.tapPanel(1);
    CHECK(r.shown() == pl(3));
    r.rack->closeLayer();

    // Cada canal recuerda el suyo: el 3 sigue en su primero
    r.tapPanel(3);
    CHECK(r.shown() == pl(4));
    r.rack->closeLayer();
    r.tapPanel(1);
    CHECK(r.shown() == pl(3));
}

TEST_CASE_METHOD(JuceFixture, "ws209a widget: the eye and the chain selection count as touching a plugin",
                 "[ws209][ws209a][widget][nav]")
{
    Rig r;
    auto* voz = r.column(1);
    REQUIRE(voz != nullptr);
    // ojo del plugin 1 (ventana flotante): lo anota
    if (auto* card = voz->cards().cardFor(pl(1)))
    {
        card->eyeButton().onClick();
        r.rack->closeAllFloatingWindows();
        CHECK(r.rack->lastTouched().lastFor(ch(1)) == pl(1));
        r.tapPanel(1);
        CHECK(r.shown() == pl(1));
        r.rack->closeLayer();
    }

    // selección en la Cadena: pl3
    r.rack->showMode(Mode::Chain);
    REQUIRE(r.rack->chainView() != nullptr);
    r.rack->chainView()->setChannel(ch(1));
    r.rack->chainView()->selectNode(plNode(3));
    CHECK(r.rack->lastTouched().lastFor(ch(1)) == pl(3));
    r.rack->showMode(Mode::Rack);
    r.tapPanel(1);
    CHECK(r.shown() == pl(3));
}

TEST_CASE_METHOD(JuceFixture, "ws209a widget: a removed or moved plugin falls back to the first of the channel",
                 "[ws209][ws209a][widget][nav]")
{
    Rig r;
    r.rack->showPluginScreen(true, pl(3));
    r.rack->closeLayer();
    REQUIRE(r.rack->lastTouched().lastFor(ch(1)) == pl(3));
    // el plugin 3 se quita del canal
    REQUIRE(r.engine->removePlugin(pl(3)) == CommandResult::Ok);
    CHECK_FALSE(r.rack->lastTouched().lastFor(ch(1)).has_value()); // `prune` en el cambio de estado
    r.tapPanel(1);
    CHECK(r.shown() == pl(1));
}

/// Rack con el escenario Demo (parametros clave resueltos): el mini-panel se abre de forma determinista. Un canal
/// activo y lineal con tres plugins, en una ventana grande.
struct DemoRig
{
    DemoRig()
    {
        std::string error;
        const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(),
                                             engine, error);
        INFO(error);
        REQUIRE(ok);
        for (const auto& c : engine->state().channels)
            if (!c.bus && c.active && c.shape == ChannelShape::Linear)
            {
                channel = c.id;
                break;
            }
        REQUIRE(channel.isValid());
        while (slots().size() < 3)
            REQUIRE(engine->addPlugin(channel, "Plugin de prueba " + std::to_string(slots().size() + 1)) ==
                    CommandResult::Ok);
        RackViewOptions options;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        rack->setSize(1920, 1200);
        const auto& chs = engine->state().channels;
        for (int i = 0; i < static_cast<int>(chs.size()); ++i)
            if (chs[static_cast<std::size_t>(i)].id == channel)
                column = rack->column(i);
        REQUIRE(column != nullptr);
    }
    const std::vector<SlotView>& slots() const
    {
        for (const auto& c : engine->state().channels)
            if (c.id == channel)
                return c.slots;
        static const std::vector<SlotView> none;
        return none;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChannelId channel;
    ChannelColumn* column = nullptr;
};

TEST_CASE_METHOD(
    JuceFixture,
    "ws209a widget: a tap on the plugin card opens the mini-panel, not the screen, and the button is independent",
    "[ws209][ws209a][widget][nav]")
{
    DemoRig r;
    const auto id = r.slots()[1].id;
    r.column->cards().activateCard(id);
    // Justo tras el toque (antes de cerrar nada): las acciones rapidas de siempre, sin pantalla de plugin.
    REQUIRE(r.column->cards().openPlugin().has_value());
    CHECK(*r.column->cards().openPlugin() == id);
    REQUIRE(r.column->cards().panel() != nullptr);
    CHECK(r.column->cards().panel()->isVisible());
    CHECK_FALSE(r.rack->pluginScreenVisible());
    CHECK_FALSE(r.rack->pluginsVisible());
    // abrir el mini-panel cuenta como tocar el plugin
    CHECK(r.rack->lastTouched().lastFor(r.channel) == id);
    // el menu del canal abre solo el menu
    r.column->menuButton().onClick();
    CHECK(r.rack->channelMenuOpen());
    CHECK_FALSE(r.rack->pluginScreenVisible());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws209a widget: moving a mini-panel parameter marks the plugin as touched, a refresh without gesture "
                 "does not",
                 "[ws209][ws209a][widget][nav]")
{
    DemoRig r;
    const auto first = r.slots()[0].id;
    const auto second = r.slots()[1].id;
    r.column->cards().activateCard(first);
    REQUIRE(r.column->cards().panel() != nullptr);
    REQUIRE(r.rack->lastTouched().lastFor(r.channel) == first);

    // Cambia el plugin abierto sin pasar por un toque (no anota nada): solo un gesto sobre un parametro lo hara.
    r.column->cards().setOpenPlugin(second);
    auto* panel = r.column->cards().panel();
    REQUIRE(panel != nullptr);
    REQUIRE(panel->paramCount() >= 1);
    CHECK(r.rack->lastTouched().lastFor(r.channel) == first);
    panel->refresh(); // sin gesto
    CHECK(r.rack->lastTouched().lastFor(r.channel) == first);

    // el usuario mueve una barra del mini-panel: ahora si
    panel = r.column->cards().panel();
    REQUIRE(panel != nullptr);
    panel->bar(0).onNormChanged(0.9f);
    CHECK(r.rack->lastTouched().lastFor(r.channel) == second);
    // y el boton de la tira abre ese plugin
    r.column->nameButton().onClick();
    REQUIRE(r.rack->pluginScreenVisible());
    CHECK(r.rack->pluginScreen()->plugin() == second);
}

TEST_CASE_METHOD(JuceFixture, "ws209a widget: removing the channel clears what the button remembers for it",
                 "[ws209][ws209a][widget][nav]")
{
    Rig r;
    r.rack->showPluginScreen(true, pl(3));
    r.rack->closeLayer();
    r.rack->showPluginScreen(true, pl(5));
    r.rack->closeLayer();
    REQUIRE(r.rack->lastTouched().size() == 2);
    REQUIRE(r.engine->removeChannel(ch(1)) == CommandResult::Ok);
    CHECK_FALSE(r.rack->lastTouched().lastFor(ch(1)).has_value());
    CHECK(r.rack->lastTouched().lastFor(ch(3)) == pl(5)); // el otro canal conserva el suyo
    CHECK(r.rack->lastTouched().size() == 1);
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws209a widget: header buttons of a real strip at 200, 260 and 320 px follow stripHeaderButtons without overlaps",
    "[ws209][ws209a][widget][strip]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const int width : {200, 260, 320})
        {
            MockEngine engine(quickSession(), EditionLimits::unlimited());
            for (const auto& view : engine.state().channels)
            {
                ChannelColumn col(engine);
                col.setStyle(ThemeMode::Dark, d, TextScale::Normal);
                col.setView(view, 0, false, {});
                col.setSize(width, 560);
                const auto& m = col.metrics();
                INFO("canal " << view.name << " densidad=" << static_cast<int>(d) << " ancho=" << width);
                const auto expected = stripHeaderButtons(width, m.stripPad, m.ctl, col.titleBounds().getX(),
                                                         view.active, view.shape != ChannelShape::Linear);
                CHECK(col.nameButton().isVisible() == view.active);
                CHECK(col.graphIcon().isVisible() == expected.graph);
                CHECK(col.titleBounds().getWidth() == expected.titleWidth);
                REQUIRE(col.nameButton().isVisible());
                const auto inside = col.getLocalBounds();
                CHECK(col.nameButton().getWidth() >= m.ctl); // el nombre recupera el ancho del botón de antes
                CHECK(col.nameButton().getHeight() >= m.ctl);
                CHECK(inside.contains(col.nameButton().getBounds()));
                CHECK(inside.contains(col.menuButton().getBounds()));
                CHECK_FALSE(col.nameButton().getBounds().intersects(col.menuButton().getBounds()));
                CHECK(col.nameButton().getBounds() == col.titleBounds()); // WS-225 (a2): el nombre es el botón
                if (col.graphIcon().isVisible())
                {
                    CHECK(inside.contains(col.graphIcon().getBounds()));
                    CHECK_FALSE(col.graphIcon().getBounds().intersects(col.nameButton().getBounds()));
                    CHECK_FALSE(col.graphIcon().getBounds().intersects(col.titleBounds()));
                }
            }
        }
}

// ---- a-CA4: canal vacío --------------------------------------------------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws209a widget: an empty channel opens its empty screen, Add opens the library and Elegir enters the screen of the "
    "added plugin",
    "[ws209][ws209a][widget][nav]")
{
    Rig r;
    REQUIRE(r.engine->state().channels[1].slots.empty());
    r.tapPanel(2); // toque 1: WS-226, la pantalla del canal en estado vacio (antes, la biblioteca directamente)
    REQUIRE(r.rack->pluginScreenVisible());
    REQUIRE(r.rack->pluginScreen()->emptyMode());
    CHECK_FALSE(r.rack->pluginsVisible());
    r.rack->pluginScreen()->addFirstButton().onClick();
    REQUIRE(r.rack->pluginsVisible());
    REQUIRE(r.rack->pluginsView()->pickTarget().has_value());
    CHECK(r.rack->pluginsView()->pickTarget()->channel == ch(2));
    CHECK(r.rack->pluginsView()->pickTarget()->gap == 0);
    CHECK(
        r.rack
            ->pluginScreenVisible()); // WS-229 (a): la biblioteca es un lateral DENTRO de la pantalla (antes la tapaba)
    CHECK(r.rack->librarySideOpen());
    r.rack->pluginsView()->selectRow(0);
    r.rack->pluginsView()->chooseSelected(); // toque 2: «Elegir»
    CHECK_FALSE(r.rack->pluginsVisible());
    REQUIRE(r.engine->state().channels[1].slots.size() == 1);
    REQUIRE(r.rack->pluginScreenVisible());
    CHECK(r.shown() == r.engine->state().channels[1].slots[0].id);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws209a widget: with SHOW an empty channel opens its screen and Add only explains the block",
                 "[ws209][ws209a][widget][show]")
{
    Rig r;
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    const int notices = alertsprobe::rackNotices(*r.rack).count();
    r.tapPanel(2); // WS-226: abre la pantalla vacia (con SHOW tambien); el boton de anadir es el que explica
    REQUIRE(r.rack->pluginScreenVisible());
    REQUIRE(r.rack->pluginScreen()->emptyMode());
    r.rack->pluginScreen()->addFirstButton().onClick();
    CHECK_FALSE(r.rack->pluginsVisible());
    CHECK(r.engine->state().channels[1].slots.empty());
    CHECK(alertsprobe::rackNotices(*r.rack).count() >= notices);
    // el motivo (N5): el texto de siempre de bloqueo por SHOW, sin ninguna orden. WS-253 (a): sale en la línea de
    // motivo (este «Añadir» llama a `onStatus` de la vista con clase CommandError: un bloqueo se ve).
    CHECK(r.rack->modeBar().reasonText().toStdString() == describeResult(CommandResult::Locked));
    CHECK(r.rack->reasonLine().kind() == ReasonKind::Error);
    CHECK(describeResult(CommandResult::Locked) == "Bloqueado por el modo SHOW");
    // y con SHOW un canal con plugins abre la pantalla igual
    r.rack->showPluginScreen(false);
    r.tapPanel(1);
    CHECK(r.rack->pluginScreenVisible());
    CHECK(r.shown() == pl(1));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws209a widget: the edition plugin limit blocks the add from an empty channel with its reason",
                 "[ws209][ws209a][widget][limit]")
{
    auto engine = std::make_unique<MockEngine>(quickSession(), EditionLimits{8, 7}); // 7 plugins ya en uso
    RackViewOptions options;
    options.animate = false;
    RackView rack(*engine, options);
    rack.setPluginLibrary(engine.get());
    rack.setSize(1366, 768);
    auto* c = rack.column(1);
    REQUIRE(c != nullptr);
    REQUIRE(c->nameButton().isVisible());
    c->nameButton().onClick(); // WS-226: abre la pantalla vacia; el limite lo explica «+ Anadir plugin»
    REQUIRE(rack.pluginScreenVisible());
    rack.pluginScreen()->addFirstButton().onClick();
    CHECK(rack.modeBar().reasonText().toStdString() == describeResult(CommandResult::LimitReached)); // el motivo (N5)
    CHECK_FALSE(rack.pluginsVisible());
}
