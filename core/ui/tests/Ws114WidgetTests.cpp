// WS-114 (b): franja de modos y navegación por modos con widgets JUCE sin ventana (nada en el escritorio) sobre
// MockEngine, que registra las órdenes editor.* tal como las vería el motor. Cubre la franja bajo la barra superior sin
// barra inferior (coste vertical cero), los cinco modos (WS-227 retiró Directo) con Canales y Mapping, el panel de
// plugin y el cajón de la biblioteca como capas sobre el modo de origen (Atrás vuelve a él; ChainB de WS-044 b),
// cambiar de modo con editor.hide y nunca editor.close, SHOW por contenido con sus invariantes (el cajón no se abre,
// pánico, ‹ › y recall en todos los modos, SHOW y PÁNICO nunca ceden sitio) y la preferencia «Barra de modos compacta».
// Nombres de TEST_CASE sólo ASCII.

#include "AlertsProbe.h"
#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <set>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> demoEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok =
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

using Kind = MockEngine::EditorCall::Kind;

struct Rig
{
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768) : engine(demoEngine())
    {
        engine->setHasEditor(PluginId{3}, true);
        engine->setHasEditor(PluginId{4}, true);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(width, height);
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
    }
    int count(Kind kind) const
    {
        int n = 0;
        for (const auto& c : engine->editorCalls())
            n += c.kind == kind ? 1 : 0;
        return n;
    }
    ChannelId chainChannel() const
    {
        return engine->state().channels[1].id;
    }
    std::string lastNotice() const
    {
        const auto items = alertsprobe::rackNotices(*rack).queue().items();
        return items.empty() ? std::string() : items.back().text;
    }
    bool toggled(Mode mode)
    {
        return rack->modeBar().modeButton(mode).isToggled();
    }
    int toggledCount()
    {
        int n = 0;
        for (const auto m : kModes)
            n += toggled(m) ? 1 : 0;
        return n;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};
} // namespace

// ---- La franja ------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114 widget: the mode bar sits under the top bar and there is no bottom bar",
                 "[ws114][widget][modebar]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const auto size : {std::pair{1024, 640}, std::pair{1280, 720}, std::pair{1366, 768}})
        {
            Rig r(d, size.first, size.second);
            INFO("densidad " << densityName(d) << " " << size.first << "x" << size.second);
            auto& bar = r.rack->modeBar();
            CHECK(bar.getY() == r.rack->topBar().getBottom());
            CHECK(bar.getHeight() == RackModeBar::preferredHeight(d));
            // Coste vertical cero: mide lo mismo que la barra superior y que la barra inferior a la que sustituye.
            CHECK(bar.getHeight() == RackTopBar::preferredHeight(d));
            CHECK(r.rack->modeBarHeight() == RackModeBar::preferredHeight(d));
            CHECK(bar.getWidth() == r.rack->getWidth());
            // El contenido va de la franja al borde inferior de la ventana: no queda barra abajo.
            CHECK(r.rack->column(0)->getBottom() <= r.rack->getHeight());
            CHECK(r.rack->column(0)->getScreenY() >= bar.getScreenY() + bar.getHeight());
            CHECK(r.rack->drawerBounds().getBottom() == r.rack->getHeight());
            CHECK(r.rack->drawerBounds().getY() == bar.getBottom());
            // La altura ideal cuenta una sola franja (la de arriba) como antes contaba la de abajo.
            CHECK(r.rack->idealHeight(3) >= RackTopBar::preferredHeight(d) + RackModeBar::preferredHeight(d));
        }
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: a click on each available mode goes to its view and the strip follows",
                 "[ws114][widget][modebar]")
{
    Rig r;
    auto& view = *r.rack;
    CHECK(view.currentMode() == Mode::Rack);
    CHECK(r.toggled(Mode::Rack));
    CHECK(r.toggledCount() == 1);

    view.modeBar().modeButton(Mode::Chain).onClick();
    CHECK(view.chainVisible());
    CHECK(view.currentMode() == Mode::Chain);
    CHECK(r.toggled(Mode::Chain));
    CHECK(r.toggledCount() == 1);

    view.modeBar().modeButton(Mode::Cues).onClick();
    CHECK(view.snapshotsVisible());
    CHECK_FALSE(view.chainVisible());
    CHECK(view.currentMode() == Mode::Cues);
    CHECK(r.toggled(Mode::Cues));

    view.modeBar().modeButton(Mode::Mapping).onClick(); // WS-227: el último modo de la franja es Mapping
    CHECK(view.mappingVisible());
    CHECK(view.currentMode() == Mode::Mapping);
    CHECK(r.toggled(Mode::Mapping));
    CHECK(r.toggledCount() == 1);

    view.modeBar().modeButton(Mode::Rack).onClick();
    CHECK_FALSE(view.mappingVisible());
    CHECK(view.currentMode() == Mode::Rack);
    CHECK(r.toggled(Mode::Rack));

    // Pulsar el modo en el que ya estás no cambia nada.
    view.modeBar().modeButton(Mode::Rack).onClick();
    CHECK(view.currentMode() == Mode::Rack);
    view.modeBar().modeButton(Mode::Cues).onClick();
    view.modeBar().modeButton(Mode::Cues).onClick();
    CHECK(view.snapshotsVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: Canales opens its own view from the strip, by key and by action",
                 "[ws114][widget][modebar]")
{
    Rig r;
    auto& view = *r.rack;
    view.modeBar().modeButton(Mode::Cues).onClick();
    REQUIRE(view.snapshotsVisible());
    // WS-114 (c): Canales ya no avisa «proxima version»: cambia de vista, con la lista como subpestana
    view.modeBar().modeButton(Mode::Channels).onClick();
    CHECK(view.channelsVisible());
    CHECK_FALSE(view.snapshotsVisible());
    CHECK(view.currentMode() == Mode::Channels);
    CHECK(view.currentView() == RackView::MainView::Channels);
    CHECK(view.channelsView()->tab() == ChannelsTab::Channels);
    CHECK(view.modeBar().modeButton(Mode::Channels).isToggled());
    // Por accion pasa lo mismo, y Mapping sigue igual (WS-114 d)
    CHECK(view.runAction("mode:rack") == "ok");
    CHECK(view.runAction("mode:channels") == "ok");
    CHECK(view.channelsVisible());
    CHECK(view.runAction("mode:mapping") == "ok");
    CHECK(view.mappingVisible());
    CHECK_FALSE(view.channelsVisible());
    CHECK(view.currentMode() == Mode::Mapping);
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: mode:* actions and the view:* aliases land on the same state",
                 "[ws114][widget][modebar][alias]")
{
    Rig r;
    auto& view = *r.rack;
    CHECK(view.runAction("mode:cues") == "ok");
    CHECK(view.currentMode() == Mode::Cues);
    CHECK(view.runAction("view:rack") == "ok");
    CHECK(view.currentMode() == Mode::Rack);
    CHECK(view.runAction("view:snapshots") == "ok"); // alias de mode:cues
    CHECK(view.currentMode() == Mode::Cues);
    CHECK(view.runAction("view:chain") == "ok");
    CHECK(view.currentMode() == Mode::Chain);
    CHECK(view.runAction("mode:mapping") == "ok");
    CHECK(view.currentMode() == Mode::Mapping);
    CHECK(view.runAction("mode:live") == "modo desconocido"); // WS-227: Directo ya no existe
    CHECK(view.currentMode() == Mode::Mapping);
    CHECK(view.runAction(juce::String("mode:chain:") + juce::String(toString(r.chainChannel()))) == "ok");
    CHECK(view.currentMode() == Mode::Chain);
    CHECK(view.chainView()->channel() == r.chainChannel());
    CHECK(view.runAction("mode:nada") == "modo desconocido");
}

// ---- Capas: el panel de plugin y el cajón de la biblioteca
// ---------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114 widget: the plugin panel is a layer over Rack and Back returns to it",
                 "[ws114][widget][layer]")
{
    Rig r;
    auto& view = *r.rack;
    REQUIRE(view.runAction("plugin:pl3") == "ok");
    REQUIRE(view.pluginScreenVisible());
    CHECK(view.nav().layer == Layer::Plugin);
    CHECK(view.nav().mode == Mode::Rack);
    CHECK(r.toggled(Mode::Rack)); // la franja sigue visible con el origen resaltado
    CHECK(view.modeBar().isVisible());
    CHECK(view.modeBar().getY() == view.topBar().getBottom());
    CHECK(view.pluginScreen()->origin() == PanelOrigin::Rack);
    CHECK(view.pluginScreen()->getY() >= view.modeBar().getBottom()); // el panel no tapa la franja ni la barra superior

    CHECK(view.closeLayer());
    CHECK_FALSE(view.pluginScreenVisible());
    CHECK(view.nav().layer == Layer::None);
    CHECK(view.currentMode() == Mode::Rack);
    CHECK_FALSE(view.closeLayer()); // sin capa no hay nada que cerrar
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: from the Chain the panel and the drawer return to the Chain (WS-044 b)",
                 "[ws114][widget][layer][chain]")
{
    Rig r;
    auto& view = *r.rack;
    view.showChain(true, r.chainChannel());
    REQUIRE(view.chainVisible());

    // El panel desde la Cadena
    view.openPluginFromChain(PluginId{3});
    REQUIRE(view.pluginScreenVisible());
    CHECK(view.nav().mode == Mode::Chain);
    CHECK(view.nav().layer == Layer::Plugin);
    CHECK(r.toggled(Mode::Chain));
    CHECK(view.pluginScreen()->origin() == PanelOrigin::Chain);
    CHECK(view.closeLayer()); // Esc o Atras
    CHECK(view.chainVisible());
    CHECK(view.currentMode() == Mode::Chain);
    CHECK(view.chainView()->channel() == r.chainChannel());

    // Pulsar el modo de origen con la capa abierta tambien la cierra y vuelve a la Cadena
    view.openPluginFromChain(PluginId{3});
    REQUIRE(view.pluginScreenVisible());
    view.modeBar().modeButton(Mode::Chain).onClick();
    CHECK_FALSE(view.pluginScreenVisible());
    CHECK(view.chainVisible());
    CHECK(view.nav().layer == Layer::None);

    // El cajon de la biblioteca desde la Cadena: cancelar vuelve a la Cadena
    view.requestAddPluginFromChain(r.chainChannel());
    REQUIRE(view.pluginsVisible());
    CHECK(view.nav().layer == Layer::Library);
    CHECK(view.nav().mode == Mode::Chain);
    CHECK(r.toggled(Mode::Chain));
    view.pluginsView()->onClose();
    CHECK_FALSE(view.pluginsVisible());
    CHECK(view.chainVisible());
    CHECK(view.nav().layer == Layer::None);
    CHECK(view.currentMode() == Mode::Chain);
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: changing mode with the panel open hides the editor and never closes it",
                 "[ws114][widget][layer][invariant4]")
{
    Rig r;
    auto& view = *r.rack;
    REQUIRE(view.runAction("plugin:pl3") == "ok");
    REQUIRE(view.pluginScreenVisible());
    const auto before = r.engine->editorCalls().size();
    // Recorre todos los modos disponibles y vuelve: sólo editor.hide / editor.show, nunca close
    for (const auto mode : {Mode::Cues, Mode::Chain, Mode::Channels, Mode::Rack})
        view.modeBar().modeButton(mode).onClick();
    CHECK(r.count(Kind::Close) == 0);
    const auto& calls = r.engine->editorCalls();
    for (std::size_t i = before; i < calls.size(); ++i)
    {
        INFO(i);
        CHECK((calls[i].kind == Kind::Hide || calls[i].kind == Kind::Show));
    }
    CHECK(r.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Hidden);
    CHECK_FALSE(view.pluginScreenVisible());
    // Y lo mismo desde el panel de la Cadena
    view.showChain(true, r.chainChannel());
    view.openPluginFromChain(PluginId{3});
    view.modeBar().modeButton(Mode::Cues).onClick();
    CHECK(r.count(Kind::Close) == 0);
    CHECK(view.snapshotsVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: the plus of the panel keeps the origin mode through the drawer",
                 "[ws114][widget][layer][chain]")
{
    Rig r;
    auto& view = *r.rack;
    view.showChain(true, r.chainChannel());
    view.openPluginFromChain(PluginId{3});
    REQUIRE(view.pluginScreenVisible());
    view.requestAddAfter(PluginId{3});
    REQUIRE(view.pluginsVisible());
    CHECK(view.nav().layer == Layer::Plugin); // WS-229 (a): antes Layer::Library; la pantalla sigue siendo la capa
    CHECK(view.librarySideOpen());
    CHECK(view.nav().mode == Mode::Chain); // el cajon sigue sobre el mismo origen
    CHECK(r.count(Kind::Close) == 0);
    view.pluginsView()->onClose(); // cancelar: vuelve al panel del plugin 3, aun sobre la Cadena
    CHECK_FALSE(view.pluginsVisible());
    REQUIRE(view.pluginScreenVisible());
    CHECK(view.nav().mode == Mode::Chain);
    CHECK(view.pluginScreen()->origin() == PanelOrigin::Chain);
    CHECK(view.closeLayer());
    CHECK(view.chainVisible());
}

// ---- SHOW por contenido: invariantes de ADR-0012 decision 5
// ------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114 widget: with SHOW every available mode is reachable and nothing is dimmed",
                 "[ws114][widget][show]")
{
    Rig r;
    auto& view = *r.rack;
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    for (const auto mode : {Mode::Chain, Mode::Cues, Mode::Mapping, Mode::Rack})
    {
        INFO(modeLabel(mode));
        CHECK(view.modeBar().modeButton(mode).getAlpha() == 1.0f);
        CHECK_FALSE(view.modeBar().modeBlocked(mode));
        view.modeBar().modeButton(mode).onClick();
        CHECK(view.currentMode() == mode);
    }
    // Canales (WS-114 c) se abre con SHOW como el resto: lo bloqueado es su contenido
    CHECK_FALSE(view.modeBar().modeBlocked(Mode::Channels));
    // La Cadena se abre con SHOW (en solo lectura: el contenido lo bloquea el motor)
    view.modeBar().modeButton(Mode::Chain).onClick();
    CHECK(view.chainVisible());
    CHECK(r.engine->removePlugin(PluginId{3}) == CommandResult::Locked);
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: the library drawer does not open with SHOW (invariant 5)",
                 "[ws114][widget][show][invariant5]")
{
    Rig r;
    auto& view = *r.rack;
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    view.runAction("view:plugins");
    CHECK_FALSE(view.pluginsVisible());
    view.requestAddPlugin(r.engine->state().channels[0].id);
    CHECK_FALSE(view.pluginsVisible());
    view.showChain(true, r.chainChannel());
    view.requestAddPluginFromChain(r.chainChannel());
    CHECK_FALSE(view.pluginsVisible());
    CHECK(view.chainVisible()); // sigue en la Cadena
    view.requestAddAfter(PluginId{3});
    CHECK_FALSE(view.pluginsVisible());
    CHECK(view.nav().layer == Layer::None);
    // Sin SHOW si se abre
    REQUIRE(r.engine->setShowMode(false) == CommandResult::Ok);
    view.runAction("view:plugins");
    CHECK(view.pluginsVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: SHOW and PANIC never give way in any mode or layer",
                 "[ws114][widget][show][invariant2]")
{
    Rig r;
    auto& view = *r.rack;
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    const auto topBounds = view.topBar().getBounds();
    const auto showBounds = view.topBar().showSwitch().getBounds();
    const auto panicBounds = view.topBar().panicButton().getBounds();
    const auto level = view.topBar().level();
    const auto aboveContent = [&](const juce::Component& c)
    { return !c.isVisible() || c.getY() >= view.modeBar().getBottom() || c.getBounds().isEmpty(); };
    const auto audit = [&](const char* when)
    {
        INFO(when);
        CHECK(view.topBar().isVisible());
        CHECK(view.topBar().getBounds() == topBounds);
        CHECK(view.topBar().showSwitch().getBounds() == showBounds);
        CHECK(view.topBar().panicButton().getBounds() == panicBounds);
        CHECK(view.topBar().level() == level);
        CHECK(view.modeBar().getY() == view.topBar().getBottom());
        // Ninguna vista ni capa se sube sobre las dos barras
        if (auto* v = view.snapshotsView())
            CHECK(aboveContent(*v));
        if (auto* v = view.chainView())
            CHECK(aboveContent(*v));
        if (auto* v = view.channelsView())
            CHECK(aboveContent(*v)); // WS-114 (c): incluye Dispositivo (la antigua pantalla I/O)
        if (auto* v = view.pluginsView())
            CHECK(aboveContent(*v));
        if (auto* v = view.pluginScreen())
            CHECK(aboveContent(*v));
    };
    audit("rack");
    for (const auto mode : {Mode::Chain, Mode::Cues, Mode::Channels, Mode::Rack})
    {
        view.modeBar().modeButton(mode).onClick();
        audit(modeLabel(mode));
    }
    view.runAction("view:io");
    audit("io");
    view.runAction("view:rack");
    view.runAction("plugin:pl3");
    audit("panel");
    view.closeLayer();
    view.showChain(true, r.chainChannel());
    view.openPluginFromChain(PluginId{3});
    audit("panel desde la cadena");
    view.closeLayer();
    audit("de vuelta");
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: panic, step and recall work in every mode and over the panel",
                 "[ws114][widget][show][invariant3]")
{
    for (const bool show : {false, true})
    {
        Rig r;
        auto& view = *r.rack;
        if (show)
            REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
        const auto check = [&](const char* where)
        {
            INFO((show ? "SHOW " : "sin SHOW ") << where);
            const int active = r.engine->state().activeSnapshotIndex;
            view.topBar().onSnapshotStep(1);
            CHECK(r.engine->state().activeSnapshotIndex != active);
            view.topBar().onSnapshotStep(-1);
            CHECK(r.engine->state().activeSnapshotIndex == active);
            view.topBar().onPanic(true);
            CHECK(r.engine->state().panic.on);
            REQUIRE(r.engine->setPanic(false) == CommandResult::Ok);
            CHECK_FALSE(r.engine->state().panic.on);
            CHECK(r.engine->recallSnapshot(r.engine->state().snapshots[1].id) == CommandResult::Ok);
            CHECK(r.engine->recallSnapshot(r.engine->state().snapshots[0].id) == CommandResult::Ok);
        };
        check("rack");
        for (const auto mode : {Mode::Chain, Mode::Cues, Mode::Channels})
        {
            view.modeBar().modeButton(mode).onClick();
            check(modeLabel(mode));
        }
        view.modeBar().modeButton(Mode::Rack).onClick();
        view.runAction("plugin:pl3");
        REQUIRE(view.pluginScreenVisible());
        check("panel");
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws114 widget: changing mode only sends editor hide and show, never learn or device scans",
                 "[ws114][widget][show][invariant4]")
{
    for (const bool show : {false, true})
    {
        Rig r;
        auto& view = *r.rack;
        if (show)
            REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
        const auto opened = r.engine->editorCalls().size();
        for (int round = 0; round < 3; ++round)
            for (const auto mode : {Mode::Chain, Mode::Cues, Mode::Rack, Mode::Channels, Mode::Mapping})
                view.modeBar().modeButton(mode).onClick();
        CHECK(r.engine->editorCalls().size() == opened); // sin panel abierto no se envia ningun editor.*
        CHECK(r.engine->state().showMode == show);
        CHECK_FALSE(r.engine->state().panic.on);
        CHECK_FALSE(r.engine->state().control.learnArmed); // WS-114 (d): entrar en Mapping no arma ningun aprendizaje
    }
}

// ---- Preferencia «Barra de modos compacta»
// ------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114 widget: the compact strip forces icons with the same height",
                 "[ws114][widget][modebar][compact]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, 1920, 900);
        auto& bar = r.rack->modeBar();
        INFO(densityName(d));
        CHECK(bar.modesLabelled());
        const auto height = bar.getHeight();
        r.rack->setCompactModeBar(true);
        CHECK(r.rack->compactModeBar());
        CHECK_FALSE(bar.modesLabelled());
        CHECK(bar.getHeight() == height); // no gana alto: lo exige el objetivo tactil
        for (const auto mode : kModes)
        {
            auto& b = bar.modeButton(mode);
            CHECK(b.text().isEmpty());
            CHECK(b.getTitle().isNotEmpty());
            CHECK(b.getWidth() >= minTouchTarget(d));
            CHECK(b.getHeight() >= minTouchTarget(d));
        }
        // Sigue funcionando
        bar.modeButton(Mode::Cues).onClick();
        CHECK(r.rack->snapshotsVisible());
        r.rack->setCompactModeBar(false);
        CHECK(bar.modesLabelled());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: the Settings icon asks for Settings and closes it when open",
                 "[ws114][widget][modebar]")
{
    Rig r;
    auto& view = *r.rack;
    int opened = 0, closed = 0;
    view.onSettingsRequested = [&] { ++opened; };
    view.onSettingsCloseRequested = [&] { ++closed; };
    view.modeBar().settingsButton().onClick();
    CHECK(opened == 1);
    view.setSettingsOpen(true);
    CHECK(view.modeBar().settingsButton().isToggled());
    CHECK(view.nav().layer == Layer::Settings);
    CHECK(view.currentMode() == Mode::Rack);
    view.modeBar().settingsButton().onClick();
    CHECK(closed == 1);
    CHECK(opened == 1);
    view.setSettingsOpen(false);
    CHECK_FALSE(view.modeBar().settingsButton().isToggled());
    CHECK(view.nav().layer == Layer::None);
    // Un modo elegido avisa antes de cambiar (la app cierra Ajustes)
    int before = 0;
    view.onBeforeModeChange = [&] { ++before; };
    view.modeBar().modeButton(Mode::Cues).onClick();
    CHECK(before == 1);
    view.modeBar().modeButton(Mode::Channels).onClick(); // WS-114 (c): Canales existe, es un cambio de modo
    CHECK(before == 2);
}

// ---- CA-b6: el cajón desde la Cadena es una capa sobre la Cadena
// -------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114 widget: the drawer from the Chain opens over the Chain and keeps it in view",
                 "[ws114][widget][layer][chain][cab6]")
{
    Rig r;
    auto& view = *r.rack;
    view.showChain(true, r.chainChannel());
    REQUIRE(view.chainVisible());
    view.requestAddPluginFromChain(r.chainChannel());
    REQUIRE(view.pluginsVisible());
    // La Cadena sigue a la vista detrás del cajón (como el Rack), no se cambia a otra pantalla
    CHECK(view.chainShown());
    CHECK_FALSE(view.chainVisible()); // la pantalla activa es la biblioteca, como en WS-044 b
    CHECK_FALSE(view.rackVisible());
    CHECK(view.nav().mode == Mode::Chain);
    CHECK(view.nav().layer == Layer::Library);
    CHECK(r.toggled(Mode::Chain));
    CHECK(view.chainView()->getBounds().getRight() == view.getWidth());
    CHECK(view.pluginsView()->getBounds() == view.drawerBounds());
    CHECK(view.pluginsView()->getRight() == view.getWidth());
    CHECK(view.modeBar().isVisible());
    // Cancelar: la Cadena queda como estaba
    view.pluginsView()->onClose();
    CHECK_FALSE(view.pluginsVisible());
    CHECK(view.chainVisible());
    CHECK(view.chainView()->channel() == r.chainChannel());
    CHECK(view.nav().layer == Layer::None);
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: the plugin picked from the drawer goes behind the selected node",
                 "[ws114][widget][layer][chain][cab6]")
{
    Rig r;
    auto& view = *r.rack;
    const PluginId next{r.engine->session().nextId.pl};
    const auto ch = r.chainChannel();
    const auto slotsOf = [&]
    {
        std::vector<std::uint32_t> ids;
        for (const auto& c : r.engine->state().channels)
            if (c.id == ch)
                for (const auto& s : c.slots)
                    ids.push_back(s.id.value);
        return ids;
    };
    const auto before = slotsOf();
    REQUIRE(before.size() >= 2);
    view.showChain(true, ch);
    // Con el primer plugin seleccionado, el nuevo va justo detras
    view.chainView()->selectNode(makeNodeId(NodeSpace::Plugin, before.front()));
    view.requestAddPluginFromChain(ch);
    REQUIRE(view.pluginsVisible());
    REQUIRE(view.pluginsView()->pickTarget().has_value());
    CHECK(view.pluginsView()->pickTarget()->gap == 1);
    REQUIRE(view.runAction("plugins:select:3") == "ok");
    REQUIRE(view.runAction("plugins:pick") == "ok");
    CHECK(view.chainVisible()); // WS-044 b: se vuelve a la Cadena
    CHECK_FALSE(view.pluginsVisible());
    CHECK(view.nav().layer == Layer::None);
    const auto after = slotsOf();
    REQUIRE(after.size() == before.size() + 1);
    CHECK(after[0] == before[0]);
    CHECK(after[1] == next.value); // justo detras del seleccionado, no al final
    // Sin seleccion de plugin, al final de la cadena del canal
    view.chainView()->selectNode(makeNodeId(NodeSpace::ChannelOutput, ch.value));
    view.requestAddPluginFromChain(ch);
    REQUIRE(view.pluginsView()->pickTarget().has_value());
    CHECK(view.pluginsView()->pickTarget()->gap == static_cast<int>(after.size()));
}

// ---- CA-b7: una capa sobre el panel oculta el editor y lo restaura con el hueco recalculado
// --------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114 widget: a layer over the panel hides the editor and restores it in the new gap",
                 "[ws114][widget][layer][cab7]")
{
    Rig r;
    auto& view = *r.rack;
    REQUIRE(view.runAction("plugin:pl3") == "ok");
    REQUIRE(view.pluginScreenVisible());
    REQUIRE(r.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
    const int hides = r.count(Kind::Hide);
    const int shows = r.count(Kind::Show);
    const auto gapBefore = view.pluginScreen()->editorPlacement();

    view.setEditorCovered(true); // Ajustes, la paleta, un dialogo...
    CHECK(view.pluginScreen()->hiddenByCover());
    CHECK(r.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Hidden);
    CHECK(r.count(Kind::Hide) == hides + 1);
    CHECK(r.count(Kind::Close) == 0); // editor.hide, nunca editor.close

    // Con la capa abierta cambia la densidad: el editor sigue oculto y no se manda nada
    view.setDensity(Density::Touch);
    view.setSize(1366, 800);
    CHECK(r.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Hidden);
    CHECK(r.count(Kind::Show) == shows);
    const auto gapAfter = view.pluginScreen()->editorPlacement();
    CHECK((gapAfter.x != gapBefore.x || gapAfter.y != gapBefore.y || gapAfter.width != gapBefore.width ||
           gapAfter.height != gapBefore.height));

    view.setEditorCovered(false);
    CHECK_FALSE(view.pluginScreen()->hiddenByCover());
    CHECK(r.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
    CHECK(r.count(Kind::Show) == shows + 1);
    CHECK(r.count(Kind::Close) == 0);
    const auto& last = r.engine->editorCalls().back();
    CHECK(last.kind == Kind::Show);
    CHECK(last.withPlacement); // `editor.show` con bounds
    const auto hueco = view.pluginScreen()->editorPlacement();
    CHECK(last.placement.x == hueco.x);
    CHECK(last.placement.y == hueco.y);
    CHECK(last.placement.width == hueco.width);
    CHECK(last.placement.height == hueco.height);
    CHECK_FALSE(last.placement.fullscreen);
    // Idempotente: repetir el estado no manda nada
    view.setEditorCovered(false);
    CHECK(r.count(Kind::Show) == shows + 1);
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: a panel that opens under a layer waits for the layer to open its editor",
                 "[ws114][widget][layer][cab7]")
{
    Rig r;
    auto& view = *r.rack;
    view.setEditorCovered(true);
    REQUIRE(view.runAction("plugin:pl3") == "ok");
    REQUIRE(view.pluginScreenVisible());
    CHECK(r.engine->pluginDetail(PluginId{3}).editor != EditorStatus::Visible); // nada se abre bajo la capa
    CHECK(r.count(Kind::Open) == 0);
    view.setEditorCovered(false);
    CHECK(r.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
    CHECK(r.count(Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: floating windows are not hidden by a layer",
                 "[ws114][widget][layer][cab7]")
{
    Rig r;
    auto& view = *r.rack;
    REQUIRE(view.floatingEditors().open(PluginId{4}, false) == FloatingEditors::OpenResult::Opened);
    REQUIRE(r.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Visible);
    view.setEditorCovered(true);
    CHECK(r.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Visible); // sólo se ocultan al minimizar
    view.setEditorCovered(false);
    CHECK(r.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Visible);
    CHECK(r.count(Kind::Hide) == 0);
}

// ---- CA-b6: la biblioteca (cajon) sigue accesible desde la franja
// ---------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws114 widget: the library icon of the strip opens and closes the drawer over Rack and Chain",
                 "[ws114][widget][modebar][cab6]")
{
    Rig r;
    auto& view = *r.rack;
    auto& icon = view.modeBar().libraryButton();
    CHECK(icon.isVisible());
    CHECK(icon.getWidth() >= minTouchTarget(Density::Normal));
    CHECK(icon.getX() < view.modeBar().paletteButton().getX()); // antes de la paleta y de Ajustes
    CHECK(icon.getRight() <= view.modeBar().paletteButton().getX());
    CHECK(icon.text().isEmpty());
    CHECK(icon.getTitle() == "Biblioteca de plugins");
    // Sobre el Rack: el Rack sigue a la vista detras
    icon.onClick();
    CHECK(view.pluginsVisible());
    CHECK(view.rackVisible());
    CHECK(view.nav().mode == Mode::Rack);
    CHECK(view.nav().layer == Layer::Library);
    CHECK(icon.isToggled());
    CHECK(r.toggled(Mode::Rack));
    icon.onClick(); // el mismo icono la cierra
    CHECK_FALSE(view.pluginsVisible());
    CHECK_FALSE(icon.isToggled());
    CHECK(view.nav().layer == Layer::None);
    // Sobre la Cadena: la Cadena sigue a la vista y se vuelve a ella
    view.modeBar().modeButton(Mode::Chain).onClick();
    REQUIRE(view.chainVisible());
    icon.onClick();
    CHECK(view.pluginsVisible());
    CHECK(view.chainShown());
    CHECK(view.nav().mode == Mode::Chain);
    CHECK(r.toggled(Mode::Chain));
    icon.onClick();
    CHECK_FALSE(view.pluginsVisible());
    CHECK(view.chainVisible());
    // Desde otro modo pasa al Rack
    view.modeBar().modeButton(Mode::Cues).onClick();
    REQUIRE(view.snapshotsVisible());
    icon.onClick();
    CHECK(view.pluginsVisible());
    CHECK_FALSE(view.snapshotsVisible());
    CHECK(view.nav().mode == Mode::Rack);
    view.pluginsView()->onClose();
    // Con el panel de un plugin abierto: lo cierra (editor.hide) y abre el cajon
    view.modeBar().modeButton(Mode::Rack).onClick();
    REQUIRE(view.runAction("plugin:pl3") == "ok");
    REQUIRE(view.pluginScreenVisible());
    icon.onClick();
    CHECK(view.pluginsVisible());
    CHECK_FALSE(view.pluginScreenVisible());
    CHECK(r.count(Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: with SHOW the library icon is dimmed with its reason and opens nothing",
                 "[ws114][widget][modebar][show][cab6]")
{
    Rig r;
    auto& view = *r.rack;
    auto& icon = view.modeBar().libraryButton();
    CHECK_FALSE(view.modeBar().libraryBlocked());
    CHECK(icon.getAlpha() == 1.0f);
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    CHECK(view.modeBar().libraryBlocked());
    CHECK(icon.getAlpha() < 1.0f);
    CHECK(icon.getTitle().contains("SHOW"));
    icon.onClick();
    CHECK_FALSE(view.pluginsVisible()); // el cajon no se abre con SHOW (invariante 5)
    CHECK(r.lastNotice().find("SHOW") != std::string::npos);
    REQUIRE(r.engine->setShowMode(false) == CommandResult::Ok);
    CHECK_FALSE(view.modeBar().libraryBlocked());
    CHECK(icon.getAlpha() == 1.0f);
    icon.onClick();
    CHECK(view.pluginsVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: status texts keep their accents (no double encoding)",
                 "[ws114][widget][strings]")
{
    auto engine = demoEngine();
    RackViewOptions options;
    options.animate = false;
    RackView view(*engine, options); // sin biblioteca y sin manejador de Ajustes
    view.setSize(1366, 768);
    const auto last = [&] { return alertsprobe::rackNotices(view).queue().items().back().text; };
    view.modeBar().settingsButton().onClick();
    CHECK(last() == "Ajustes: vista a\xc3\xban no disponible en esta demo");
    view.runAction("view:plugins");
    CHECK(last() == "La biblioteca de plugins a\xc3\xban no est\xc3\xa1 conectada");
    CHECK(last().find("\xc3\x83") == std::string::npos);
}
