// WS-219 (c): retoques de la revisión v3, sobre el Rack completo con MockEngine (widgets JUCE sin ventana: nada en el
// escritorio, ninguna entrada simulada, ningún dispositivo). Cubre el borde de arrastre (línea gris en reposo; acento
// con el ratón encima, con foco y arrastrando; orden real de eventos), la zona de agarre de 24 px en Táctil y de 8 px
// en Normal sin solapar ningún mando, el icono de auriculares del botón «Escuchar entrada» y la franja «ESCUCHANDO
// ENTRADA» de la tira del Rack (idéntica píxel a píxel sin escucha, acento con ella, nombre accesible, tira estrecha).
// Nombres de TEST_CASE sólo ASCII; etiqueta [ws219c].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChannelColumn.h"
#include "backlinedsp/ui/PanelSideColumns.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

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
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768, bool published = true)
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(published);
        engine->setInputListenPublished(true);
        for (std::uint32_t n = 1; n <= 3; ++n)
        {
            engine->setHasEditor(pl(n), true);
            engine->setEditorNaturalSize(pl(n), 600, 536);
        }
        RackViewOptions options;
        options.density = d;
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
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: sólo la marca de visibilidad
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
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> p, int clicks = 1, bool dragged = false)
{
    const auto pf = p.toFloat();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pf, juce::ModifierKeys(), 0.0f, 0.0f,
                            0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), pf, juce::Time::getCurrentTime(),
                            clicks, dragged);
}

juce::Colour pixelOf(juce::Component& c, juce::Point<int> p)
{
    return c.createComponentSnapshot(c.getLocalBounds(), false, 1.0f).getPixelAt(p.x, p.y);
}

bool sameImage(const juce::Image& a, const juce::Image& b, juce::Rectangle<int>* firstDiffBounds = nullptr)
{
    if (a.getWidth() != b.getWidth() || a.getHeight() != b.getHeight())
        return false;
    juce::Rectangle<int> diff;
    for (int y = 0; y < a.getHeight(); ++y)
        for (int x = 0; x < a.getWidth(); ++x)
            if (a.getPixelAt(x, y) != b.getPixelAt(x, y))
                diff = diff.isEmpty() ? juce::Rectangle<int>(x, y, 1, 1) : diff.getUnion({x, y, 1, 1});
    if (firstDiffBounds != nullptr)
        *firstDiffBounds = diff;
    return diff.isEmpty();
}
} // namespace

// ---- 1B: el borde
// ----------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws219c widget: the edge is grey at rest and accent with mouse, focus and drag",
                 "[ws219c][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const bool strip : {true, false})
        {
            Rig r(d, 1366, d == Density::Touch ? 900 : 768);
            auto& s = r.open(1);
            auto& e = strip ? s.stripEdge() : s.channelEdge();
            REQUIRE(e.isVisible());
            INFO("densidad " << static_cast<int>(d) << (strip ? " franja" : " columna"));
            const auto accent = DesignComponent::colour(e.tokens().accent);
            const auto line = DesignComponent::colour(e.controlBorder());
            const juce::Point<int> onLine(e.borderX(), 3); // sobre la línea, arriba de los puntos
            CHECK_FALSE(e.lit());
            CHECK(pixelOf(e, onLine) == line); // reposo: el color de borde del tema, no el de acento
            CHECK(pixelOf(e, onLine) != accent);

            // ratón encima (mouseEnter) -> acento; al salir vuelve
            e.mouseEnter(mouseAt(e, {e.borderX(), 20}));
            CHECK(e.lit());
            CHECK(pixelOf(e, onLine) == accent);
            e.mouseExit(mouseAt(e, {e.borderX(), 20}));
            CHECK_FALSE(e.lit());
            CHECK(pixelOf(e, onLine) == line);

            // arrastrando (mouseDown, mouseDrag, mouseUp) -> acento y al soltar vuelve
            e.mouseDown(mouseAt(e, {e.borderX(), 20}));
            e.mouseDrag(mouseAt(e, {e.borderX() + 12, 20}, 1, true));
            CHECK(e.dragging());
            CHECK(e.lit());
            CHECK(pixelOf(e, onLine) == accent);
            e.mouseUp(mouseAt(e, {e.borderX() + 12, 20}, 1, true));
            CHECK_FALSE(e.dragging());
            e.cancelDrag();
        }
}

TEST_CASE_METHOD(JuceFixture, "ws219c widget: a click or a drag leaves the edge at rest once the mouse is gone",
                 "[ws219c][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, 1366, d == Density::Touch ? 900 : 768);
        auto& s = r.open(1);
        auto& e = s.stripEdge();
        REQUIRE(e.isVisible());
        const auto accent = DesignComponent::colour(e.tokens().accent);
        const juce::Point<int> onLine(e.borderX(), 3);
        const juce::Point<int> inside(e.borderX(), 20);
        // clic y salir: el clic toma el foco (para las flechas) pero eso no enciende el borde
        e.mouseEnter(mouseAt(e, inside));
        e.mouseDown(mouseAt(e, inside));
        e.focusGained(juce::Component::focusChangedByMouseClick);
        e.mouseUp(mouseAt(e, inside));
        e.mouseExit(mouseAt(e, inside));
        CHECK_FALSE(e.lit());
        CHECK(pixelOf(e, onLine) != accent);
        // arrastre y soltar fuera del borde: reposo
        e.mouseEnter(mouseAt(e, inside));
        e.mouseDown(mouseAt(e, inside));
        e.mouseDrag(mouseAt(e, {inside.x + 30, 20}, 1, true));
        CHECK(e.lit());
        e.mouseUp(mouseAt(e, {inside.x + 30, 20}, 1, true));
        e.mouseExit(mouseAt(e, {inside.x + 30, 20}));
        CHECK_FALSE(e.lit());
        // Esc cancela el arrastre: reposo
        e.mouseEnter(mouseAt(e, inside));
        e.mouseDown(mouseAt(e, inside));
        e.mouseDrag(mouseAt(e, {inside.x + 30, 20}, 1, true));
        CHECK(e.dragging());
        e.mouseExit(mouseAt(e, inside));
        CHECK(e.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
        CHECK_FALSE(e.dragging());
        CHECK_FALSE(e.lit());
        CHECK(pixelOf(e, onLine) != accent);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws219c widget: the edge gets accent with Tab focus and loses it with the focus",
                 "[ws219c][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& e = s.stripEdge();
    REQUIRE(e.isVisible());
    const auto accent = DesignComponent::colour(e.tokens().accent);
    const juce::Point<int> onLine(e.borderX(), 3);
    CHECK_FALSE(e.lit());
    e.focusGained(juce::Component::focusChangedByTabKey);
    CHECK(e.lit());
    CHECK(pixelOf(e, onLine) == accent);
    e.focusLost(juce::Component::focusChangedByTabKey);
    CHECK_FALSE(e.lit());
    CHECK(pixelOf(e, onLine) != accent);
}

// ---- 4B: la zona de agarre
// ---------------------------------------------------------------------------------------------

namespace
{
/// Todos los descendientes visibles de `parent`, en coordenadas de `screen`.
void collectVisible(PluginScreen& screen, juce::Component& parent, std::vector<juce::Rectangle<int>>& out)
{
    for (auto* child : parent.getChildren())
        if (child->isVisible())
        {
            out.push_back(screen.getLocalArea(&parent, child->getBounds()));
            collectVisible(screen, *child, out);
        }
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws219c widget: the grab zone is 8 px in Normal and 24 px in Touch, off every control",
                 "[ws219c][widget][audit]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const int width : {1366, 1920})
            for (int size = 0; size < 3; ++size)
            {
                Rig r(d, width, width == 1920 ? 1080 : (d == Density::Touch ? 900 : 768));
                auto& s = r.open(1);
                s.setFaderSizes(size, size);
                const auto lm = layoutFor(d, currentTextScale());
                const int expect = d == Density::Touch ? 24 : lm.gap;
                INFO("densidad " << static_cast<int>(d) << " ancho " << width << " tamano " << size);
                REQUIRE(s.stripEdge().isVisible());
                REQUIRE(s.channelEdge().isVisible());
                CHECK(lm.gap == (d == Density::Touch ? 12 : 8));
                CHECK(s.stripEdge().getWidth() == expect);
                CHECK(s.channelEdge().getWidth() == expect);
                // la zona ocupa el hueco entero: pegada a su columna y a lo que tiene al lado
                CHECK(s.stripEdge().getX() == s.inputStripBounds().getRight());
                CHECK(s.stripEdge().getRight() == s.chainColumnBounds().getX());
                CHECK(s.channelEdge().getRight() == s.channelColumnBounds().getX());
                CHECK(s.channelEdge().getX() == s.bodyBounds().getRight());
                CHECK(s.stripEdge().borderX() == expect / 2);
                // y no solapa ningún mando: ni los de la franja (con «Escuchar entrada»), ni los de la cadena (con su
                // botón de plegar), ni los de la columna del canal, ni el hueco del editor ni la cabecera
                std::vector<juce::Rectangle<int>> controls;
                collectVisible(s, s.inputStrip(), controls);
                collectVisible(s, s.chainColumn(), controls);
                collectVisible(s, s.channelColumn(), controls);
                CHECK(s.inputStrip().listenShown());
                CHECK(controls.size() > 10);
                controls.push_back(s.inputStripBounds());
                controls.push_back(s.chainColumnBounds());
                controls.push_back(s.channelColumnBounds());
                controls.push_back(s.bodyBounds());
                controls.push_back(s.headerBounds());
                for (auto* edge : {&s.stripEdge(), &s.channelEdge()})
                    for (const auto& c : controls)
                        CHECK_FALSE(edge->getBounds().intersects(c));
                CHECK_FALSE(s.stripEdge().getBounds().intersects(s.channelEdge().getBounds()));
            }
}

TEST_CASE_METHOD(JuceFixture, "ws219c widget: the Touch editor gives up 24 px and Normal does not change",
                 "[ws219c][widget]")
{
    {
        Rig r(Density::Normal, 1366, 768);
        CHECK(r.open(1).bodyBounds().getWidth() == 962);
    }
    {
        Rig r(Density::Touch, 1366, 900);
        CHECK(r.open(1).bodyBounds().getWidth() == 830); // antes 854
    }
    {
        Rig r(Density::Touch, 1366, 900);
        auto& s = r.open(1);
        s.setSideCollapsed(true);
        s.setChannelCollapsed(true);
        CHECK(s.bodyBounds().getWidth() == 1182); // plegadas no hay borde: igual que antes
        CHECK_FALSE(s.channelEdge().isVisible());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws219c widget: dragging the wide Touch edge still resizes the columns",
                 "[ws219c][widget]")
{
    Rig r(Density::Touch, 1366, 900);
    auto& s = r.open(1);
    auto& e = s.stripEdge();
    const int w0 = s.inputStripBounds().getWidth();
    // el toque cae en el borde del hueco de 24 px, lejos del centro: también agarra
    e.mouseDown(mouseAt(e, {2, 40}));
    e.mouseDrag(mouseAt(e, {2 + 30, 40}, 1, true));
    e.mouseUp(mouseAt(e, {2 + 30, 40}, 1, true));
    CHECK(s.inputStripBounds().getWidth() > w0);
}

// ---- 5B: el icono
// ------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws219c widget: the listen-input button wears the same headphones as listen-bypass",
                 "[ws219c][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, 1366, d == Density::Touch ? 900 : 768);
        auto& s = r.open(1);
        REQUIRE(s.inputStrip().listenShown());
        CHECK(s.inputStrip().listenButton().icon() == Icon::Headphones);
        CHECK(s.inputStrip().listenButton().icon() == s.listenButton().icon());
    }
}

// ---- 6A: aviso en la cabecera y borde de acento de la tira (sustituye a la franja, decisión del 2026-11-17)
// ----------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws219c widget: a listening strip warns in its header and rims in accent; without listening it is identical",
    "[ws219c][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const int width : {420, ChannelColumn::minWidth(d)})
        {
            MockEngine engine(session(), EditionLimits::unlimited());
            engine.setInputListenPublished(true);
            ChannelColumn col(engine);
            col.setStyle(ThemeMode::Dark, d, TextScale::Normal);
            col.setView(engine.state().channels[0], 0, false, {});
            col.setSize(width, 600);
            INFO("densidad " << static_cast<int>(d) << " ancho " << width);
            const auto before = col.createComponentSnapshot(col.getLocalBounds(), false, 1.0f);
            const auto titleBefore = col.getTitle();
            const auto boundsBefore = col.cards().getBounds();
            CHECK_FALSE(titleBefore.contains("escuchando"));
            CHECK(col.listenCaptionText().isEmpty());

            // en escucha (lo mantenga quien lo mantenga: sólo cuenta el estado publicado)
            engine.setOtherClientListening(ch(1), true);
            col.setView(engine.state().channels[0], 0, false, {});
            const auto during = col.createComponentSnapshot(col.getLocalBounds(), false, 1.0f);
            const auto accent = DesignComponent::colour(col.tokens().accent);
            CHECK(col.cards().getBounds() == boundsBefore); // no se mueve nada
            // borde de 2 px por dentro, en los cuatro lados
            for (const auto p :
                 {juce::Point<int>(1, col.getHeight() / 2), juce::Point<int>(width - 2, col.getHeight() / 2),
                  juce::Point<int>(width / 2, 1), juce::Point<int>(width / 2, col.getHeight() - 2)})
                CHECK(during.getPixelAt(p.x, p.y) == accent);
            CHECK(col.getTitle().contains("escuchando la entrada"));
            // el texto es el que cabe; con 300 px, entero
            const auto text = col.listenCaptionText();
            CHECK((text == "ESCUCHANDO ENTRADA" || text == "ESCUCHANDO" || text.isEmpty()));
            if (width == 420)
                CHECK(text == "ESCUCHANDO ENTRADA");
            // lo único que cambia fuera del borde es la segunda línea de la cabecera; las tarjetas no se tocan
            const auto inner = col.getLocalBounds().reduced(3);
            juce::Rectangle<int> diff;
            for (int y = inner.getY(); y < inner.getBottom(); ++y)
                for (int x = inner.getX(); x < inner.getRight(); ++x)
                    if (before.getPixelAt(x, y) != during.getPixelAt(x, y))
                        diff = diff.isEmpty() ? juce::Rectangle<int>(x, y, 1, 1) : diff.getUnion({x, y, 1, 1});
            CHECK((diff.isEmpty() || col.titleBounds().contains(diff)));
            CHECK_FALSE(diff.intersects(col.cards().getBounds()));
            CHECK((text.isEmpty() ? diff.isEmpty() : !diff.isEmpty()));

            // fuera de la escucha la tira es idéntica a la de antes, píxel a píxel
            engine.setOtherClientListening(ch(1), false);
            col.setView(engine.state().channels[0], 0, false, {});
            CHECK(sameImage(before, col.createComponentSnapshot(col.getLocalBounds(), false, 1.0f)));
            CHECK(col.getTitle() == titleBefore);
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws219c widget: the header caption falls back to the short text and then to the normal one",
                 "[ws219c][widget]")
{
    MockEngine engine(session(), EditionLimits::unlimited());
    engine.setInputListenPublished(true);
    engine.setOtherClientListening(ch(1), true);
    ChannelColumn col(engine);
    col.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    col.setView(engine.state().channels[0], 0, false, {});
    juce::String last = "-";
    bool sawFull = false;
    for (int width = 80; width <= 400; ++width)
    {
        col.setSize(width, 600);
        const auto text = col.listenCaptionText();
        CHECK((text == "ESCUCHANDO ENTRADA" || text == "ESCUCHANDO" || text.isEmpty()));
        // monótono: al ensanchar sólo se pasa de vacío a corto y de corto a entero
        const int rank = text.isEmpty() ? 0 : (text == "ESCUCHANDO" ? 1 : 2);
        const int lastRank = last == "-" ? 0 : (last.isEmpty() ? 0 : (last == "ESCUCHANDO" ? 1 : 2));
        CHECK(rank >= lastRank);
        last = text;
        sawFull = sawFull || rank == 2;
    }
    CHECK(sawFull);
}

TEST_CASE_METHOD(JuceFixture, "ws219c widget: a motor without the key never changes the strip", "[ws219c][widget]")
{
    MockEngine engine(session(), EditionLimits::unlimited());
    engine.setInputListenPublished(false);
    ChannelColumn col(engine);
    col.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    col.setView(engine.state().channels[0], 0, false, {});
    col.setSize(300, 600);
    const auto before = col.createComponentSnapshot(col.getLocalBounds(), false, 1.0f);
    engine.setOtherClientListening(ch(1), true);
    col.setView(engine.state().channels[0], 0, false, {});
    CHECK(sameImage(before, col.createComponentSnapshot(col.getLocalBounds(), false, 1.0f)));
}

TEST_CASE_METHOD(JuceFixture, "ws219c widget: the Rack follows the published state into its strips", "[ws219c][widget]")
{
    Rig r;
    REQUIRE(r.rack->column(0) != nullptr);
    CHECK_FALSE(r.rack->column(0)->view().listenInput);
    r.engine->setOtherClientListening(ch(1), true);
    r.rack->column(0)->setView(r.engine->state().channels[0], 0, false, {});
    CHECK(r.rack->column(0)->view().listenInput);
    CHECK(r.rack->column(0)->getTitle().contains("escuchando la entrada"));
    CHECK_FALSE(r.rack->column(1)->getTitle().contains("escuchando")); // el otro canal no
}

TEST_CASE_METHOD(JuceFixture, "ws219c widget: listening covers no card and intercepts no click", "[ws219c][widget]")
{
    Rig r;
    auto& col = *r.rack->column(0);
    std::vector<const juce::Component*> before;
    std::vector<juce::Point<int>> points;
    for (int y = 4; y < col.getHeight(); y += 17)
        for (int x = 4; x < col.getWidth(); x += 23)
            points.push_back(r.rack->getLocalPoint(&col, juce::Point<int>(x, y)));
    for (const auto& p : points)
        before.push_back(r.rack->getComponentAt(p));
    r.engine->setOtherClientListening(ch(1), true);
    col.setView(r.engine->state().channels[0], 0, false, {});
    for (std::size_t i = 0; i < points.size(); ++i)
        CHECK(r.rack->getComponentAt(points[i]) == before[i]);
}

// ---- «Escuchar entrada» lo mantiene otro cliente: contorno de acento, no relleno
// ----------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws219c widget: the button of another client is outlined and mine is filled",
                 "[ws219c][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, 1366, d == Density::Touch ? 900 : 768);
        auto& s = r.open(1);
        auto& b = s.inputStrip().listenButton();
        REQUIRE(s.inputStrip().listenShown());
        INFO("densidad " << static_cast<int>(d));
        const auto accent = DesignComponent::colour(b.tokens().accent);
        const juce::Point<int> rim(1, b.getHeight() / 2), inside(4, b.getHeight() / 2);
        const auto rest = pixelOf(b, inside);
        CHECK_FALSE(b.outlined());
        CHECK(pixelOf(b, rim) != accent);

        // lo mantiene otro cliente: contorno de acento y fondo normal
        r.engine->setOtherClientListening(ch(1), true);
        s.refresh();
        CHECK(b.outlined());
        CHECK_FALSE(b.active());
        CHECK(pixelOf(b, rim) == accent);
        CHECK(pixelOf(b, inside) == rest);
        const auto outlinedImage = b.createComponentSnapshot(b.getLocalBounds(), false, 1.0f);
        CHECK(b.getTitle().contains("Otro cliente"));

        // lo pulso yo (el motor ya lo da por encendido): relleno de acento
        b.press();
        s.refresh();
        CHECK_FALSE(b.outlined());
        CHECK(b.active());
        CHECK(pixelOf(b, inside) == accent);
        CHECK_FALSE(sameImage(outlinedImage, b.createComponentSnapshot(b.getLocalBounds(), false, 1.0f)));
        b.release();
    }
}
