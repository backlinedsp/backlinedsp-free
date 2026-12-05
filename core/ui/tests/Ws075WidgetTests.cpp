// WS-075: el Rack v2 sobre el motor simulado: tiras con tarjetas, medidores y fader grandes, M/S/B y sección de salida,
// en una o dos filas y sin scroll horizontal. Sin ventanas reales, sin dispositivos y sin entrada simulada: los toques
// son las mismas llamadas que hacen los widgets. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ColumnLayout.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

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
    ~JuceFixture()
    {
        setCurrentTextScale(TextScale::Normal);
    }
};

std::unique_ptr<MockEngine> makeEngine(MockScenario scenario = MockScenario::Demo,
                                       EditionLimits limits = kReferenceLimits)
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, engine, error));
    return engine;
}

EditionLimits unlimitedPlugins()
{
    auto limits = kReferenceLimits;
    limits.pluginInstances = EditionLimits::kUnlimited;
    return limits;
}

/// Las partes de una tira que se tocan o se ven, en coordenadas de la tira. La zona de tarjetas ocupa lo que usan sus
/// tarjetas (el resto de `Z` es de las filas de envíos y «Añadir»).
std::vector<std::pair<std::string, juce::Rectangle<int>>> partsOf(ChannelColumn& c)
{
    std::vector<std::pair<std::string, juce::Rectangle<int>>> out;
    const auto add = [&](const char* name, juce::Component& part)
    {
        if (part.isVisible() && !part.getBounds().isEmpty())
            out.emplace_back(name, part.getBounds());
    };
    add("graph", c.graphIcon());
    add("name", c.nameButton()); // WS-209 (a), WS-225 (a2): el nombre es el botón
    add("menu", c.menuButton());
    add("cards", c.cards());
    add("sends", c.sendsRow());
    add("add", c.addZone());
    add("in", c.inMeter());
    add("out", c.outMeter());
    add("fader", c.fader());
    add("mute", c.muteToggle());
    add("solo", c.soloToggle());
    add("bypass", c.bypassToggle());
    return out;
}

std::string overlaps(ChannelColumn& c)
{
    std::string problems;
    const auto parts = partsOf(c);
    const auto inside = c.getLocalBounds();
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        if (!inside.contains(parts[i].second))
            problems += parts[i].first + " fuera de la tira\n";
        for (std::size_t j = i + 1; j < parts.size(); ++j)
        {
            const auto inter = parts[i].second.getIntersection(parts[j].second);
            if (!inter.isEmpty())
                problems += parts[i].first + " solapa con " + parts[j].first + "\n";
        }
    }
    return problems;
}

PluginId firstPlugin(MockEngine& e, int channelIndex = 0)
{
    return e.state().channels[static_cast<std::size_t>(channelIndex)].slots.front().id;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws075 widget: every strip part is inside the strip and none overlaps, in every window",
                 "[ws075][widgets][layout]")
{
    struct Window
    {
        Density density;
        int w, h;
    };
    // Alto = ventana menos barras (v1) aproximadamente: se prueban tamanos tipicos y los minimos de WS-085.
    const Window windows[] = {{Density::Normal, 1366, 600}, {Density::Normal, 1920, 900},
                              {Density::Normal, 1024, 500}, {Density::Touch, 1180, 560},
                              {Density::Touch, 1920, 900},  {Density::Compact, 1280, 560}};
    int audited = 0;
    for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
    {
        setCurrentTextScale(scale);
        for (const auto& w : windows)
        {
            auto engine = makeEngine(MockScenario::Stress, unlimitedPlugins());
            RackView view(*engine, {w.density, ThemeMode::Dark, false});
            const int bars = RackTopBar::preferredHeight(w.density) + RackModeBar::preferredHeight(w.density);
            view.setSize(w.w, bars + w.h);
            INFO("densidad " << densityName(w.density) << " " << w.w << "x" << w.h << " texto "
                             << static_cast<int>(scale));
            REQUIRE(view.columnCount() == 5);
            for (int i = 0; i < view.columnCount(); ++i)
            {
                const auto problems = overlaps(*view.column(i));
                INFO(problems);
                CHECK(problems.empty());
                ++audited;
            }
        }
    }
    CHECK(audited == 90);
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: columns and output follow the grid and there is no horizontal scroll",
                 "[ws075][widgets][layout]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto size : {std::pair{1366, 700}, std::pair{1920, 1000}, std::pair{1280, 760}})
        {
            auto engine = makeEngine();
            RackView view(*engine, {density, ThemeMode::Dark, false});
            view.setSize(size.first, size.second);
            const auto& grid = view.grid();
            REQUIRE(grid.strips.size() == static_cast<std::size_t>(view.columnCount()));
            for (int i = 0; i < view.columnCount(); ++i)
            {
                const auto b = view.column(i)->getBounds();
                const auto& r = grid.strips[static_cast<std::size_t>(i)];
                CHECK(b.getX() == r.x);
                CHECK(b.getY() == r.y);
                CHECK(b.getWidth() == r.w);
                CHECK(b.getHeight() == r.h);
                CHECK(b.getRight() <= view.getWidth());
            }
            const auto out = view.outputSection().getBounds();
            CHECK(out.getX() == grid.output.x);
            CHECK(out.getRight() <= view.getWidth());
            // Nunca scroll horizontal: el contenido mide lo que el area visible. Vertical, sólo con varias filas.
            CHECK(view.getWidth() >= out.getRight());
            if (grid.rows == 1)
                CHECK_FALSE(view.scrollsVertically());
        }
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: a narrow window uses two rows, the output goes in the second",
                 "[ws075][widgets][layout]")
{
    auto engine = makeEngine(MockScenario::FixtureOnly);
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    // WS-205: cada fila lleva además el pie con la ruta (48 px en Normal): dos filas sin desplazamiento piden 820 de
    // alto (con 780 siguen siendo dos filas, pero la ventana se desplaza).
    view.setSize(860, 780);
    REQUIRE(view.columnCount() == 4);
    CHECK(view.grid().rows == 2);
    CHECK(view.scrollsVertically());
    view.setSize(860, 820);
    CHECK(view.grid().rows == 2);
    CHECK(view.column(0)->getY() == view.column(1)->getY());
    CHECK(view.column(2)->getY() > view.column(0)->getBottom());
    CHECK(view.outputSection().getY() == view.column(2)->getY());
    CHECK(view.outputSection().getRight() <= 860);
    for (int i = 0; i < 4; ++i)
        CHECK(view.column(i)->getRight() <= 860);
    CHECK_FALSE(view.scrollsVertically());
    for (int i = 0; i < 4; ++i)
        CHECK(overlaps(*view.column(i)).empty());
    // Al ensanchar vuelve a una sola fila.
    view.setSize(1366, 700);
    CHECK(view.grid().rows == 1);
    CHECK(view.column(0)->getY() == view.column(3)->getY());
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: the card zone gets the strip width minus the padding and the effective Hc",
                 "[ws075][widgets][cards]")
{
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 700);
    const auto m = layoutFor(Density::Normal, TextScale::Normal);
    for (int i = 0; i < view.columnCount(); ++i)
    {
        auto& column = *view.column(i);
        const auto size = column.cards().zoneSize();
        CHECK(size.x == column.getWidth() - 2 * m.stripPad);
        // WS-205: al pie de cada tira va la ruta (y, si manda a buses, la fila de envíos): sale del presupuesto `Z`.
        const int footer = stripFooterHeight(m, column.view().active ? 1 : 0);
        CHECK(size.y == cardZoneHeight(m, view.grid().clientHeight) - footer);
        CHECK(column.cards().getWidth() == size.x);
        CHECK(column.cards().stripLayout().fader == faderHeight(m, view.grid().clientHeight));
        // sc + F + Z (con el pie) es el alto de la tira: no sobra ni falta un pixel.
        CHECK(stripChrome(m) + column.cards().stripLayout().fader + size.y + footer == column.getHeight());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: the cards are the real plugins of the channel and slotBounds finds them",
                 "[ws075][widgets][cards]")
{
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 700);
    auto& first = *view.column(0);
    const auto& slots = engine->state().channels[0].slots;
    REQUIRE(slots.size() == 2);
    for (const auto& slot : slots)
    {
        REQUIRE(first.cards().cardFor(slot.id) != nullptr);
        CHECK(first.cards().cardFor(slot.id)->isVisible());
        const auto b = first.slotBounds(slot.id);
        CHECK_FALSE(b.isEmpty());
        CHECK(first.getLocalBounds().contains(b));
        CHECK(first.containsPlugin(slot.id));
    }
    // El plugin de otro canal no esta aqui.
    const auto foreign = firstPlugin(*engine, 1);
    CHECK_FALSE(first.containsPlugin(foreign));
    CHECK(first.slotBounds(foreign).isEmpty());
    // Las dos tarjetas no se solapan y estan en orden de cadena.
    CHECK(first.slotBounds(slots[0].id).getBottom() <= first.slotBounds(slots[1].id).getY());
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: the fader sets the trim of the channel through the source",
                 "[ws075][widgets][fader]")
{
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 700);
    auto& column = *view.column(1);
    CHECK(column.fader().valueDb() == engine->state().channels[1].gainDb);
    column.fader().setValueDb(-6.0f, true); // lo que hace arrastrar el tirador
    CHECK(engine->state().channels[1].gainDb == -6.0f);
    CHECK(column.fader().valueText().contains(juce::String::fromUTF8("\xe2\x88\x92"
                                                                     "6,0")));
    // El estado de la fuente manda: un cambio externo mueve el tirador sin repetir el comando.
    engine->setTrimDb(ChannelId{2}, -12.0f);
    CHECK(column.fader().valueDb() == -12.0f);
    // Doble toque / Inicio = 0 dB.
    column.fader().setValueDb(0.0f, true);
    CHECK(engine->state().channels[1].gainDb == 0.0f);
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: M S and B reach the source and follow its state",
                 "[ws075][widgets][toggles]")
{
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 700);
    auto& column = *view.column(0);
    CHECK_FALSE(column.muteToggle().isActive());
    column.muteToggle().toggle();
    CHECK(engine->state().channels[0].mute);
    CHECK(column.muteToggle().isActive());
    column.soloToggle().toggle();
    CHECK(engine->state().channels[0].solo);
    column.bypassToggle().toggle();
    for (const auto& slot : engine->state().channels[0].slots)
        CHECK(slot.bypass);
    CHECK(column.bypassToggle().isActive());
    // Y al reves: la fuente cambia y la tira lo refleja.
    engine->setMute(ChannelId{1}, false);
    CHECK_FALSE(column.muteToggle().isActive());
    // Mantienen el objetivo tactil y no dependen del hover.
    CHECK(column.muteToggle().getHeight() >= minTouchTarget(Density::Normal));
    CHECK(column.muteToggle().getWidth() >= minTouchTarget(Density::Normal));
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: M S B stay available in SHOW but add and move are locked",
                 "[ws075][widgets][show]")
{
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 700);
    CHECK(view.column(0)->addZone().isVisible());
    CHECK(view.runAction("show:1") == "ok");
    auto& column = *view.column(0);
    CHECK_FALSE(column.addZone().isVisible()); // SHOW: sin zona "Anadir"
    column.muteToggle().toggle();              // M/S/B siguen activos con SHOW
    CHECK(engine->state().channels[0].mute);
    CHECK(view.outputSection().locked());
    auto preview = column.makeMenuPreview(firstPlugin(*engine), 240);
    REQUIRE(preview != nullptr);
    CHECK(view.runAction("show:0") == "ok");
    CHECK(column.addZone().isVisible());
    CHECK_FALSE(view.outputSection().locked());
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: the output section has one meter per output in use and opens I/O on a tap",
                 "[ws075][widgets][output]")
{
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 700);
    auto& out = view.outputSection();
    CHECK(out.outputs() == usedOutputs(engine->state()));
    CHECK(out.meterCount() == static_cast<int>(out.outputs().size()));
    CHECK(out.hiddenCount() == 0);
    CHECK(out.getWidth() == outWidth(layoutFor(Density::Normal, TextScale::Normal), out.meterCount()));
    CHECK(out.getHeight() == view.column(0)->getHeight()); // mide lo mismo que las tiras
    CHECK(out.getRight() == view.getWidth() - metricsFor(Density::Normal).margin);

    // Niveles reales del motor simulado.
    engine->update(0.5);
    engine->update(1.7);
    out.setLevels(engine->outputMeters(), 5000);
    CHECK(out.meter(0)->levels().rmsDb > kMinDb);

    CHECK_FALSE(view.ioVisible());
    CHECK(view.runAction("output") == "ok"); // un toque abre I/O
    CHECK(view.ioVisible());
    view.runAction("view:rack");
    CHECK_FALSE(view.ioVisible());
    view.runAction("show:1");
    CHECK(view.runAction("output") == "bloqueado"); // con SHOW no
    CHECK_FALSE(view.ioVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: with more than eight outputs it shows eight meters and a +N line",
                 "[ws075][widgets][output]")
{
    OutputSection out;
    out.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    std::vector<int> physical;
    for (int i = 1; i <= 11; ++i)
        physical.push_back(i);
    out.setOutputs(physical);
    out.setSize(outWidth(layoutFor(Density::Normal, TextScale::Normal), 8), 600);
    CHECK(out.meterCount() == 8);
    CHECK(out.hiddenCount() == 3);
    CHECK(out.meter(0)->getHeight() > 100);
    // Los medidores no se solapan ni salen de la seccion.
    for (int i = 0; i < out.meterCount(); ++i)
    {
        CHECK(out.getLocalBounds().contains(out.meter(i)->getBounds()));
        if (i > 0)
            CHECK(out.meter(i)->getX() >= out.meter(i - 1)->getRight());
    }
    // Sin SHOW, un toque llama a onOpenIo; con SHOW, no.
    int taps = 0;
    out.onOpenIo = [&] { ++taps; };
    out.activate();
    out.setLocked(true);
    out.activate();
    CHECK(taps == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: meters keep the peak and light the clip box", "[ws075][widgets][meters]")
{
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 700);
    auto& column = *view.column(0);
    ChannelMeters hot;
    hot.in = {3.0f, -10.0f};
    hot.out = {-12.0f, -20.0f};
    column.setMeters(hot);
    CHECK(column.inMeter().clip());
    CHECK(column.inMeter().holdDb() == 3.0f);
    CHECK_FALSE(column.outMeter().clip());
    CHECK(column.outMeter().holdDb() == -12.0f);
    CHECK(column.inMeter().levels().rmsDb == -10.0f);
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: the recall preview marks cards, fader and mute with amber dots",
                 "[ws075][widgets][preview]")
{
    auto engine = makeEngine();
    engine->recallSnapshot(engine->state().snapshots[0].id);
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 700);
    bool any = false;
    view.previewSnapshot(1, true);
    for (int i = 0; i < view.columnCount(); ++i)
        any = any || view.column(i)->preview().any();
    CHECK(any);
    CHECK(view.previewing());
    // El punto no cambia la disposicion ni crea otro componente.
    for (int i = 0; i < view.columnCount(); ++i)
        CHECK(overlaps(*view.column(i)).empty());
    const auto image = view.createComponentSnapshot(view.getLocalBounds(), true, 1.0f);
    CHECK(image.isValid());
    view.previewSnapshot(1, false);
    for (int i = 0; i < view.columnCount(); ++i)
        CHECK_FALSE(view.column(i)->preview().any());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws075 widget: a tap on a card unfolds its mini-panel, or opens the plugin screen if it does not fit",
                 "[ws075][widgets][cards]")
{
    auto engine = makeEngine();
    const auto plugin = firstPlugin(*engine);
    {
        RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
        view.setSize(1920, 1000); // sitio de sobra: abre el panel en linea
        CHECK(view.runAction("card:" + toString(plugin)) == "abierto");
        CHECK(view.column(0)->cards().panel() != nullptr);
        CHECK_FALSE(view.pluginScreenVisible());
        CHECK(view.runAction("card:" + toString(plugin)) == "plegado");
        CHECK(view.column(0)->cards().panel() == nullptr);
        CHECK(overlaps(*view.column(0)).empty());
    }
    {
        RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
        view.setSize(1024, 420); // no cabe ningun panel: el toque abre la pantalla de plugin
        CHECK(view.runAction("card:" + toString(plugin)) == "pantalla");
        CHECK(view.pluginScreenVisible());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: panel:open and panel:close drive the mini-panels without leaving the Rack",
                 "[ws075][widgets][cards]")
{
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1920, 1000);
    const auto text = view.runAction("panel:open");
    CHECK(text.find("paneles abiertos") != std::string::npos);
    CHECK(view.currentView() == RackView::MainView::Rack);
    int open = 0;
    for (int i = 0; i < view.columnCount(); ++i)
        open += view.column(i)->cards().panel() != nullptr ? 1 : 0;
    CHECK(open >= 1);
    for (int i = 0; i < view.columnCount(); ++i)
        CHECK(overlaps(*view.column(i)).empty()); // el panel no pisa las filas de "Anadir"
    view.runAction("panel:close");
    for (int i = 0; i < view.columnCount(); ++i)
        CHECK(view.column(i)->cards().panel() == nullptr);
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: pinning a plugin is a UI preference per session and survives a restart",
                 "[ws075][widgets][pin]")
{
    const auto dir =
        std::filesystem::temp_directory_path() / ("ws075-ui-prefs-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(dir);
    auto engine = makeEngine(MockScenario::Stress, unlimitedPlugins());
    const auto plugin = firstPlugin(*engine);
    {
        RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
        view.setUiPrefsDirectory(dir);
        view.setSize(1366, 700);
        CHECK(view.runAction("pin:" + toString(plugin)) == "fijado");
        CHECK(std::filesystem::exists(dir / UiPrefs::kFileName));
        const auto& slots = view.column(0)->cards().slots();
        CHECK(std::any_of(slots.begin(), slots.end(), [&](const SlotView& s) { return s.id == plugin && s.pinned; }));
    }
    {
        RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
        view.setUiPrefsDirectory(dir); // otro arranque: sigue fijado
        view.setSize(1366, 700);
        const auto& slots = view.column(0)->cards().slots();
        CHECK(std::any_of(slots.begin(), slots.end(), [&](const SlotView& s) { return s.id == plugin && s.pinned; }));
        CHECK(view.runAction("pin:" + toString(plugin)) == "suelto");
        CHECK(view.runAction("pin:pl999") == "plugin no encontrado");
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: ideal height shows five full cards per strip without +N",
                 "[ws075][widgets][layout]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        auto engine = makeEngine(MockScenario::Stress, unlimitedPlugins());
        RackView view(*engine, {density, ThemeMode::Dark, false});
        view.setSize(1920, view.idealHeight(5));
        for (int i = 0; i < 4; ++i)
        {
            const auto& layout = view.column(i)->cards().stripLayout();
            INFO("tira " << i << " densidad " << densityName(density));
            CHECK(layout.hidden == 0);
            CHECK(layout.form == CardForm::Full);
            CHECK(layout.visible.size() == 5);
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: when cards do not fit, +N more appears and opens the chain view",
                 "[ws075][widgets][cards]")
{
    auto engine = makeEngine(MockScenario::Stress, unlimitedPlugins());
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1280, 560);
    auto& column = *view.column(0);
    REQUIRE(column.cards().stripLayout().hidden > 0);
    REQUIRE(column.cards().moreCard() != nullptr);
    CHECK(column.cards().moreCard()->isVisible());
    CHECK_FALSE(column.addZone().isVisible()); // sin sitio no hay zona "Anadir"
    CHECK(overlaps(column).empty());
    CHECK_FALSE(view.chainVisible());
    column.cards().moreCard()->onActivate();
    CHECK(view.chainVisible());
    CHECK(view.chainView()->channel() == ChannelId{1});
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: showing thumbnails is a preference passed to every strip",
                 "[ws075][widgets][cards]")
{
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 700);
    CHECK(view.showThumbnails());
    view.setShowThumbnails(false);
    for (int i = 0; i < view.columnCount(); ++i)
        CHECK_FALSE(view.column(i)->cards().showThumbnails());
    view.setShowThumbnails(true);
    for (int i = 0; i < view.columnCount(); ++i)
        CHECK(view.column(i)->cards().showThumbnails());
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: the thumbnails preference also reaches the chain view",
                 "[ws075][widgets][cards]")
{
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 700);
    view.setShowThumbnails(false);
    view.showChain(true, ChannelId{1}); // creada despues de fijar la preferencia
    REQUIRE(view.chainView() != nullptr);
    CHECK_FALSE(view.chainView()->showThumbnails());
    view.setShowThumbnails(true); // ya creada
    CHECK(view.chainView()->showThumbnails());
    view.setShowThumbnails(false);
    CHECK_FALSE(view.chainView()->showThumbnails());
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: adding and removing channels rebuilds strips and the grid",
                 "[ws075][widgets][layout]")
{
    auto engine = makeEngine(MockScenario::FixtureOnly, EditionLimits::unlimited());
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 700);
    REQUIRE(view.columnCount() == 4);
    CHECK(view.grid().strips.size() == 4);
    CHECK(view.runAction("addch") == "ok");
    CHECK(view.columnCount() == 5);
    CHECK(view.grid().strips.size() == 5);
    CHECK(view.grid().stripWidth <
          layoutRackGrid(layoutFor(Density::Normal, TextScale::Normal), 1366, 700, 4, 2).stripWidth);
    CHECK(view.column(4)->getRight() <= view.outputSection().getX());
    for (int i = 0; i < view.columnCount(); ++i)
        CHECK(overlaps(*view.column(i)).empty());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws075 widget: the header shows number, name and source and the buttons keep a touch target",
                 "[ws075][widgets][header]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        auto engine = makeEngine();
        RackView view(*engine, {density, ThemeMode::Dark, false});
        view.setSize(1366, 800);
        const int target = minTouchTarget(density);
        for (int i = 0; i < view.columnCount(); ++i)
        {
            auto& column = *view.column(i);
            CHECK(column.menuButton().isVisible());
            CHECK(column.menuButton().getWidth() >= target);
            CHECK(column.menuButton().getHeight() >= target);
            CHECK(column.getTitle().startsWith(juce::String("Canal ") + juce::String(i + 1)));
            CHECK(sourceCaption(column.view()) == sourceCaption(engine->state().channels[static_cast<std::size_t>(i)]));
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws075 widget: switching density and theme keeps the layout valid",
                 "[ws075][widgets][layout]")
{
    auto engine = makeEngine(MockScenario::Stress, unlimitedPlugins());
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 800);
    for (const auto density : {Density::Touch, Density::Compact, Density::Normal})
        for (const auto mode : {ThemeMode::Light, ThemeMode::Dark})
        {
            view.setDensity(density);
            view.setThemeMode(mode);
            CHECK(view.density() == density);
            REQUIRE(view.grid().strips.size() == 5);
            for (int i = 0; i < view.columnCount(); ++i)
            {
                CHECK(view.column(i)->density() == density);
                CHECK(view.column(i)->themeMode() == mode);
                CHECK(overlaps(*view.column(i)).empty());
            }
            CHECK(view.outputSection().density() == density);
        }
}
