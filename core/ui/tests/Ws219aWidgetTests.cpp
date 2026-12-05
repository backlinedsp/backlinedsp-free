// WS-219 (a): columnas de fader de ancho ajustable en la pantalla de plugin, sobre el Rack completo con MockEngine
// (widgets JUCE sin ventana: nada en el escritorio, ninguna entrada simulada, ningún dispositivo). Cubre los tres
// tamaños exactos y el hueco del editor a 1366 y 1920, que crecen medidor, fader y cifra (y que en Táctil 1366 con el
// tamaño grande nada se corta ni se solapa), el arrastre del borde con el orden real de eventos de JUCE (mouseDown,
// mouseDrag, mouseUp y mouseDoubleClick DESPUÉS del segundo mouseUp), el encaje al soltar, las dos columnas iguales, el
// doble toque, la persistencia por densidad con un `ui-prefs.json` antiguo, el plegado automático sin perder la
// preferencia, SHOW y un motor sin claves de ganancia. Nombres de TEST_CASE sólo ASCII; etiqueta [ws219a].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/PanelSideColumns.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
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

struct TempDir
{
    explicit TempDir(const char* name)
    {
        path = std::filesystem::temp_directory_path() / (std::string("ws219a-") + name);
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    std::filesystem::path path;
};

struct Rig
{
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768, bool published = true,
                 bool autoOpen = false, const std::filesystem::path& prefsDir = {}, int naturalW = 600)
        : density(d)
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(published);
        for (std::uint32_t n = 1; n <= 3; ++n)
        {
            engine->setHasEditor(pl(n), true);
            engine->setEditorNaturalSize(pl(n), naturalW, 536);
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
    ~Rig()
    {
        rack->floatingEditors().closeAll();
    }
    PluginScreen& open(std::uint32_t plugin)
    {
        rack->showPluginScreen(true, pl(plugin));
        REQUIRE(rack->pluginScreenVisible());
        return *rack->pluginScreen();
    }
    Density density;
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

bool disjoint(const juce::Rectangle<int>& a, const juce::Rectangle<int>& b)
{
    return !a.intersects(b);
}

/// Un evento con el puntero en la x de pantalla `screenX` (el borde se mueve mientras la columna crece: la posición
/// local se calcula con el borde donde está en ese momento) y la y del centro del borde.
juce::MouseEvent eventAt(juce::Component& c, int screenX, int clicks, bool dragged)
{
    const auto local =
        c.getLocalPoint(nullptr, juce::Point<int>(screenX, c.localPointToGlobal(juce::Point<int>(0, 60)).y));
    const auto pf = local.toFloat();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pf, juce::ModifierKeys(), 0.0f, 0.0f,
                            0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), pf, juce::Time::getCurrentTime(),
                            clicks, dragged);
}

int screenXOfBorder(juce::Component& edge, int borderX)
{
    return edge.localPointToGlobal(juce::Point<int>(borderX, 60)).x;
}
} // namespace

// ---- a-CA1 / a-CA5: tres tamaños, hueco del editor y nada cortado --------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws219a widget: the three sizes give the exact widths and editor holes at 1366 and 1920",
                 "[ws219a][widget][audit]")
{
    ScaleGuard guard;
    setCurrentTextScale(TextScale::Normal);
    struct Case
    {
        Density d;
        int width, height;
        int hole[3];
    };
    const int normalStrip[3] = {68, 96, 128}, touchStrip[3] = {82, 110, 140};
    const Case cases[] = {{Density::Normal, 1366, 768, {962, 906, 842}},
                          {Density::Normal, 1920, 1080, {1516, 1460, 1396}},
                          {Density::Touch, 1366, 900, {830, 774, 714}},
                          {Density::Touch, 1920, 1080, {1384, 1328, 1268}}};
    for (const auto& c : cases)
    {
        const bool touch = c.d == Density::Touch;
        int firstFaderW = 0, firstMeterW = 0, firstFaderH = 0;
        for (int size = 0; size < 3; ++size)
        {
            Rig r(c.d, c.width, c.height);
            auto& s = r.open(1);
            s.setFaderSizes(size, size);
            INFO((touch ? "Tactil " : "Normal ") << c.width << " tamano " << size);
            const int expect = touch ? touchStrip[size] : normalStrip[size];
            CHECK(s.faderSize() == size);
            CHECK(s.inputStripBounds().getWidth() == expect);
            CHECK(s.channelColumnBounds().getWidth() == expect); // las dos columnas iguales
            CHECK(s.bodyBounds().getWidth() == c.hole[size]);
            CHECK(s.editorPlacement().width == c.hole[size]);
            CHECK(s.inputStripBounds().getHeight() == s.channelColumnBounds().getHeight());

            auto& strip = s.inputStrip();
            auto& col = s.channelColumn();
            const auto lm = layoutFor(c.d, currentTextScale());
            // crecen el mando (fader), el medidor y la cifra; el alto no cambia
            if (size == 0)
            {
                firstFaderW = strip.fader().getWidth();
                firstMeterW = strip.meter().getWidth();
                firstFaderH = strip.fader().getHeight();
                CHECK(strip.captionButton().fontScale() == 1.0f);
            }
            else
            {
                CHECK(strip.fader().getWidth() > firstFaderW);
                CHECK(strip.meter().getWidth() > firstMeterW);
                CHECK(strip.captionButton().fontScale() > 1.0f);
                CHECK(col.fader().getWidth() > firstFaderW);
                CHECK(col.outMeter().getWidth() > firstMeterW);
            }
            CHECK(strip.fader().getHeight() == firstFaderH);
            CHECK(col.fader().getHeight() == firstFaderH);
            CHECK(strip.fader().getWidth() == col.fader().getWidth());
            CHECK(strip.meter().getWidth() == col.outMeter().getWidth());
            // nada se corta ni se solapa
            const auto local = strip.getLocalBounds();
            for (auto* ch :
                 std::initializer_list<juce::Component*>{&strip.fader(), &strip.meter(), &strip.captionButton()})
                CHECK(local.contains(ch->getBounds()));
            CHECK(disjoint(strip.fader().getBounds(), strip.meter().getBounds()));
            CHECK(disjoint(strip.fader().getBounds(), strip.captionButton().getBounds()));
            const auto colLocal = col.getLocalBounds();
            for (auto* ch : std::initializer_list<juce::Component*>{&col.fader(), &col.outMeter(), &col.muteToggle()})
                CHECK(colLocal.contains(ch->getBounds()));
            CHECK(disjoint(col.fader().getBounds(), col.outMeter().getBounds()));
            CHECK(disjoint(col.fader().getBounds(), col.muteToggle().getBounds()));
            CHECK(strip.fader().getWidth() >= lm.ctl);
            CHECK(strip.captionButton().getHeight() >= lm.ctl);
            CHECK(col.muteToggle().getHeight() >= lm.ctl);
            CHECK(strip.plan().fits);
            CHECK(col.plan().fits);
            // las columnas no se pisan entre sí, ni con la cadena ni con el hueco
            CHECK(disjoint(s.inputStripBounds(), s.chainColumnBounds()));
            CHECK(disjoint(s.channelColumnBounds(), s.bodyBounds()));
            CHECK(s.getLocalBounds().contains(s.inputStripBounds()));
            CHECK(s.getLocalBounds().contains(s.channelColumnBounds()));
            // los bordes de arrastre están entre las columnas y su vecino, sin invadir al vecino
            CHECK(s.stripEdge().isVisible());
            CHECK(s.channelEdge().isVisible());
            CHECK(disjoint(s.stripEdge().getBounds(), s.chainColumnBounds()));
            CHECK(disjoint(s.channelEdge().getBounds(), s.bodyBounds()));
            CHECK(s.stripEdge().getHeight() == s.inputStripBounds().getHeight());
        }
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws219a widget: Touch 1366 with the big size and every text scale keeps the columns whole",
                 "[ws219a][widget][audit]")
{
    ScaleGuard guard;
    for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
        for (const auto d : {Density::Normal, Density::Touch})
        {
            setCurrentTextScale(scale);
            Rig r(d, 1366, d == Density::Touch ? 900 : 768);
            auto& s = r.open(1);
            s.setFaderSizes(2, 2);
            INFO("texto " << static_cast<int>(scale) << " densidad " << static_cast<int>(d));
            auto& strip = s.inputStrip();
            auto& col = s.channelColumn();
            CHECK(s.inputStripShown());
            CHECK(s.bodyBounds().getWidth() > 0);
            CHECK(strip.getLocalBounds().contains(strip.fader().getBounds()));
            CHECK(strip.getLocalBounds().contains(strip.meter().getBounds()));
            CHECK(strip.getLocalBounds().contains(strip.captionButton().getBounds()));
            CHECK(disjoint(strip.fader().getBounds(), strip.meter().getBounds()));
            CHECK(disjoint(strip.fader().getBounds(), strip.captionButton().getBounds()));
            CHECK(col.getLocalBounds().contains(col.fader().getBounds()));
            CHECK(col.getLocalBounds().contains(col.outMeter().getBounds()));
            CHECK(disjoint(col.fader().getBounds(), col.outMeter().getBounds()));
            CHECK(disjoint(s.inputStripBounds(), s.chainColumnBounds()));
            CHECK(disjoint(s.channelColumnBounds(), s.bodyBounds()));
            CHECK(strip.plan().fits);
            CHECK(col.plan().fits);
        }
}

// ---- a-CA2: arrastre, encaje, columnas iguales y doble toque -------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws219a widget: dragging the edge follows the pointer, snaps on release and moves both columns",
                 "[ws219a][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        const bool touch = d == Density::Touch;
        Rig r(d, 1366, touch ? 900 : 768);
        auto& s = r.open(1);
        int changes = 0, lastSize = -1;
        bool lastTouch = !touch;
        s.onFaderSizeChanged = [&](bool t, int size)
        {
            ++changes;
            lastSize = size;
            lastTouch = t;
        };
        auto& e = s.stripEdge();
        REQUIRE(e.isVisible());
        const int base = touch ? 82 : 68;
        const int mid = touch ? 110 : 96;
        const int e1 = panelFaderExtra(touch, 1);
        CHECK(s.inputStripBounds().getWidth() == base);

        const int x0 = screenXOfBorder(e, e.borderX());
        // el orden real de JUCE: down, drag..., up
        e.mouseDown(eventAt(e, x0, 1, false));
        CHECK(s.inputStripBounds().getWidth() == base); // pulsar no mueve nada
        e.mouseDrag(eventAt(e, x0 + 1, 1, true));
        CHECK(s.inputStripBounds().getWidth() == base); // un temblor no es un arrastre
        e.mouseDrag(eventAt(e, x0 + 20, 1, true));
        CHECK(e.dragging());
        CHECK(s.faderExtra() == 20); // sigue al puntero
        CHECK(s.inputStripBounds().getWidth() == base + 20);
        CHECK(s.channelColumnBounds().getWidth() == base + 20); // la otra columna lo mismo
        CHECK(s.faderSize() == 0);                              // todavía no hay tamaño nuevo
        e.mouseDrag(eventAt(e, x0 + 500, 1, true));
        CHECK(s.faderExtra() == panelFaderExtra(touch, 2)); // tope: el grande
        CHECK(s.inputStripBounds().getWidth() == (touch ? 140 : 128));
        e.mouseDrag(eventAt(e, x0 - 80, 1, true));
        CHECK(s.faderExtra() == 0); // tope: el de serie
        e.mouseDrag(eventAt(e, x0 + e1 + 3, 1, true));
        CHECK(s.faderExtra() == e1 + 3);
        CHECK(s.channelColumnBounds().getWidth() == base + e1 + 3);
        CHECK(changes == 0);
        e.mouseUp(eventAt(e, x0 + e1 + 3, 1, true));
        // al soltar se queda en el más cercano
        CHECK_FALSE(e.dragging());
        CHECK(s.faderSize() == 1);
        CHECK(s.inputStripBounds().getWidth() == mid);
        CHECK(s.channelColumnBounds().getWidth() == mid);
        CHECK(changes == 1);
        CHECK(lastSize == 1);
        CHECK(lastTouch == touch);

        // el borde de la columna del canal (arrastrar a la izquierda ensancha) mueve las dos
        auto& ce = s.channelEdge();
        const int xc = screenXOfBorder(ce, ce.borderX());
        ce.mouseDown(eventAt(ce, xc, 1, false));
        ce.mouseDrag(eventAt(ce, xc - 20, 1, true));
        CHECK(s.faderExtra() == e1 + 20); // parte del tamaño vigente
        CHECK(s.faderExtra() <= panelFaderExtra(touch, 2));
        CHECK(s.inputStripBounds().getWidth() == s.channelColumnBounds().getWidth());
        ce.mouseUp(eventAt(ce, xc - 20, 1, true));
        CHECK(s.faderSize() == 2);
        CHECK(s.inputStripBounds().getWidth() == (touch ? 140 : 128));
        CHECK(changes == 2);
        // y hacia la derecha la estrecha, hasta el de serie
        {
            auto& ce2 = s.channelEdge();
            const int xs = screenXOfBorder(ce2, ce2.borderX());
            ce2.mouseDown(eventAt(ce2, xs, 1, false));
            ce2.mouseDrag(eventAt(ce2, xs + 300, 1, true));
            CHECK(s.faderExtra() == 0);
            ce2.mouseUp(eventAt(ce2, xs + 300, 1, true));
            CHECK(s.faderSize() == 0);
            CHECK(changes == 3);
        }
        // soltar donde estaba (el tamano no cambia) no avisa ni guarda
        {
            auto& e2 = s.stripEdge();
            const int xs = screenXOfBorder(e2, e2.borderX());
            e2.mouseDown(eventAt(e2, xs, 1, false));
            e2.mouseDrag(eventAt(e2, xs + 4, 1, true));
            e2.mouseUp(eventAt(e2, xs + 4, 1, true));
            CHECK(s.faderSize() == 0);
            CHECK(s.faderExtra() == 0);
            CHECK(s.inputStripBounds().getWidth() == base);
            CHECK(changes == 3);
        }
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws219a widget: a double tap on the edge goes back to the default size, in the real event order",
                 "[ws219a][widget]")
{
    Rig r;
    auto& s = r.open(1);
    int changes = 0;
    s.onFaderSizeChanged = [&](bool, int) { ++changes; };
    s.setFaderSizes(2, 2);
    REQUIRE(s.inputStripBounds().getWidth() == 128);
    for (auto* which : {&s.stripEdge(), &s.channelEdge()})
    {
        s.setFaderSizes(2, 2);
        changes = 0;
        auto& e = *which;
        const int x = screenXOfBorder(e, e.borderX());
        // down1, up1, down2 (numberOfClicks = 2), up2 y DESPUÉS mouseDoubleClick
        e.mouseDown(eventAt(e, x, 1, false));
        e.mouseUp(eventAt(e, x, 1, false));
        CHECK(s.faderSize() == 2); // la primera pulsación no cambia nada
        CHECK(changes == 0);
        e.mouseDown(eventAt(e, x, 2, false));
        e.mouseUp(eventAt(e, x, 2, false));
        CHECK(s.faderSize() == 2); // hasta que llega el doble toque
        e.mouseDoubleClick(eventAt(e, x, 2, false));
        CHECK(s.faderSize() == 0);
        CHECK(s.inputStripBounds().getWidth() == 68);
        CHECK(s.channelColumnBounds().getWidth() == 68);
        CHECK(changes == 1);
        // otro doble toque con el tamaño de serie no avisa de nada
        e.mouseDoubleClick(eventAt(e, screenXOfBorder(e, e.borderX()), 2, false));
        CHECK(changes == 1);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws219a widget: the arrow keys step through the sizes and Home goes to the default",
                 "[ws219a][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& e = s.stripEdge();
    CHECK(e.keyPressed(juce::KeyPress(juce::KeyPress::rightKey)));
    CHECK(s.faderSize() == 1);
    CHECK(e.keyPressed(juce::KeyPress(juce::KeyPress::rightKey)));
    CHECK(s.faderSize() == 2);
    CHECK(e.keyPressed(juce::KeyPress(juce::KeyPress::rightKey)));
    CHECK(s.faderSize() == 2); // tope
    CHECK(e.keyPressed(juce::KeyPress(juce::KeyPress::leftKey)));
    CHECK(s.faderSize() == 1);
    CHECK(e.keyPressed(juce::KeyPress(juce::KeyPress::homeKey)));
    CHECK(s.faderSize() == 0);
    CHECK_FALSE(e.keyPressed(juce::KeyPress(juce::KeyPress::tabKey)));
    // el borde de la columna del canal va al revés: la izquierda ensancha
    auto& ce = s.channelEdge();
    CHECK(ce.keyPressed(juce::KeyPress(juce::KeyPress::leftKey)));
    CHECK(s.faderSize() == 1);
}

// ---- a-CA3: persistencia por densidad ------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws219a widget: the size is saved per density and an old ui-prefs.json means the default",
                 "[ws219a][widget][prefs]")
{
    TempDir dir("prefs");
    const auto write = [&](const std::string& text)
    {
        std::ofstream out(dir.path / UiPrefs::kFileName, std::ios::binary | std::ios::trunc);
        out << text;
    };
    // un archivo antiguo (sin la clave): de serie
    write(R"({"version":1,"theme":"dark"})");
    {
        Rig r(Density::Normal, 1366, 768, true, false, dir.path);
        auto& s = r.open(1);
        CHECK(s.faderSize() == 0);
        CHECK(s.inputStripBounds().getWidth() == 68);
        // un gesto en Normal guarda sólo Normal
        s.setFaderSize(2);
    }
    {
        UiPrefs prefs(dir.path);
        REQUIRE(prefs.load());
        REQUIRE(prefs.pluginFaderSizeNormal.has_value());
        CHECK(*prefs.pluginFaderSizeNormal == 2);
        CHECK_FALSE(prefs.pluginFaderSizeTouch.has_value());
        CHECK(prefs.theme.has_value()); // lo demás se conserva
    }
    {
        // la siguiente pantalla nace con el tamaño guardado; en Táctil sigue de serie (por separado)
        Rig normal(Density::Normal, 1366, 768, true, false, dir.path);
        auto& s = normal.open(1);
        CHECK(s.faderSize() == 2);
        CHECK(s.inputStripBounds().getWidth() == 128);
        CHECK(s.bodyBounds().getWidth() == 842);
        Rig touch(Density::Touch, 1366, 900, true, false, dir.path);
        auto& t = touch.open(1);
        CHECK(t.faderSize() == 0);
        CHECK(t.inputStripBounds().getWidth() == 82);
        t.setFaderSize(1);
    }
    {
        UiPrefs prefs(dir.path);
        REQUIRE(prefs.load());
        CHECK(*prefs.pluginFaderSizeNormal == 2); // el de Normal no se pierde
        CHECK(*prefs.pluginFaderSizeTouch == 1);
        Rig touch(Density::Touch, 1366, 900, true, false, dir.path);
        CHECK(touch.open(1).inputStripBounds().getWidth() == 110);
    }
    // un valor guardado fuera de rango no rompe nada
    write(R"({"version":1,"pluginFaderSize":{"normal":9,"touch":-1}})");
    {
        Rig r(Density::Normal, 1366, 768, true, false, dir.path);
        CHECK(r.open(1).faderSize() == 0);
    }
}

// ---- a-CA4: el plegado automático no pierde la preferencia --------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws219a widget: an automatic fold counts the size but never rewrites the preference",
                 "[ws219a][widget][fold][prefs]")
{
    TempDir dir("fold");
    {
        // un editor de 900 px cabe con el tamano de serie (hueco 962) y con el medio (906) pero no con el grande (842)
        Rig r(Density::Normal, 1366, 768, true, true, dir.path, 900);
        auto& s = r.open(1);
        r.engine->completeDeferredEditorShows();
        s.flushFollow();
        int changes = 0;
        const auto saveToPrefs = s.onFaderSizeChanged; // la de RackView: guarda en ui-prefs.json
        s.onFaderSizeChanged = [&](bool touch, int size)
        {
            ++changes;
            if (saveToPrefs)
                saveToPrefs(touch, size);
        };
        CHECK(s.foldDecision().left == SideFold::Expanded);
        s.setFaderSizes(1, 1);
        CHECK(s.foldDecision().left == SideFold::Expanded);
        CHECK(s.bodyBounds().getWidth() == 906);
        s.setFaderSizes(2, 2);
        r.engine->completeDeferredEditorShows();
        s.flushFollow();
        CHECK(s.foldDecision().left == SideFold::Collapsed); // primero se pliega la cadena
        CHECK(s.foldDecision().leftReason == SideFoldReason::Auto);
        CHECK(s.foldDecision().right == SideFold::Expanded); // la columna derecha no se encoge
        CHECK(s.faderSize() == 2);                           // los faders no se encogen solos
        CHECK(s.channelColumnBounds().getWidth() == 128);
        CHECK(s.bodyBounds().getWidth() == 1342 - 52 - 128 - 16);
        CHECK(changes == 0);            // y no se avisa de nada
        CHECK_FALSE(s.sideCollapsed()); // ni la cadena se guarda como plegada a mano
        // se vuelve al tamano de serie por un gesto: la cadena se despliega sola otra vez
        s.setFaderSize(0);
        r.engine->completeDeferredEditorShows();
        s.flushFollow();
        CHECK(s.foldDecision().left == SideFold::Expanded);
        CHECK(changes == 1);
    }
    {
        UiPrefs prefs(dir.path);
        prefs.load();
        REQUIRE(prefs.pluginFaderSizeNormal.has_value());
        CHECK(*prefs.pluginFaderSizeNormal == 0);
        CHECK_FALSE(prefs.pluginSideCollapsed.has_value());
    }
    {
        // con el tamano grande guardado y un plegado automatico, nada se escribe
        TempDir dir2("fold2");
        {
            UiPrefs prefs(dir2.path);
            prefs.pluginFaderSizeNormal = 2;
            REQUIRE(prefs.save());
        }
        Rig r(Density::Normal, 1366, 768, true, true, dir2.path, 900);
        auto& s = r.open(1);
        r.engine->completeDeferredEditorShows();
        s.flushFollow();
        CHECK(s.faderSize() == 2);
        CHECK(s.foldDecision().leftReason == SideFoldReason::Auto);
        s.refresh();
        s.chainColumn().foldButton().onClick(); // un toque (sólo este plugin) tampoco toca el tamano
        CHECK(s.faderSize() == 2);
        UiPrefs prefs(dir2.path);
        prefs.load();
        CHECK(*prefs.pluginFaderSizeNormal == 2);
    }
}

// ---- SHOW, motor sin claves y plegado ------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws219a widget: it works with SHOW, without the gain keys and hides with the column folded",
                 "[ws219a][widget]")
{
    {
        // SHOW: no es routing, el borde funciona
        Rig r;
        r.engine->setShowMode(true);
        auto& s = r.open(1);
        auto& e = s.stripEdge();
        const int x0 = screenXOfBorder(e, e.borderX());
        e.mouseDown(eventAt(e, x0, 1, false));
        e.mouseDrag(eventAt(e, x0 + 60, 1, true));
        e.mouseUp(eventAt(e, x0 + 60, 1, true));
        CHECK(s.faderSize() == 2);
        CHECK(s.inputStripBounds().getWidth() == 128);
    }
    {
        // un motor sin claves de ganancia: sólo la columna derecha (96 de serie), con su medidor de entrada; su borde
        // sí
        Rig r(Density::Normal, 1366, 768, false);
        auto& s = r.open(1);
        CHECK_FALSE(s.inputStripShown());
        CHECK_FALSE(s.stripEdge().isVisible());
        REQUIRE(s.channelEdge().isVisible());
        CHECK(s.channelColumnBounds().getWidth() == 96);
        auto& e = s.channelEdge();
        const int x0 = screenXOfBorder(e, e.borderX());
        e.mouseDown(eventAt(e, x0, 1, false));
        e.mouseDrag(eventAt(e, x0 - 60, 1, true));
        e.mouseUp(eventAt(e, x0 - 60, 1, true));
        CHECK(s.faderSize() == 2);
        CHECK(s.channelColumnBounds().getWidth() == 156);
        CHECK(s.bodyBounds().getWidth() == 1010 - 60);
        auto& col = s.channelColumn();
        CHECK(col.inputMeterShown());
        CHECK(col.getLocalBounds().contains(col.inMeter().getBounds()));
        CHECK(col.getLocalBounds().contains(col.fader().getBounds()));
        CHECK(col.getLocalBounds().contains(col.outMeter().getBounds()));
        CHECK(disjoint(col.inMeter().getBounds(), col.fader().getBounds()));
        CHECK(disjoint(col.fader().getBounds(), col.outMeter().getBounds()));
    }
    {
        // sin edge con la columna plegada
        Rig r;
        auto& s = r.open(1);
        CHECK(s.stripEdge().isVisible());
        CHECK(s.channelEdge().isVisible());
        s.setChannelCollapsed(true);
        CHECK_FALSE(s.channelEdge().isVisible()); // la columna del canal plegada no tiene borde
        CHECK(s.stripEdge().isVisible());
        s.setSideCollapsed(true); // la franja se pliega con la cadena
        CHECK_FALSE(s.stripEdge().isVisible());
        CHECK_FALSE(s.channelEdge().isVisible());
        s.setSideCollapsed(false);
        s.setChannelCollapsed(false);
        CHECK(s.stripEdge().isVisible());
        CHECK(s.channelEdge().isVisible());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws219a widget: the strip value stays editable and the faders keep working at every size",
                 "[ws219a][widget]")
{
    for (int size = 0; size < 3; ++size)
    {
        Rig r;
        auto& s = r.open(1);
        s.setFaderSizes(size, size);
        auto& strip = s.inputStrip();
        float sent = -99.0f;
        strip.onGain = [&](float db, bool) { sent = db; };
        strip.beginEdit();
        CHECK(strip.editing());
        CHECK(strip.field().getBounds() == strip.captionButton().getBounds());
        strip.field().setText("+3", false);
        CHECK(strip.commitText());
        CHECK(sent == 3.0f);
        CHECK(strip.fader().valueDb() == 3.0f);
        CHECK(strip.fader().getHeight() > 0);
    }
}

// ---- H1: el borde no solapa ningún mando y no roba clics ----------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws219a widget: the edge zone overlaps no control and the controls win the hit test",
                 "[ws219a][widget][audit]")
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
            const auto in = [&](juce::Component& c) { return s.getLocalArea(&c, c.getLocalBounds()); };
            struct Pair
            {
                juce::Component* edge;
                std::vector<juce::Rectangle<int>> controls;
            };
            const Pair pairs[] = {
                {&s.stripEdge(), {in(strip.fader()), in(strip.meter()), in(strip.captionButton())}},
                {&s.channelEdge(), {in(col.fader()), in(col.outMeter()), in(col.muteToggle()), in(col.foldButton())}}};
            for (const auto& p : pairs)
            {
                REQUIRE(p.edge->isVisible());
                const auto zone = p.edge->getBounds();
                for (const auto& c : p.controls)
                    CHECK_FALSE(zone.intersects(c));
                CHECK(zone.getWidth() > 0);
                CHECK(disjoint(zone, s.bodyBounds()));
                CHECK(disjoint(zone, s.chainColumnBounds()));
            }
            const auto sf = in(strip.fader());
            CHECK(s.getComponentAt(sf.getRight() - 1, sf.getCentreY()) == &strip.fader());
            const auto cf = in(col.fader());
            CHECK(s.getComponentAt(cf.getX(), cf.getCentreY()) == &col.fader());
            const auto cap = in(strip.captionButton());
            CHECK(s.getComponentAt(cap.getRight() - 1, cap.getCentreY()) == &strip.captionButton());
            const auto mute = in(col.muteToggle());
            CHECK(s.getComponentAt(mute.getX(), mute.getCentreY()) == &col.muteToggle());
            CHECK(s.getComponentAt(s.stripEdge().getBounds().getCentre()) == &s.stripEdge());
            CHECK(s.getComponentAt(s.channelEdge().getBounds().getCentre()) == &s.channelEdge());
        }
}

// ---- H2: el plegado automático no cambia mientras se arrastra -----------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws219a widget: an automatic fold waits for the release and the edge stays under the finger",
                 "[ws219a][widget][fold]")
{
    Rig r(Density::Normal, 1366, 768, true, true, {}, 900);
    auto& s = r.open(1);
    r.engine->completeDeferredEditorShows();
    s.flushFollow();
    REQUIRE(s.foldDecision().left == SideFold::Expanded);
    auto& e = s.stripEdge();
    const int x0 = screenXOfBorder(e, e.borderX());
    e.mouseDown(eventAt(e, x0, 1, false));
    e.mouseDrag(eventAt(e, x0 + 60, 1, true));
    CHECK(s.faderExtra() == 60);
    CHECK(s.foldDecision().left == SideFold::Expanded);
    CHECK(s.stripEdge().isVisible());
    CHECK(s.inputStripBounds().getWidth() == 128);
    e.mouseDrag(eventAt(e, x0 + 20, 1, true));
    CHECK(s.stripEdge().isVisible());
    CHECK(s.foldDecision().left == SideFold::Expanded);
    e.mouseDrag(eventAt(e, x0 + 60, 1, true));
    e.mouseUp(eventAt(e, x0 + 60, 1, true));
    CHECK(s.faderSize() == 2);
    CHECK(s.foldDecision().left == SideFold::Collapsed);
    CHECK(s.foldDecision().leftReason == SideFoldReason::Auto);
    CHECK(s.channelColumnBounds().getWidth() == 128);
}

// ---- Cancelación limpia del arrastre -----------------------------------------------------------------------------

namespace
{
/// Deja un arrastre a medias (+60 px, sin mouseUp) y comprueba que está activo y con el plegado congelado.
struct HalfDrag
{
    explicit HalfDrag(PluginScreen& screen, bool strip = true) : s(screen), e(strip ? s.stripEdge() : s.channelEdge())
    {
        const int x0 = screenXOfBorder(e, e.borderX());
        e.mouseDown(eventAt(e, x0, 1, false));
        e.mouseDrag(eventAt(e, x0 + (strip ? 60 : -60), 1, true));
        REQUIRE(e.dragging());
        REQUIRE(s.faderExtra() == 60);
    }
    void requireClean() const
    {
        CHECK_FALSE(s.stripEdge().dragging());
        CHECK_FALSE(s.channelEdge().dragging());
        CHECK(s.faderExtra() == 0);
        CHECK(s.faderSize() == 0);
        CHECK(s.inputStripBounds().getWidth() == 68);
        CHECK(s.channelColumnBounds().getWidth() == 68);
    }
    PluginScreen& s;
    FaderResizeEdge& e;
};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws219a widget: a drag that loses its mouseUp is cancelled by Esc, focus loss or a button-less event",
                 "[ws219a][widget][cancel]")
{
    int changes = 0;
    {
        Rig r;
        auto& s = r.open(1);
        s.onFaderSizeChanged = [&](bool, int) { ++changes; };
        HalfDrag d(s);
        CHECK(d.e.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))); // Esc con el borde enfocado
        d.requireClean();
        CHECK_FALSE(d.e.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))); // sin arrastre no se traga la tecla
    }
    {
        Rig r;
        auto& s = r.open(1);
        HalfDrag d(s, false);
        d.e.focusLost(juce::Component::FocusChangeType::focusChangedDirectly);
        d.requireClean();
    }
    {
        Rig r;
        auto& s = r.open(1);
        HalfDrag d(s);
        const int x = screenXOfBorder(d.e, d.e.borderX());
        d.e.mouseMove(eventAt(d.e, x, 1, false)); // sin botón pulsado
        d.requireClean();
    }
    {
        Rig r;
        auto& s = r.open(1);
        HalfDrag d(s);
        const int x = screenXOfBorder(d.e, d.e.borderX());
        d.e.mouseDown(eventAt(d.e, x, 1, false)); // llega otro mouseDown con el arrastre aún marcado
        CHECK(s.faderExtra() == 0);               // el anterior se descartó
        d.e.mouseUp(eventAt(d.e, x, 1, false));
        d.requireClean();
    }
    CHECK(changes == 0); // cancelar nunca guarda ni avisa de un tamaño
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws219a widget: a drag is cancelled when the edge hides, leaves the tree or the screen closes or changes channel",
    "[ws219a][widget][cancel]")
{
    {
        Rig r; // el borde deja de ser visible
        auto& s = r.open(1);
        HalfDrag d(s);
        d.e.setVisible(false);
        CHECK_FALSE(d.e.dragging());
        CHECK(s.faderExtra() == 0);
        s.setSize(s.getWidth(), s.getHeight());
        d.requireClean();
    }
    {
        Rig r; // el borde se desengancha del árbol
        auto& s = r.open(1);
        HalfDrag d(s);
        s.removeChildComponent(&d.e);
        CHECK_FALSE(d.e.dragging());
        CHECK(s.faderExtra() == 0);
        s.addAndMakeVisible(d.e);
        s.resized();
        d.requireClean();
    }
    {
        Rig r; // la pantalla se oculta
        auto& s = r.open(1);
        HalfDrag d(s);
        s.setVisible(false);
        CHECK(s.faderExtra() == 0);
        CHECK_FALSE(d.e.dragging());
        s.setVisible(true);
        d.requireClean();
    }
    {
        Rig r; // la pantalla se cierra
        auto& s = r.open(1);
        HalfDrag d(s);
        s.close();
        CHECK(s.faderExtra() == 0);
        CHECK_FALSE(d.e.dragging());
    }
    {
        Rig r; // otro canal
        auto& s = r.open(1);
        HalfDrag d(s);
        s.switchToChannel(ch(2));
        CHECK(s.faderExtra() == 0);
        CHECK_FALSE(d.e.dragging());
        CHECK(s.faderSize() == 0);
        CHECK(s.inputStripBounds().getWidth() == 68);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws219a widget: after a cancel the automatic fold is recalculated",
                 "[ws219a][widget][cancel][fold]")
{
    Rig r(Density::Normal, 1366, 768, true, true, {}, 900);
    auto& s = r.open(1);
    r.engine->completeDeferredEditorShows();
    s.flushFollow();
    REQUIRE(s.foldDecision().left == SideFold::Expanded);
    HalfDrag d(s);
    CHECK(s.foldDecision().left == SideFold::Expanded); // congelado mientras dura
    d.e.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
    d.requireClean();
    CHECK(s.foldDecision().left == SideFold::Expanded); // 962 px caben: sigue desplegada
    CHECK(s.bodyBounds().getWidth() == 962);
    // y con el tamaño grande guardado, cancelar un arrastre deja el plegado automático que toca
    s.setFaderSize(2);
    r.engine->completeDeferredEditorShows();
    s.flushFollow();
    CHECK(s.foldDecision().left == SideFold::Collapsed);
    s.channelEdge().mouseDown(
        eventAt(s.channelEdge(), screenXOfBorder(s.channelEdge(), s.channelEdge().borderX()), 1, false));
    s.channelEdge().mouseDrag(
        eventAt(s.channelEdge(), screenXOfBorder(s.channelEdge(), s.channelEdge().borderX()) + 40, 1, true));
    CHECK(s.channelEdge().dragging());
    s.cancelFaderDrag();
    CHECK(s.faderSize() == 2);
    CHECK(s.foldDecision().left == SideFold::Collapsed);
    CHECK(s.channelColumnBounds().getWidth() == 128);
}
