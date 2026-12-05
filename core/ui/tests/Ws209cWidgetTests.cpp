// WS-209 (c): columna izquierda de la pantalla de plugin (la cadena del canal en tarjetas) sobre el Rack completo con
// MockEngine (widgets JUCE sin ventana: nada en el escritorio, ninguna entrada simulada, ningún dispositivo; las
// órdenes `editor.*` van al motor simulado). Cubre la fila sin pestañas, las tarjetas, el cambio de plugin sin
// `editor.close`, ON/BYP, «+ Plugin» (y SHOW), el plegado a mano (un solo `editor.show`) y su persistencia, las
// miniaturas (sólo visibles, una vez, sin refresh, respetando la preferencia) y el desplazamiento con 8 plugins.
// Nombres de TEST_CASE sólo ASCII.

#include "ChainTestSupport.h"
#include "TestTmp.h" // WS-250
#include "backlinedsp/ui/PanelSideColumns.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;
using Kind = MockEngine::EditorCall::Kind;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct ScaleGuard
{
    ScaleGuard() : saved(currentTextScale())
    {
    }
    ~ScaleGuard()
    {
        setCurrentTextScale(saved);
    }
    TextScale saved;
};

/// 1 «Voz» [pl1 EQ voz, pl2 Comp voz, pl3 Gate], 2 «Bajo» [pl4], 3 «Vacio».
SessionModel session()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}, PluginId{3}};
    auto bajo = makeChannel(2, "Bajo", 2, 2);
    bajo.chain = {PluginId{4}};
    auto vacio = makeChannel(3, "Vacio", 3, 3);
    s.channels = {voz, bajo, vacio};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Gate"), makePlugin(4, "Comp bajo")};
    s.nextId.ch = 4;
    s.nextId.pl = 5;
    return s;
}

struct Rig
{
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768, bool autoOpen = false,
                 const std::filesystem::path& prefsDir = {}, const SessionModel* custom = nullptr,
                 const EditionLimits* limits = nullptr)
        : density(d)
    {
        engine = std::make_unique<MockEngine>(custom != nullptr ? *custom : session(),
                                              limits != nullptr ? *limits : EditionLimits::unlimited());
        for (std::uint32_t n = 1; n <= 4; ++n)
        {
            engine->setHasEditor(pl(n), true);
            engine->setEditorNaturalSize(pl(n), 800, 536);
        }
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        if (!prefsDir.empty())
            rack->setUiPrefsDirectory(prefsDir);
        rack->onPluginScreenCreated = [autoOpen](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(autoOpen);
        };
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
        rack->setSize(width, height);
    }
    PluginScreen& open(std::uint32_t plugin)
    {
        rack->showPluginScreen(true, pl(plugin));
        REQUIRE(rack->pluginScreenVisible());
        return *rack->pluginScreen();
    }
    int count(Kind kind, std::optional<PluginId> plugin = std::nullopt) const
    {
        int n = 0;
        for (const auto& c : engine->editorCalls())
            n += c.kind == kind && (!plugin || c.plugin == *plugin) ? 1 : 0;
        return n;
    }
    void natural(std::uint32_t plugin, int w, int h)
    {
        engine->setEditorNaturalSize(pl(plugin), w, h);
    }
    const SlotView& slot(std::uint32_t channel, int index) const
    {
        for (const auto& c : engine->state().channels)
            if (c.id == ch(channel))
                return c.slots[static_cast<std::size_t>(index)];
        FAIL("canal inexistente");
        return engine->state().channels.front().slots.front();
    }
    Density density;
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

bool disjoint(const juce::Rectangle<int>& a, const juce::Rectangle<int>& b)
{
    return !a.intersects(b);
}

juce::File tempDir(const char* name)
{
    static const backlinedsp::testing::ScratchDir scratch(
        "ws209c"); // WS-250: dentro de build/, no en la carpeta del sistema
    auto dir = juce::File(juce::String::fromUTF8(scratch.path().string().c_str()))
                   .getChildFile("ws209c-" + juce::String(name));
    dir.deleteRecursively();
    dir.createDirectory();
    return dir;
}
} // namespace

// ---- c-CA2: la fila ------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws209c widget: the row keeps the channel selector and shows the active title, no tabs",
                 "[ws209][ws209c][widget]")
{
    Rig r;
    auto& s = r.open(2);
    auto& bar = s.tabsBar();
    CHECK_FALSE(bar.pluginTabsVisible());
    CHECK(bar.channelButtonCount() == 3);
    int current = 0;
    for (int i = 0; i < bar.channelButtonCount(); ++i)
    {
        CHECK(bar.channelButton(i)->isVisible());
        current += bar.channelButton(i)->isCurrent() ? 1 : 0;
    }
    CHECK(current == 1);
    for (int i = 0; i < bar.tabCount(); ++i)
        CHECK_FALSE(bar.tab(i)->isVisible());
    CHECK_FALSE(bar.addButton().isVisible());
    CHECK((bar.hiddenChip() == nullptr || !bar.hiddenChip()->isVisible()));
    CHECK(bar.hiddenTabCount() == 0);
    CHECK_FALSE(bar.titleBounds().isEmpty());
    CHECK(bar.model().activeTitle.find("Comp voz") != std::string::npos);
    // un toque en otro canal sigue cambiando de canal
    bar.channelButton(1)->activate();
    CHECK(s.plugin() == pl(4));
}

// ---- c-CA3 / c-CA7: medida y colocación, desplegada y plegada
// ---------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws209c widget: the chain column sits left of the hole, expanded and folded, without overlaps",
                 "[ws209][ws209c][widget][audit]")
{
    ScaleGuard guard;
    for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
        for (const auto d : {Density::Normal, Density::Touch})
            for (const int width : {1024, 1366, 1920})
                for (const bool folded : {false, true})
                {
                    setCurrentTextScale(scale);
                    Rig r(d, width, width == 1920 ? 1080 : (d == Density::Touch ? 900 : 768));
                    for (std::uint32_t n = 1; n <= 4; ++n)
                        r.natural(n, 400, 300); // cabe siempre: este caso mide las columnas, no el plegado automático
                    auto& s = r.open(1);
                    if (folded)
                        s.toggleSideFold();
                    const auto lm = layoutFor(d, scale);
                    const auto m = metricsFor(d);
                    const auto sides =
                        panelSideWidths(lm.ctl, lm.gap, false, 0, 0, panelEdgeGap(d == Density::Touch, lm.gap));
                    INFO("texto " << static_cast<int>(scale) << " densidad " << static_cast<int>(d) << " ancho "
                                  << width << (folded ? " plegada" : " desplegada"));
                    const int leftW = folded ? sides.rail : sides.expanded;
                    const auto col = s.chainColumnBounds();
                    const auto body = s.bodyBounds();
                    REQUIRE(s.chainColumn().isVisible());
                    CHECK(col.getWidth() == leftW);
                    CHECK(col.getX() == m.margin);
                    CHECK(col.getHeight() == body.getHeight());
                    CHECK(col.getY() == body.getY());
                    CHECK(body.getX() == m.margin + leftW + sides.gap);
                    CHECK(body.getWidth() ==
                          s.getWidth() - 2 * m.margin - leftW - sides.right - sides.gap - sides.edge);
                    CHECK(disjoint(col, body));
                    CHECK(disjoint(col, s.channelColumnBounds()));
                    CHECK(disjoint(col, s.headerBounds()));
                    CHECK(s.getLocalBounds().contains(col));
                    CHECK(s.editorPlacement().width == body.getWidth());

                    auto& c = s.chainColumn();
                    const auto local = c.getLocalBounds();
                    CHECK(c.foldButton().getWidth() >= lm.ctl);
                    CHECK(c.foldButton().getHeight() >= lm.ctl);
                    CHECK(c.addButton().getWidth() >= lm.ctl);
                    CHECK(c.addButton().getHeight() >= lm.ctl);
                    CHECK(local.contains(c.foldButton().getBounds()));
                    CHECK(local.contains(c.addButton().getBounds()));
                    CHECK(disjoint(c.foldButton().getBounds(), c.addButton().getBounds()));
                    CHECK(disjoint(c.foldButton().getBounds(), c.viewport().getBounds()));
                    CHECK(disjoint(c.addButton().getBounds(), c.viewport().getBounds()));
                    REQUIRE(c.cardCount() == 3);
                    for (int i = 0; i < c.cardCount(); ++i)
                    {
                        auto* item = c.cardComponent(i);
                        REQUIRE(item != nullptr);
                        CHECK(item->getHeight() >= lm.ctl);
                        CHECK(item->getWidth() >= lm.ctl);
                        if (!folded)
                            CHECK(item->getHeight() == 3 * lm.ctl);
                        if (i > 0)
                            CHECK(disjoint(item->getBounds(), c.cardComponent(i - 1)->getBounds()));
                        CHECK_FALSE(c.cardBounds(i).isEmpty()); // con 3 plugins caben todas
                    }
                }
}

// ---- c-CA3: tarjetas
// ---------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws209c widget: one card per plugin in chain order, the edited one marked, plus the add button",
                 "[ws209][ws209c][widget]")
{
    Rig r;
    auto& s = r.open(2);
    auto& c = s.chainColumn();
    REQUIRE(c.cardCount() == 3);
    CHECK(c.cards()[0].plugin == pl(1));
    CHECK(c.cards()[1].plugin == pl(2));
    CHECK(c.cards()[2].plugin == pl(3));
    CHECK_FALSE(c.cards()[0].current);
    CHECK(c.cards()[1].current);
    CHECK(c.cards()[1].label == "Comp voz");
    CHECK(c.addButton().isVisible());
    CHECK(c.addButton().getAlpha() == 1.0f);
    CHECK_FALSE(c.collapsed());
    // el plugin de otro canal cambia la cadena entera
    s.switchToChannel(ch(2));
    REQUIRE(c.cardCount() == 1);
    CHECK(c.cards()[0].plugin == pl(4));
    CHECK(c.cards()[0].current);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws209c widget: a card switches plugin with editor.hide and editor.open, never editor.close",
                 "[ws209][ws209c][widget][editor]")
{
    Rig r(Density::Normal, 1366, 768, true);
    auto& s = r.open(1);
    REQUIRE(r.count(Kind::Open, pl(1)) == 1);
    const auto before = r.engine->editorCalls().size();
    s.chainColumn().tapCard(2); // pl3
    CHECK(s.plugin() == pl(3));
    const auto calls = r.engine->editorCalls();
    REQUIRE(calls.size() == before + 2);
    CHECK(calls[before].kind == Kind::Hide);
    CHECK(calls[before].plugin == pl(1));
    CHECK(calls[before + 1].kind == Kind::Open);
    CHECK(calls[before + 1].plugin == pl(3));
    CHECK(r.count(Kind::Close) == 0);
    CHECK(s.chainColumn().cards()[2].current);
    // también con la franja plegada
    s.toggleSideFold();
    s.chainColumn().tapCard(0);
    CHECK(s.plugin() == pl(1));
    CHECK(r.count(Kind::Close) == 0);
    r.rack->floatingEditors().closeAll();
}

TEST_CASE_METHOD(JuceFixture, "ws209c widget: ON/BYP of a card sends plugin.bypass, also with SHOW",
                 "[ws209][ws209c][widget]")
{
    Rig r;
    auto& s = r.open(1);
    REQUIRE_FALSE(r.slot(1, 1).bypass);
    s.chainColumn().tapBypass(1);
    CHECK(r.slot(1, 1).bypass);
    CHECK(s.chainColumn().cards()[1].bypass);
    s.chainColumn().tapBypass(1);
    CHECK_FALSE(r.slot(1, 1).bypass);
    r.engine->setShowMode(true);
    s.chainColumn().tapBypass(0);
    CHECK(r.slot(1, 0).bypass); // vivo con SHOW
    CHECK(s.plugin() == pl(1));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws209c widget: + Plugin opens the library after the active plugin; with SHOW it only explains",
                 "[ws209][ws209c][widget]")
{
    Rig r;
    auto& s = r.open(2);
    s.chainColumn().addButton().onClick();
    CHECK(r.rack->pluginsVisible());
    REQUIRE(r.rack->closeLayer());
    // SHOW: atenuado, sin biblioteca ni orden
    Rig show;
    auto& t = show.open(2);
    show.engine->setShowMode(true);
    const auto slots = show.engine->state().channels[0].slots.size();
    CHECK(t.chainColumn().addButton().getAlpha() < 1.0f);
    t.chainColumn().addButton().onClick();
    CHECK_FALSE(show.rack->pluginsVisible());
    CHECK(show.engine->state().channels[0].slots.size() == slots);
    // navegar y ON/BYP siguen vivos
    t.chainColumn().tapCard(0);
    CHECK(t.plugin() == pl(1));
}

// ---- c-CA4: plegar y desplegar
// -----------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws209c widget: folding and unfolding by hand sends exactly one editor.show each",
                 "[ws209][ws209c][widget][editor]")
{
    Rig r(Density::Normal, 1366, 768, true);
    auto& s = r.open(1);
    REQUIRE(r.count(Kind::Open, pl(1)) == 1);
    r.engine->completeDeferredEditorShows();
    s.flushFollow();
    const int openBefore = r.count(Kind::Open);
    const int shows0 = r.count(Kind::Show);
    const auto holeExpanded = s.bodyBounds();

    s.toggleSideFold();
    CHECK(s.sideCollapsed());
    CHECK(s.chainColumn().collapsed());
    const auto holeFolded = s.bodyBounds();
    CHECK(holeFolded.getWidth() == holeExpanded.getWidth() + 220 - 52);
    CHECK(r.count(Kind::Show) == shows0 + 1); // exactamente uno
    CHECK(r.count(Kind::Open) == openBefore);
    CHECK(r.count(Kind::Close) == 0);
    // el Show lleva el hueco nuevo y no pide el primer plano
    const auto& last = r.engine->editorCalls().back();
    CHECK(last.kind == Kind::Show);
    CHECK(last.withPlacement);
    CHECK(last.placement.width == holeFolded.getWidth());
    CHECK_FALSE(last.focus.bringToFront);
    s.flushFollow(); // nada pendiente: no manda otro
    CHECK(r.count(Kind::Show) == shows0 + 1);

    s.toggleSideFold();
    CHECK_FALSE(s.sideCollapsed());
    CHECK(s.bodyBounds().getWidth() == holeExpanded.getWidth());
    CHECK(r.count(Kind::Show) == shows0 + 2);
    CHECK(r.engine->editorCalls().back().placement.width == holeExpanded.getWidth());
    r.rack->floatingEditors().closeAll();
}

// ---- c-CA6: persistencia
// -----------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws209c widget: the fold chosen by hand is saved in ui-prefs.json and read back",
                 "[ws209][ws209c][widget][prefs]")
{
    const auto dir = tempDir("prefs");
    const std::filesystem::path path(dir.getFullPathName().toStdString());
    {
        Rig r(Density::Normal, 1366, 768, false, path);
        auto& s = r.open(1);
        CHECK_FALSE(s.sideCollapsed());
        s.toggleSideFold();
        CHECK(s.sideCollapsed());
    }
    {
        UiPrefs prefs(path);
        prefs.load();
        REQUIRE(prefs.pluginSideCollapsed.has_value());
        CHECK(*prefs.pluginSideCollapsed);
    }
    {
        // la siguiente pantalla nace plegada
        Rig r(Density::Normal, 1366, 768, false, path);
        auto& s = r.open(1);
        CHECK(s.sideCollapsed());
        CHECK(s.chainColumn().collapsed());
        s.toggleSideFold();
    }
    {
        UiPrefs prefs(path);
        prefs.load();
        REQUIRE(prefs.pluginSideCollapsed.has_value());
        CHECK_FALSE(*prefs.pluginSideCollapsed);
    }
    dir.deleteRecursively();
}

// ---- c-CA5: miniaturas
// -------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws209c widget: thumbnails are asked only for visible cards, once, and drawn when they arrive",
                 "[ws209][ws209c][widget][thumbnail]")
{
    Rig r;
    r.engine->setThumbnail(pl(1), true);
    r.engine->setThumbnail(pl(3), true);
    const int before = r.engine->thumbnailRequestCount();
    auto& s = r.open(1);
    auto& c = s.chainColumn();
    CHECK(r.engine->thumbnailRequestCount() == before + 2); // pl1 y pl3 (pl2 no publica miniatura)
    CHECK(c.thumbnailOf(0).isValid());
    CHECK_FALSE(c.thumbnailOf(1).isValid()); // dibujo de familia
    CHECK(c.thumbnailOf(2).isValid());
    s.refresh();
    s.refresh();
    CHECK(r.engine->thumbnailRequestCount() == before + 2); // una vez por revisión y ancho
    // al cerrar la pantalla la caché se vacía
    REQUIRE(r.rack->closeLayer());
    CHECK(c.thumbnailCache().count() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws209c widget: with Miniaturas off no thumbnail is asked and the family drawing stays",
                 "[ws209][ws209c][widget][thumbnail]")
{
    Rig r;
    r.rack->setShowThumbnails(false);
    r.engine->setThumbnail(pl(1), true);
    const int before = r.engine->thumbnailRequestCount();
    auto& s = r.open(1);
    CHECK(r.engine->thumbnailRequestCount() == before);
    CHECK_FALSE(s.chainColumn().thumbnailOf(0).isValid());
    // activarla en caliente pide la miniatura de las visibles
    r.rack->setShowThumbnails(true);
    CHECK(r.engine->thumbnailRequestCount() == before + 1);
    CHECK(s.chainColumn().thumbnailOf(0).isValid());
}

// ---- c-CA3: muchos plugins
// ---------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws209c widget: with 8 plugins the list scrolls and the edited card is made visible",
                 "[ws209][ws209c][widget][scroll]")
{
    Rig r;
    for (int i = 0; i < 5; ++i)
        REQUIRE(r.engine->addPlugin(ch(1), "Plugin nuevo") == CommandResult::Ok);
    auto& s = r.open(1);
    auto& c = s.chainColumn();
    REQUIRE(c.cardCount() == 8);
    auto& vp = c.viewport();
    REQUIRE(vp.getViewedComponent() != nullptr);
    CHECK(vp.getViewedComponent()->getHeight() > vp.getHeight()); // no caben: se desplaza
    CHECK(vp.isVerticalScrollBarShown());
    // la tarjeta del último plugin se ve al elegirlo
    const auto last = c.cards().back().plugin;
    s.switchToPlugin(last);
    const auto shown = c.cardBounds(7);
    CHECK_FALSE(shown.isEmpty());
    CHECK(shown.getHeight() == vp.getViewedComponent()->getChildComponent(7)->getHeight()); // entera
    // y la primera deja de verse hasta volver
    CHECK(c.cardBounds(0).getHeight() < 3 * c.metrics().ctl);
    s.switchToPlugin(c.cards().front().plugin);
    CHECK(c.cardBounds(0).getHeight() == 3 * c.metrics().ctl);
}

// ---- c-CA1 / c-CA4 / c-CA6 (segunda entrega): plegado automático de las dos columnas
// -------------------------------------

namespace
{
void natural(Rig& r, std::uint32_t plugin, int w, int h)
{
    r.engine->setEditorNaturalSize(pl(plugin), w, h);
}
} // namespace

TEST_CASE_METHOD(
    JuceFixture,
    "ws209c widget: an editor that does not fit folds the chain by itself and opens once in the final hole",
    "[ws209][ws209c][widget][fold]")
{
    Rig r(Density::Normal, 1366, 768, true);
    natural(r, 1, 1100, 500); // 1100 > 1010 (todo desplegado) y <= 1178 (cadena plegada)
    auto& s = r.open(1);
    const auto& d = s.foldDecision();
    CHECK(d.left == SideFold::Collapsed);
    CHECK(d.leftReason == SideFoldReason::Auto);
    CHECK(d.right == SideFold::Expanded);
    CHECK(s.chainColumn().collapsed());
    CHECK(s.chainColumn().autoFolded());
    CHECK_FALSE(s.sideCollapsed()); // el plegado automático no cambia la preferencia
    CHECK(s.bodyBounds().getWidth() == 1342 - 52 - 96 - 16);
    // un solo editor.open ya en el hueco definitivo y ningún editor.show
    CHECK(r.count(Kind::Open, pl(1)) == 1);
    CHECK(r.count(Kind::Show) == 0);
    const auto& open = r.engine->editorCalls().front();
    CHECK(open.kind == Kind::Open);
    CHECK(open.placement.width == s.bodyBounds().getWidth());
    // volver a medir sin cambios no oscila ni manda nada
    for (int i = 0; i < 5; ++i)
    {
        s.refresh();
        s.resized();
    }
    s.flushFollow();
    CHECK(r.count(Kind::Show) == 0);
    CHECK(s.foldDecision().left == SideFold::Collapsed);
    r.rack->floatingEditors().closeAll();
}

TEST_CASE_METHOD(JuceFixture, "ws209c widget: a 1300 px editor at 1366 folds both columns and gets the maximum hole",
                 "[ws209][ws209c][widget][fold]")
{
    Rig r(Density::Normal, 1366, 768, true);
    natural(r, 1, 1300, 500);
    auto& s = r.open(1);
    const auto& d = s.foldDecision();
    CHECK(d.left == SideFold::Collapsed);
    CHECK(d.right == SideFold::Collapsed);
    CHECK(d.rightReason == SideFoldReason::Auto);
    CHECK(s.channelColumn().collapsed());
    CHECK(s.channelColumn().autoFolded());
    CHECK(s.chainColumnBounds().getWidth() == 52);
    CHECK(s.channelColumnBounds().getWidth() == 52);
    CHECK(s.bodyBounds().getWidth() == 1342 - 52 - 52 - 16); // 1222
    CHECK(r.count(Kind::Open, pl(1)) == 1);
    CHECK(r.count(Kind::Show) == 0);
    CHECK(r.engine->editorCalls().front().placement.width == 1222);
    // la franja del canal: botón para reabrir, «M» con objetivo táctil y, si cabe, el medidor de salida estrecho
    auto& c = s.channelColumn();
    CHECK(c.foldButton().getWidth() >= 44);
    CHECK(c.foldButton().getHeight() >= 44);
    CHECK(c.muteToggle().getWidth() >= 44);
    CHECK(c.muteToggle().getHeight() >= 44);
    CHECK(c.outMeter().isVisible());
    CHECK_FALSE(c.fader().isVisible());
    CHECK_FALSE(c.inMeter().isVisible());
    // «M» sigue siendo la del canal
    c.muteToggle().toggle();
    CHECK(r.engine->state().channels[0].mute);
    r.rack->floatingEditors().closeAll();
}

TEST_CASE_METHOD(JuceFixture, "ws209c widget: reopening an auto folded column is an override for this plugin only",
                 "[ws209][ws209c][widget][fold]")
{
    Rig r(Density::Normal, 1366, 768, true);
    natural(r, 1, 1100, 500);
    auto& s = r.open(1);
    r.engine->completeDeferredEditorShows();
    s.flushFollow();
    const int shows = r.count(Kind::Show);
    REQUIRE(s.foldDecision().left == SideFold::Collapsed);
    s.chainColumn().foldButton().onClick(); // «›» sobre la columna plegada sola
    CHECK(s.foldDecision().left == SideFold::Expanded);
    CHECK(s.foldDecision().leftReason == SideFoldReason::User);
    CHECK_FALSE(s.sideCollapsed()); // no se guarda
    CHECK(r.count(Kind::Show) == shows + 1);
    CHECK(s.bodyBounds().getWidth() == 1342 - 220 - 96 - 16);
    // refrescos y cambios de tamaño con el override no la vuelven a plegar
    s.refresh();
    CHECK(s.foldDecision().left == SideFold::Expanded);
    // otro plugin (cabe): la regla vuelve a mandar y la preferencia sigue sin tocar
    s.chainColumn().tapCard(1);
    CHECK(s.plugin() == pl(2));
    CHECK(s.foldDecision().left == SideFold::Expanded);
    CHECK(s.foldDecision().leftReason == SideFoldReason::None);
    // y al volver al ancho se pliega sola otra vez (el override se olvidó)
    s.chainColumn().tapCard(0);
    CHECK(s.plugin() == pl(1));
    CHECK(s.foldDecision().left == SideFold::Collapsed);
    CHECK(s.foldDecision().leftReason == SideFoldReason::Auto);
    r.rack->floatingEditors().closeAll();
}

TEST_CASE_METHOD(JuceFixture, "ws209c widget: the channel column folds by hand with its button and the choice is saved",
                 "[ws209][ws209c][widget][fold][prefs]")
{
    const auto dir = tempDir("channel");
    const std::filesystem::path path(dir.getFullPathName().toStdString());
    {
        Rig r(Density::Normal, 1366, 768, true, path);
        auto& s = r.open(1);
        r.engine->completeDeferredEditorShows();
        s.flushFollow();
        const int shows = r.count(Kind::Show);
        const int hole = s.bodyBounds().getWidth();
        CHECK_FALSE(s.channelColumn().collapsed());
        s.channelColumn().foldButton().onClick();
        CHECK(s.channelCollapsed());
        CHECK(s.channelColumn().collapsed());
        CHECK_FALSE(s.channelColumn().autoFolded()); // a mano: sin punto
        CHECK(s.foldDecision().rightReason == SideFoldReason::User);
        CHECK(s.bodyBounds().getWidth() == hole + 96 - 52);
        CHECK(r.count(Kind::Show) == shows + 1);
        s.channelColumn().foldButton().onClick();
        CHECK_FALSE(s.channelCollapsed());
        CHECK(s.bodyBounds().getWidth() == hole);
        CHECK(r.count(Kind::Show) == shows + 2);
        s.channelColumn().foldButton().onClick(); // se queda plegada para la prueba de lectura
        r.rack->floatingEditors().closeAll();
    }
    {
        UiPrefs prefs(path);
        prefs.load();
        REQUIRE(prefs.pluginChannelCollapsed.has_value());
        CHECK(*prefs.pluginChannelCollapsed);
        CHECK_FALSE(prefs.pluginSideCollapsed.has_value()); // la de la cadena no se tocó
    }
    {
        Rig r(Density::Normal, 1366, 768, false, path);
        auto& s = r.open(1);
        CHECK(s.channelCollapsed());
        CHECK(s.channelColumn().collapsed());
    }
    dir.deleteRecursively();
}

TEST_CASE_METHOD(JuceFixture, "ws209c widget: automatic folding never writes the preferences",
                 "[ws209][ws209c][widget][fold][prefs]")
{
    const auto dir = tempDir("autoprefs");
    const std::filesystem::path path(dir.getFullPathName().toStdString());
    {
        Rig r(Density::Normal, 1366, 768, true, path);
        natural(r, 1, 1300, 500);
        auto& s = r.open(1);
        CHECK(s.foldDecision().left == SideFold::Collapsed);
        CHECK(s.foldDecision().right == SideFold::Collapsed);
        r.rack->floatingEditors().closeAll();
    }
    UiPrefs prefs(path);
    prefs.load();
    CHECK_FALSE(prefs.pluginSideCollapsed.has_value());
    CHECK_FALSE(prefs.pluginChannelCollapsed.has_value());
    dir.deleteRecursively();
}

TEST_CASE_METHOD(JuceFixture, "ws209c widget: without an editor in the hole nothing folds by itself",
                 "[ws209][ws209c][widget][fold]")
{
    Rig r(Density::Normal, 1366, 768, true);
    natural(r, 1, 1300, 500);
    natural(r, 2, 1300, 500);
    // lista genérica (plugin sin editor)
    r.engine->setHasEditor(pl(3), false);
    natural(r, 3, 1300, 500);
    auto& s = r.open(3);
    CHECK(s.showsFallback());
    CHECK(s.foldDecision().left == SideFold::Expanded);
    CHECK(s.foldDecision().right == SideFold::Expanded);
    // hoja «Parámetros» sobre un editor ancho: se despliega mientras no hay editor en el hueco
    s.showPlugin(pl(1));
    REQUIRE(s.foldDecision().left == SideFold::Collapsed);
    s.openParamsSheet();
    REQUIRE(s.paramsSheetOpen());
    CHECK(s.foldDecision().left == SideFold::Expanded);
    CHECK(s.foldDecision().right == SideFold::Expanded);
    s.closeParamsSheet();
    CHECK(s.foldDecision().left == SideFold::Collapsed);
    // ventana flotante
    s.floatEditor(false);
    REQUIRE(s.floatingNow());
    CHECK(s.foldDecision().left == SideFold::Expanded);
    s.dockFloating();
    // rechazo del motor
    r.engine->setRejectEditorOpen(pl(2), "rechazado");
    s.showPlugin(pl(2));
    CHECK(s.foldDecision().left == SideFold::Expanded);
    r.rack->floatingEditors().closeAll();
}

TEST_CASE_METHOD(JuceFixture,
                 "ws209c widget: the folded hole at 1366 and 1920, Normal and Touch, has the exact expected width",
                 "[ws209][ws209c][widget][fold][audit]")
{
    struct Case
    {
        Density d;
        int width;
        int margin, rail, expanded, right, gap;
    };
    for (const auto& c :
         {Case{Density::Normal, 1366, 12, 52, 220, 96, 8}, Case{Density::Normal, 1920, 12, 52, 220, 96, 8},
          Case{Density::Touch, 1366, 16, 64, 280, 124, 12}, Case{Density::Touch, 1920, 16, 64, 280, 124, 12}})
    {
        Rig r(c.d, c.width, c.width == 1920 ? 1080 : (c.d == Density::Touch ? 900 : 768));
        natural(r, 1, c.width, 400); // más ancho que cualquier hueco: pliega las dos
        auto& s = r.open(1);
        const int body = c.width - 2 * c.margin;
        INFO("densidad " << static_cast<int>(c.d) << " ancho " << c.width);
        // si el editor no cabe ni a ancho completo, las dos se pliegan y el hueco es el máximo
        CHECK(s.foldDecision().left == SideFold::Collapsed);
        CHECK(s.foldDecision().right == SideFold::Collapsed);
        CHECK(s.bodyBounds().getWidth() == body - 2 * c.rail - 2 * c.gap);
        CHECK(s.chainColumnBounds().getWidth() == c.rail);
        CHECK(s.channelColumnBounds().getWidth() == c.rail);
        auto& col = s.channelColumn();
        CHECK(col.muteToggle().getWidth() >= layoutFor(c.d, currentTextScale()).ctl);
        CHECK(col.muteToggle().getHeight() >= layoutFor(c.d, currentTextScale()).ctl);
        CHECK(col.foldButton().getHeight() >= layoutFor(c.d, currentTextScale()).ctl);
        CHECK(col.foldButton().getWidth() >= layoutFor(c.d, currentTextScale()).ctl);
    }
}

// ---- QA de la parte c: miniaturas visibles, desplazamiento, estados, AutoFallback y cambios de tamaño
// ----------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws209c widget: with 8 plugins thumbnails are asked only for the visible cards, then for those that scroll in",
    "[ws209][ws209c][widget][thumbnail][scroll]")
{
    Rig r;
    for (int i = 0; i < 5; ++i)
        REQUIRE(r.engine->addPlugin(ch(1), "Plugin nuevo") == CommandResult::Ok);
    std::vector<PluginId> ids; // copia: cada `setThumbnail` rehace el estado y invalidaría el recorrido
    for (const auto& slot : r.engine->state().channels[0].slots)
        ids.push_back(slot.id);
    for (const auto id : ids)
        r.engine->setThumbnail(id, true);
    auto& s = r.open(1);
    auto& c = s.chainColumn();
    REQUIRE(c.cardCount() == 8);
    const auto asked = [&]() -> const std::vector<PluginId>& { return r.engine->thumbnailRequestedPlugins(); };
    int visible = 0;
    for (int i = 0; i < 8; ++i)
        visible += c.cardBounds(i).isEmpty() ? 0 : 1;
    REQUIRE(visible > 0);
    REQUIRE(visible < 8);
    CHECK(static_cast<int>(asked().size()) == visible); // sólo las que se ven
    for (int i = 0; i < 8; ++i)
        CHECK(c.thumbnailOf(i).isValid() == !c.cardBounds(i).isEmpty());
    // desplazar hasta el final pide las que entran, una vez cada una; las que ya tenían imagen no se repiten
    auto& vp = c.viewport();
    vp.setViewPosition(0, vp.getViewedComponent()->getHeight());
    int nowVisible = 0;
    for (int i = 0; i < 8; ++i)
        nowVisible += c.cardBounds(i).isEmpty() ? 0 : 1;
    CHECK(static_cast<int>(asked().size()) >= visible + 1);
    CHECK(static_cast<int>(asked().size()) <= 8);
    for (int i = 0; i < 8; ++i)
        CHECK(std::count(asked().begin(), asked().end(), c.cards()[static_cast<std::size_t>(i)].plugin) <= 1);
    for (int i = 0; i < 8; ++i)
        if (!c.cardBounds(i).isEmpty())
            CHECK(c.thumbnailOf(i).isValid());
    const auto after = asked().size();
    vp.setViewPosition(0, 0); // volver arriba: lo que ya se pidió no se pide otra vez
    s.refresh();
    CHECK(asked().size() == after);
    (void)nowVisible;
}

TEST_CASE_METHOD(JuceFixture,
                 "ws209c widget: the list does not jump back to the active card on a refresh while the user scrolls",
                 "[ws209][ws209c][widget][scroll]")
{
    Rig r;
    for (int i = 0; i < 5; ++i)
        REQUIRE(r.engine->addPlugin(ch(1), "Plugin nuevo") == CommandResult::Ok);
    auto& s = r.open(1);
    auto& c = s.chainColumn();
    auto& vp = c.viewport();
    REQUIRE(c.cardCount() == 8);
    CHECK(vp.getViewPositionY() == 0);                           // la activa (la primera) se ve
    vp.setViewPosition(0, vp.getViewedComponent()->getHeight()); // el usuario desplaza hasta el final
    const int scrolled = vp.getViewPositionY();
    REQUIRE(scrolled > 0);
    // llega un refresco (un bypass desde el Rack) y otro de medidores: la lista se queda donde está
    REQUIRE(r.engine->setBypass(c.cards()[7].plugin, true) == CommandResult::Ok);
    s.refresh();
    s.updateMeters();
    CHECK(vp.getViewPositionY() == scrolled);
    // al cambiar de plugin activo sí vuelve a la activa (la última) y luego a la primera
    s.switchToPlugin(c.cards().back().plugin);
    CHECK_FALSE(c.cardBounds(7).isEmpty());
    vp.setViewPosition(0, 0); // el usuario vuelve arriba
    s.refresh();
    CHECK(vp.getViewPositionY() == 0); // sigue donde lo dejó
    s.switchToPlugin(c.cards().front().plugin);
    CHECK(vp.getViewPositionY() == 0);
    CHECK_FALSE(c.cardBounds(0).isEmpty());
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws209c widget: without editorSize a width driven reduction folds the chain once, a height driven one does not",
    "[ws209][ws209c][widget][fold]")
{
    {
        // 1500 x 500 sin tamaño publicado: el motor simulado lo escala (ancho manda) y la cadena se pliega
        // (AutoFallback)
        Rig r(Density::Normal, 1366, 768, true);
        r.natural(1, 1500, 500);
        r.engine->setEditorSizePublished(pl(1), false);
        auto& s = r.open(1);
        CHECK_FALSE(s.state().editorSize.known);
        CHECK(s.editorFit() != FitState::Natural);
        CHECK(s.foldDecision().left == SideFold::Collapsed);
        CHECK(s.foldDecision().leftReason == SideFoldReason::AutoFallback);
        CHECK(s.foldDecision().right == SideFold::Expanded); // una sola vez: sólo la cadena
        CHECK(s.chainColumn().autoFolded());
        CHECK_FALSE(s.sideCollapsed());
        r.rack->floatingEditors().closeAll();
    }
    {
        // El alto manda (800 x 1000 en un hueco de 584 de alto): la ventana publicada deja ancho libre y no se pliega
        Rig r(Density::Normal, 1366, 768, true);
        r.natural(1, 800, 1000);
        r.engine->setEditorSizePublished(pl(1), false);
        r.engine->setEditorPublishedWidth(pl(1),
                                          470); // contenido escalado por el alto: llena el alto y deja ancho libre
        auto& s = r.open(1);
        CHECK(s.editorFit() != FitState::Natural);
        CHECK(s.foldDecision().left == SideFold::Expanded);
        CHECK(s.foldDecision().leftReason == SideFoldReason::None);
        r.rack->floatingEditors().closeAll();
    }
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws209c widget: the windows size changes unfold the columns by themselves unless they were folded by hand",
    "[ws209][ws209c][widget][fold]")
{
    // 1366 -> 1920: un editor de 1300 px pliega las dos a 1366 y se despliegan solas a 1920
    Rig r(Density::Normal, 1366, 768, true);
    r.natural(1, 1300, 500);
    auto& s = r.open(1);
    REQUIRE(s.foldDecision().left == SideFold::Collapsed);
    REQUIRE(s.foldDecision().right == SideFold::Collapsed);
    r.rack->setSize(1920, 1080);
    CHECK(s.foldDecision().left == SideFold::Expanded);
    CHECK(s.foldDecision().right == SideFold::Expanded);
    CHECK_FALSE(s.chainColumn().collapsed());
    CHECK_FALSE(s.channelColumn().collapsed());
    r.rack->setSize(1366, 768);
    CHECK(s.foldDecision().left == SideFold::Collapsed);
    CHECK(s.foldDecision().right == SideFold::Collapsed);
    // plegada a mano: se queda plegada aunque ahora quepa
    s.chainColumn().foldButton().onClick(); // sola -> override desplegada (no se guarda)
    s.chainColumn().foldButton().onClick(); // desplegada -> plegada a mano (se guarda)
    REQUIRE(s.sideCollapsed());
    r.rack->setSize(1920, 1080);
    CHECK(s.foldDecision().left == SideFold::Collapsed);
    CHECK(s.foldDecision().leftReason == SideFoldReason::User);
    CHECK(s.foldDecision().right == SideFold::Expanded);
    r.rack->floatingEditors().closeAll();
}

TEST_CASE_METHOD(JuceFixture,
                 "ws209c widget: changing density with the columns folded keeps them folded with the new widths",
                 "[ws209][ws209c][widget][fold]")
{
    Rig r(Density::Normal, 1366, 768, true);
    r.natural(1, 1300, 500);
    auto& s = r.open(1);
    REQUIRE(s.foldDecision().left == SideFold::Collapsed);
    REQUIRE(s.foldDecision().right == SideFold::Collapsed);
    CHECK(s.chainColumnBounds().getWidth() == 52);
    r.rack->setDensity(Density::Touch);
    CHECK(s.foldDecision().left == SideFold::Collapsed);
    CHECK(s.foldDecision().right == SideFold::Collapsed);
    CHECK(s.chainColumnBounds().getWidth() == 64);
    CHECK(s.channelColumnBounds().getWidth() == 64);
    CHECK(s.channelColumn().muteToggle().getHeight() >= 56);
    CHECK(s.bodyBounds().getWidth() == 1366 - 2 * 16 - 2 * 64 - 2 * 12);
    r.rack->setDensity(Density::Normal);
    CHECK(s.chainColumnBounds().getWidth() == 52);
    CHECK(s.bodyBounds().getWidth() == 1366 - 2 * 12 - 2 * 52 - 2 * 8);
    r.rack->floatingEditors().closeAll();
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws209c widget: missing, inactive and bypassed plugins show their state and the mini meter follows the level",
    "[ws209][ws209c][widget][cards]")
{
    {
        auto sess = session();
        sess.plugins[0].missing = true; // pl1 falta en esta máquina
        Rig r(Density::Normal, 1366, 768, false, {}, &sess);
        auto& s = r.open(2);
        auto& c = s.chainColumn();
        REQUIRE(c.cardCount() == 3);
        CHECK(c.cards()[0].missing);
        CHECK(c.stateCaptionOf(0).isNotEmpty()); // el simulado lo marca también inactivo: sale el texto de ese estado
        CHECK_FALSE(c.cards()[1].missing);
        CHECK(c.stateCaptionOf(1).isEmpty());
        // bypass: sin texto de estado (lo dicen el LED y el nombre tachado)
        r.engine->setBypass(pl(2), true);
        CHECK(c.cards()[1].bypass);
        CHECK(c.stateCaptionOf(1).isEmpty());
        // mini-medidor: el pico del plugin que da el motor (el simulado: nivel del canal)
        CHECK(c.peakOf(1) == kMinDb); // aún sin alimentar
        r.engine->update(2.0);
        s.updateMeters();
        const auto level = r.engine->pluginMeter(pl(2));
        REQUIRE(level.has_value());
        CHECK(c.peakOf(1) > kMinDb);
        CHECK(std::abs(c.peakOf(1) - level->peakDb) < 0.5f);
        CHECK(c.peakOf(0) == kMinDb); // un plugin ausente no suena y no tiene medidor
    }
    {
        // inactivo por el límite de la edición (3 plugins de 4): alguna tarjeta sale inactiva y lo dice
        EditionLimits limits = EditionLimits::unlimited();
        limits.pluginInstances = 3;
        Rig r(Density::Normal, 1366, 768, false, {}, nullptr, &limits);
        int inactive = 0;
        for (const std::uint32_t plugin : {1u, 4u})
        {
            auto& s = r.open(plugin);
            for (int i = 0; i < s.chainColumn().cardCount(); ++i)
                if (s.chainColumn().cards()[static_cast<std::size_t>(i)].inactive)
                {
                    ++inactive;
                    CHECK(s.chainColumn().stateCaptionOf(i).isNotEmpty());
                    CHECK(s.chainColumn().stateCaptionOf(i) != "Falta el plugin");
                }
            r.rack->closeLayer();
        }
        CHECK(inactive == 1);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws209c widget: with SHOW the + Plugin button explains the block and sends nothing",
                 "[ws209][ws209c][widget][show]")
{
    Rig r;
    auto& s = r.open(1);
    r.engine->setShowMode(true);
    CommandResult last = CommandResult::Ok;
    int results = 0;
    const auto original = s.onResult;
    s.onResult = [&](CommandResult result, const juce::String& text)
    {
        last = result;
        ++results;
        if (original)
            original(result, text);
    };
    const auto slots = r.engine->state().channels[0].slots.size();
    s.chainColumn().addButton().onClick();
    CHECK(results == 1); // un solo aviso
    CHECK(last == CommandResult::Locked);
    CHECK(r.engine->state().channels[0].slots.size() == slots);
    CHECK_FALSE(r.rack->pluginsVisible());
}
