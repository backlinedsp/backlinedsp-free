// WS-219 (c): retoques de la revisión v3. Lógica pura, sin JUCE: el hueco de los bordes de arrastre (8 px en Normal, 24
// px en Táctil), el hueco del editor con él (cada cifra de Táctil antes y después) y la franja «ESCUCHANDO ENTRADA» de
// la tira del Rack (cuándo está, texto que cabe, nombre accesible). Nombres de TEST_CASE sólo ASCII; etiqueta [ws219c].

#include "backlinedsp/ui/rack/PanelSideLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace backlinedsp::ui;

namespace
{
SideFoldInput holeOf(int bodyWidth, const PanelSideWidths& widths)
{
    SideFoldInput in;
    in.bodyWidth = bodyWidth;
    in.bodyHeight = 600;
    in.widths = widths;
    in.editorInHole = false; // sin editor en el hueco: nunca se pliega sola
    return in;
}
} // namespace

TEST_CASE("ws219c logic: the grab gap is 8 px in Normal and 24 px in Touch", "[ws219c][logic]")
{
    CHECK(panelEdgeGap(false, 8) == 8);
    CHECK(panelEdgeGap(true, 12) == 24);
    CHECK(kPanelEdgeGapTouch == 24);
    CHECK(panelEdgeGap(true, 30) == 30); // nunca más estrecho que el hueco de siempre
    // sin pedirlo, el hueco de los bordes es el de siempre (los tests anteriores no cambian)
    CHECK(panelSideWidths(44, 8).edge == 8);
    CHECK(panelSideWidths(56, 12).edge == 12);
    CHECK(panelSideWidths(56, 12, true, 28, 0, 24).edge == 24);
    CHECK(panelSideWidths(56, 12, true, 28, 0, 24).gap == 12); // el hueco cadena/editor no cambia
    // la columna de la derecha y la franja miden lo mismo con cualquier hueco de borde
    CHECK(panelSideWidths(56, 12, true, 28, 0, 24).right == panelSideWidths(56, 12, true, 28).right);
    CHECK(panelSideWidths(56, 12, true, 28, 0, 24).strip == panelSideWidths(56, 12, true, 28).strip);
}

TEST_CASE("ws219c logic: Touch editor hole loses 24 px (before and after) and Normal does not change",
          "[ws219c][logic]")
{
    struct Row
    {
        bool touch;
        int body, size, before, after;
    };
    // before = la cifra de WS-219 a; after = la de WS-219 c (dos bordes de 24 px en vez de 12 px)
    const Row rows[] = {
        {false, 1342, 0, 962, 962},   {false, 1342, 1, 906, 906},  {false, 1342, 2, 842, 842},
        {false, 1896, 0, 1516, 1516}, {true, 1334, 0, 854, 830},   {true, 1334, 1, 798, 774},
        {true, 1334, 2, 738, 714},    {true, 1888, 0, 1408, 1384}, {true, 1888, 1, 1352, 1328},
        {true, 1888, 2, 1292, 1268},
    };
    for (const auto& r : rows)
    {
        INFO((r.touch ? "Tactil " : "Normal ") << r.body << " tamano " << r.size);
        const int ctl = r.touch ? 56 : 44, gap = r.touch ? 12 : 8, meter = r.touch ? 28 : 24;
        const int extra = panelFaderExtra(r.touch, r.size);
        const auto old = decideSideFold(holeOf(r.body, panelSideWidths(ctl, gap, true, meter, extra)));
        const auto now =
            decideSideFold(holeOf(r.body, panelSideWidths(ctl, gap, true, meter, extra, panelEdgeGap(r.touch, gap))));
        CHECK(old.holeWidth == r.before);
        CHECK(now.holeWidth == r.after);
        CHECK(old.holeWidth - now.holeWidth == (r.touch ? 24 : 0));
    }
    // sin franja de entrada (motor sin claves): sólo cuenta el borde de la columna del canal (12 px de más en Táctil)
    CHECK(decideSideFold(holeOf(1334, panelSideWidths(56, 12))).holeWidth == 906);
    CHECK(decideSideFold(holeOf(1334, panelSideWidths(56, 12, false, 0, 0, 24))).holeWidth == 894);
    // con las dos columnas plegadas no hay borde: el hueco es el de siempre
    auto folded = holeOf(1334, panelSideWidths(56, 12, true, 28, 0, 24));
    folded.userCollapsedLeft = true;
    folded.userCollapsedRight = true;
    CHECK(decideSideFold(folded).holeWidth == 1182);
}

TEST_CASE("ws219c logic: the listening band shows the whole text, then the short one, then only the band",
          "[ws219c][logic]")
{
    const auto measure = [](const std::string& s) { return static_cast<int>(s.size()) * 7; };
    CHECK(stripListenText(300, measure) == "ESCUCHANDO ENTRADA");
    CHECK(stripListenText(18 * 7, measure) == "ESCUCHANDO ENTRADA"); // justo
    CHECK(stripListenText(18 * 7 - 1, measure) == "ESCUCHANDO");
    CHECK(stripListenText(10 * 7, measure) == "ESCUCHANDO");
    CHECK(stripListenText(10 * 7 - 1, measure).empty()); // sólo la franja
    CHECK(stripListenText(0, measure).empty());
}

TEST_CASE("ws219c logic: a strip is listening only with the published key on", "[ws219c][logic]")
{
    ChannelView v;
    CHECK_FALSE(stripListening(v));
    CHECK(stripListenSuffix(v).empty());
    v.listenInput = true; // sin la clave publicada (motor anterior) no escucha
    CHECK_FALSE(stripListening(v));
    v.listenInputKnown = true;
    CHECK(stripListening(v));
    CHECK(stripListenSuffix(v) == ", escuchando la entrada");
    v.listenInput = false;
    CHECK_FALSE(stripListening(v));
}

TEST_CASE("ws219c logic: Touch 1366 folds the chain on its own sooner (the limits that move)", "[ws219c][logic]")
{
    // Un editor de `need` px de ancho cabe si la cadena sigue desplegada. Antes de WS-219 (c) cabian hasta 854 / 798 /
    // 738 px con franja (serie / medio / grande) y 906 sin ella; ahora hasta 830 / 774 / 714 y 894.
    const auto leftFolds = [](int need, const PanelSideWidths& w)
    {
        auto in = holeOf(1334, w);
        in.editorInHole = true;
        in.need.known = true;
        in.need.width = need;
        in.need.height = 100; // alto de sobra: sin escala
        in.bodyHeight = 600;
        return decideSideFold(in).left == SideFold::Collapsed;
    };
    const int before[3] = {854, 798, 738};
    for (int size = 0; size < 3; ++size)
    {
        const int extra = panelFaderExtra(true, size);
        const auto old = panelSideWidths(56, 12, true, 28, extra);
        const auto now = panelSideWidths(56, 12, true, 28, extra, panelEdgeGap(true, 12));
        INFO("tamano " << size);
        CHECK_FALSE(leftFolds(before[size], old));
        CHECK(leftFolds(before[size] + 1, old));
        CHECK_FALSE(leftFolds(before[size] - 24, now));
        CHECK(leftFolds(before[size] - 23, now));
        CHECK(leftFolds(before[size], now)); // el editor que antes cabia ahora pliega la cadena
    }
    // sin franja (motor sin claves): 906 -> 894
    CHECK_FALSE(leftFolds(906, panelSideWidths(56, 12)));
    CHECK(leftFolds(907, panelSideWidths(56, 12)));
    CHECK_FALSE(leftFolds(894, panelSideWidths(56, 12, false, 0, 0, 24)));
    CHECK(leftFolds(895, panelSideWidths(56, 12, false, 0, 0, 24)));
}
