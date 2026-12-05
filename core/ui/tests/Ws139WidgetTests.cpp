// WS-139: fila unica del panel de edicion y Cues sin fila «‹ Rack». Widgets JUCE SIN ventana (nada en el escritorio)
// sobre MockEngine. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/ChainTabs.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackBars.h"
#include "backlinedsp/ui/SnapshotsView.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>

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

struct Rig
{
    Rig(Density d, int width, int height) : engine(demoEngine()), view(*engine)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(width, height);
        view.onClose = [this] { ++closed; };
        engine->setListener([this](const RackChange&) { view.refresh(); });
        view.showPlugin(PluginId{3});
    }
    ~Rig()
    {
        engine->setListener({});
    }
    std::unique_ptr<MockEngine> engine;
    PluginScreen view;
    int closed = 0;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws139 widget: the panel chrome is one row of ctl + 2 barPad", "[ws139][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        INFO((d == Density::Touch ? "Tactil" : "Normal"));
        Rig rig(d, 1366, d == Density::Touch ? 900 : 768);
        const auto m = layoutFor(d, currentTextScale());
        const int row = m.ctl + 2 * m.barPad;
        CHECK(PluginScreen::headerHeight(d) == row);
        CHECK(rig.view.bodyBounds().getY() == row); // el hueco empieza justo bajo la fila unica
        // Con la barra superior y la franja de modos el cromo cabe en 180 px (Normal) y 216 px (Tactil)
        const int chrome =
            RackTopBar::preferredHeight(d) + RackModeBar::preferredHeight(d) + rig.view.bodyBounds().getY();
        CHECK(chrome <= (d == Density::Touch ? 216 : 180));
        // Pestanas y botones dentro de la fila, con objetivo tactil
        CHECK(rig.view.headerBounds().contains(rig.view.stripBounds()));
        CHECK(rig.view.stripBounds().getHeight() >= m.ctl);
        for (auto* b : {&rig.view.backButton(), &rig.view.paramsButton(), &rig.view.floatButton()})
        {
            CHECK(rig.view.headerBounds().contains(b->getBounds()));
            CHECK(b->getHeight() >= m.ctl);
            CHECK(b->getWidth() >= m.ctl);
        }
        CHECK(rig.view.editorFit() == FitState::Natural);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws139 widget: the row never overlaps and keeps bypass and the arrows", "[ws139][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const int width : {1024, 1280, 1366, 1920})
        {
            INFO((d == Density::Touch ? "Tactil " : "Normal ") << width);
            Rig rig(d, width, 800);
            const auto& plan = rig.view.barPlan();
            CHECK(plan.fits);
            const auto& tabs = rig.view.stripBounds();
            for (auto* c : std::initializer_list<juce::Component*>{&rig.view.backButton(), &rig.view.paramsButton(),
                                                                   &rig.view.floatButton()})
                CHECK_FALSE(c->getBounds().intersects(tabs));
            CHECK(rig.view.headerBounds().contains(tabs));
            CHECK(tabs.getRight() <= rig.view.getWidth());
        }
}

TEST_CASE_METHOD(JuceFixture, "ws139 widget: the active channel shows its name only while there is room",
                 "[ws139][widget]")
{
    {
        Rig rig(Density::Normal, 1366, 768);
        auto& bar = rig.view.tabsBar();
        REQUIRE(rig.view.barPlan().channelNames);
        bool wide = false;
        for (int i = 0; i < bar.channelButtonCount(); ++i)
            if (bar.channelButton(i)->isCurrent() &&
                bar.channelButton(i)->getWidth() > layoutFor(Density::Normal, currentTextScale()).ctl)
                wide = true;
        CHECK(wide);
    }
    {
        Rig rig(Density::Normal, 1024, 768); // icono: sólo numero y color
        auto& bar = rig.view.tabsBar();
        CHECK_FALSE(rig.view.barPlan().channelNames);
        for (int i = 0; i < bar.channelButtonCount(); ++i)
            if (bar.channelButton(i)->isCurrent())
                CHECK(bar.channelButton(i)->getWidth() <= layoutFor(Density::Normal, currentTextScale()).ctl);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws139 widget: Volver and Esc still close the panel", "[ws139][widget]")
{
    Rig rig(Density::Normal, 1366, 768);
    rig.view.backButton().onClick();
    CHECK(rig.closed == 1);
    CHECK(rig.view.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK(rig.closed == 2);
}

namespace
{
/// Recorre todos los descendientes: ningun boton «Rack» ni nombre accesible «Volver al Rack».
void checkNoRackButton(juce::Component& c)
{
    for (auto* child : c.getChildren())
    {
        if (auto* b = dynamic_cast<WsButton*>(child))
            CHECK_FALSE(b->text().contains("Rack"));
        CHECK_FALSE(child->getTitle().contains("Volver al Rack"));
        checkNoRackButton(*child);
    }
}

/// Ninguna pestana visible queda parcialmente fuera de su zona; el chip «+N» avisa de las que faltan.
void checkTabsWhole(PluginScreen& view, int ctl)
{
    auto& bar = view.tabsBar();
    int hidden = 0;
    for (int i = 0; i < bar.tabCount(); ++i)
    {
        if (!bar.tab(i)->isVisible())
        {
            ++hidden;
            continue;
        }
        const auto where = bar.tabBounds(i);
        CHECK(bar.tabsAreaBounds().contains(where));
        CHECK(bar.getLocalBounds().contains(where));
        CHECK(where.getWidth() >= ctl);
    }
    CHECK(hidden == bar.hiddenTabCount());
    auto* chip = bar.hiddenChip();
    REQUIRE(chip != nullptr);
    CHECK(chip->isVisible() == (hidden > 0));
    if (hidden > 0)
    {
        CHECK(chip->getHeight() >= ctl);
        CHECK(chip->getWidth() >= ctl);
        CHECK(bar.getLocalBounds().contains(chip->getBounds()));
        CHECK_FALSE(chip->getBounds().intersects(bar.addButton().getBounds()));
        for (int i = 0; i < bar.tabCount(); ++i)
            if (bar.tab(i)->isVisible())
                CHECK_FALSE(chip->getBounds().intersects(bar.tabBounds(i)));
    }
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws139 widget: Cues has no Rack button anywhere in its tree", "[ws139][widget]")
{
    auto engine = demoEngine();
    SnapshotsView view(*engine);
    view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    view.setSize(1280, 720);
    checkNoRackButton(view);
}

TEST_CASE_METHOD(JuceFixture, "ws139 widget: tabs are never cut, at 1024 Touch and with the fit notice",
                 "[ws139][widget][tabs]")
{
    for (const int extraPlugins : {0, 3, 7})
        for (const auto d : {Density::Touch, Density::Normal})
            for (const int width : {1024, 1366})
                for (const bool fit : {false, true})
                {
                    INFO((d == Density::Touch ? "Tactil " : "Normal ")
                         << width << " extra " << extraPlugins << " recorte " << fit);
                    auto engine = demoEngine();
                    if (fit)
                        engine->setEditorNaturalSize(PluginId{3}, 1600, 1000);
                    const auto channel = engine->state().channels[1].id;
                    for (int i = 0; i < extraPlugins; ++i)
                        engine->addPlugin(channel, "Plugin nuevo");
                    PluginScreen view(*engine);
                    view.setStyle(Theme(ThemeMode::Dark), d);
                    view.setSize(width, 800);
                    engine->setListener([&](const RackChange&) { view.refresh(); });
                    view.showPlugin(PluginId{3});
                    // WS-209 (c): las pestañas de la fila pasaron a la columna de la cadena; aquí se prueba la franja
                    view.tabsBar().setPluginTabsVisible(true);
                    view.resized();
                    checkTabsWhole(view, layoutFor(d, currentTextScale()).ctl);
                    if (fit)
                        CHECK(view.editorFit() != FitState::Natural);
                }
}

TEST_CASE_METHOD(JuceFixture, "ws139 widget: a hidden tab is reachable from the chip", "[ws139][widget][tabs]")
{
    auto engine = demoEngine();
    const auto channel = engine->state().channels[1].id;
    for (int i = 0; i < 7; ++i)
        engine->addPlugin(channel, "Plugin nuevo");
    PluginScreen view(*engine);
    view.setStyle(Theme(ThemeMode::Dark), Density::Touch);
    view.setSize(1024, 800);
    engine->setListener([&](const RackChange&) { view.refresh(); });
    view.showPlugin(PluginId{3});
    // WS-209 (c): las pestañas de la fila pasaron a la columna de la cadena; aquí se prueba la franja con pestañas
    view.tabsBar().setPluginTabsVisible(true);
    view.resized();
    auto& bar = view.tabsBar();
    REQUIRE(bar.hiddenTabCount() > 0);
    REQUIRE(bar.hiddenChip() != nullptr);
    CHECK(bar.hiddenChip()->getTitle().contains("Más pestañas"));
    // El menu es asincrono: aqui se comprueba que cada pestana oculta es un plugin de la cadena que `onTab` puede
    // elegir
    int hiddenCount = 0;
    for (int i = 0; i < bar.tabCount(); ++i)
        if (!bar.tab(i)->isVisible())
        {
            ++hiddenCount;
            CHECK(bar.model().tabs[static_cast<std::size_t>(i)].plugin.isValid());
        }
    CHECK(hiddenCount == bar.hiddenTabCount());
}

TEST_CASE_METHOD(JuceFixture, "ws139 widget: a plugin without its own editor shows a one-line note, not a banner",
                 "[ws139][widget][noeditor]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        auto engine = demoEngine();
        engine->setHasEditor(PluginId{2}, false);
        PluginScreen view(*engine);
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1366, 800);
        engine->setListener([&](const RackChange&) { view.refresh(); });
        view.showPlugin(PluginId{2});
        // WS-092: sin aviso (el banner es para errores); WS-139: nota discreta de una linea dentro del hueco
        CHECK(view.bannerText().isEmpty());
        CHECK(view.bannerBounds().isEmpty());
        CHECK(view.noEditorNoteText().contains("Sin editor propio"));
        CHECK_FALSE(view.noEditorNoteBounds().isEmpty());
        CHECK(view.bodyBounds().contains(view.noEditorNoteBounds())); // dentro del hueco: no anade cromo
        CHECK(view.noEditorNoteBounds().getHeight() <= 28);
        CHECK(view.noEditorNoteBounds().getBottom() <= view.bodyBounds().getBottom());
        CHECK(view.bodyBounds().getY() == PluginScreen::headerHeight(d));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws139 widget: bypass and listen say their state in the accessible title",
                 "[ws139][widget]")
{
    Rig rig(Density::Normal, 1366, 768);
    CHECK(rig.view.bypassToggle().getTitle() == "Bypass: inactivo");
    rig.view.toggleBypass();
    CHECK(rig.view.bypassToggle().getTitle() == "Bypass: activo");
    CHECK(rig.view.bypassToggle().isToggled());
}
