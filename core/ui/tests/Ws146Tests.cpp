// WS-146: regla del Rack en Táctil (una fila con tiras estrechas; si no cabe, una fila con desplazamiento horizontal y
// la salida fija) y alineación del pozo de salida. Lógica pura, sin JUCE. Nombres de TEST_CASE sólo ASCII
// (ctest/Windows).

#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/rack/RackGrid.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace backlinedsp::ui;

namespace
{
LayoutMetrics touchMetrics()
{
    return layoutFor(Density::Touch, TextScale::Normal);
}
LayoutMetrics normalMetrics()
{
    return layoutFor(Density::Normal, TextScale::Normal);
}

/// Alto útil del Rack a 768 px de ventana en cada densidad: ventana menos barra superior y franja de modos
/// (aproximado; las tablas fijan alturas explícitas).
constexpr int kHeight768 = 600;
} // namespace

TEST_CASE("ws146 logic: touch minimum strip width keeps three 56 px buttons", "[ws146][logic]")
{
    const auto m = touchMetrics();
    CHECK(m.ctl == 56);
    CHECK(touchStripMinWidth(m) == 3 * 56 + 2 * kNarrowButtonGap + 2 * m.stripPad);
    CHECK(touchStripMinWidth(m) == 200);
    // Con el ancho mínimo el botón sigue midiendo 56 px; con el de siempre, también.
    const int inner = touchStripMinWidth(m) - 2 * m.stripPad;
    const int gap = buttonGapFor(m, inner);
    CHECK(gap == kNarrowButtonGap);
    CHECK((inner - 2 * gap) / 3 >= m.ctl);
    CHECK(buttonGapFor(m, m.stripMinWidth - 2 * m.stripPad) == m.gap); // 220: el hueco de siempre
    // Normal no cambia con ningun ancho que admita su minimo.
    const auto n = normalMetrics();
    for (int w = n.stripMinWidth; w <= 400; ++w)
        CHECK(buttonGapFor(n, w - 2 * n.stripPad) == n.gap);
}

namespace
{
struct Ws146Case
{
    int width;
    int height;
    int strips;
    int outputs;
    int rows;
    bool scroll;
};
} // namespace

TEST_CASE("ws146 logic: touch table, one row when it fits, scroll when it does not", "[ws146][logic]")
{
    const auto m = touchMetrics();
    const Ws146Case table[] = {
        // 1366 x 768: 5 tiras + salida caben en una fila (tira ~215 px)
        {1366, kHeight768, 5, 2, 1, false},
        {1366, kHeight768, 4, 2, 1, false},
        {1366, kHeight768, 5, 6, 1, false}, // salida de 6 medidores: sigue en una fila
        {1366, kHeight768, 1, 2, 1, false},
        // 1024: no caben; partir en filas dejaria el fader por debajo de 120 px: una fila que se desplaza
        {1024, kHeight768, 5, 2, 1, true},
        {1024, kHeight768, 8, 2, 1, true},
        // 1920: 7 tiras caben (228 px); 8 o mas ya no
        {1920, 900, 7, 2, 1, false},
        {1920, 900, 12, 2, 1, true},
        {1920, 900, 16, 2, 1, true},
    };
    for (const auto& c : table)
    {
        INFO(c.width << "x" << c.height << " tiras " << c.strips << " salidas " << c.outputs);
        const auto g = layoutRackGrid(m, c.width, c.height, c.strips, c.outputs, true);
        CHECK(g.rows == c.rows);
        CHECK(g.scrollHorizontal == c.scroll);
        CHECK_FALSE(g.scrollVertical);
        REQUIRE(static_cast<int>(g.strips.size()) == c.strips);
        if (!c.scroll)
        {
            CHECK(g.stripWidth >= touchStripMinWidth(m));
            CHECK(g.contentWidth == 0);
            for (const auto& s : g.strips)
                CHECK(s.right() <= g.output.x);
        }
        else
        {
            CHECK(g.stripWidth == m.stripMinWidth);
            CHECK(g.contentWidth == m.margin + c.strips * g.stripWidth + (c.strips - 1) * m.gap + m.margin);
            CHECK(g.contentWidth > c.width - g.outputWidth - m.margin);
            // La salida queda fija a la derecha, en la misma fila y con la misma altura que las tiras.
            CHECK(g.output.right() == c.width - m.margin);
            CHECK(g.output.y == g.strips.front().y);
            CHECK(g.output.h == g.strips.front().h);
        }
        for (const auto& s : g.strips)
        {
            CHECK(s.y == g.strips.front().y); // una sola fila
            CHECK(s.w >= touchStripMinWidth(m));
        }
        // Con varias filas el fader nunca queda por debajo de 120 px ni hay fila fuera de la pantalla.
        if (g.rows > 1)
        {
            CHECK((g.rowHeight + 2) / 4 >= kTouchMinFaderTravel);
            CHECK_FALSE(g.scrollVertical);
        }
    }
}

TEST_CASE("ws146 logic: touch never splits into rows with a fader under 120 px", "[ws146][logic]")
{
    const auto m = touchMetrics();
    for (const int width : {900, 1024, 1280, 1366, 1600, 1920, 2560})
        for (const int height : {480, 600, 700, 900, 1200})
            for (int strips = 1; strips <= 16; ++strips)
            {
                INFO(width << "x" << height << " tiras " << strips);
                const auto g = layoutRackGrid(m, width, height, strips, 2, true);
                if (g.rows > 1)
                {
                    CHECK((g.rowHeight + 2) / 4 >= kTouchMinFaderTravel);
                    CHECK_FALSE(g.scrollVertical);
                }
                if (g.scrollHorizontal)
                {
                    CHECK(g.rows == 1);
                    CHECK(g.stripWidth >= touchStripMinWidth(m));
                }
                if (g.rows == 1 && !g.scrollHorizontal)
                    CHECK(g.stripWidth >= touchStripMinWidth(m));
            }
}

TEST_CASE("ws146 logic: normal density is untouched by the touch rule", "[ws146][logic]")
{
    const auto m = normalMetrics();
    for (const int width : {1024, 1280, 1366, 1920})
        for (int strips = 1; strips <= 16; ++strips)
        {
            INFO(width << " tiras " << strips);
            const auto a = layoutRackGrid(m, width, kHeight768, strips, 2);
            const auto b = layoutRackGrid(m, width, kHeight768, strips, 2, false);
            CHECK_FALSE(a.scrollHorizontal);
            CHECK(a.rows == b.rows);
            CHECK(a.stripWidth == b.stripWidth);
            CHECK(a.strips == b.strips);
            CHECK(a.output == b.output);
        }
    // WS-143 / captura: Normal a 1366 una fila; a 1024 dos filas
    CHECK(layoutRackGrid(m, 1366, kHeight768, 5, 2).rows == 1);
    CHECK(layoutRackGrid(m, 1024, kHeight768, 5, 2).rows == 2);
    // La regla Tactil con la tira de siempre (220) tampoco cambia donde ya cabia: 1920 con 5 tiras
    const auto t = touchMetrics();
    CHECK(layoutRackGrid(t, 1920, 900, 5, 2, true).rows == 1);
    CHECK(layoutRackGrid(t, 1920, 900, 5, 2, true).stripWidth >= t.stripMinWidth);
}

TEST_CASE("ws146 logic: why touch 1366 gave two rows of about 430 px with the 220 px minimum", "[ws146][logic]")
{
    // Regla de RackGrid.cpp (WS-075): una fila sólo si (W - 2·margen - n·hueco - salida) / n >= stripMinWidth.
    // Táctil (margen 16, hueco 12, salida 184): (1366 - 32 - 5·12 - 184) / 5 = 218 < 220 por 2 px, así que pasa a 2
    // filas (3 + 2 tiras, la salida en la última): las de la primera fila miden 436-437 px (1310 / 3, el resto de 1 px
    // va a las primeras).
    const auto m = touchMetrics();
    const auto old = layoutRackGrid(m, 1366, kHeight768, 5, 2); // regla de antes (touch = false)
    const int single = (1366 - 2 * m.margin - 5 * m.gap - old.outputWidth) / 5;
    CHECK(single == 218);
    CHECK(single < m.stripMinWidth);
    CHECK(m.stripMinWidth == 220);
    CHECK(old.rows == 2);
    // Primera fila: 3 tiras que, con sus 2 huecos, llenan exactamente el ancho disponible (1366 - 2·margen).
    int sum = 0;
    int widest = 0;
    int narrowest = 1 << 20;
    for (int i = 0; i < 3; ++i)
    {
        const int w = old.strips[static_cast<std::size_t>(i)].w;
        sum += w;
        widest = std::max(widest, w);
        narrowest = std::min(narrowest, w);
        CHECK(old.strips[static_cast<std::size_t>(i)].y == old.strips.front().y);
    }
    CHECK(sum + 2 * m.gap == 1366 - 2 * m.margin);
    CHECK(widest - narrowest <= 1);
    CHECK(narrowest >= 436);
    CHECK(widest <= 437);
    // Con el mínimo de tres botones M/S/B (200 px) cabe una sola fila de 218 px.
    const auto now = layoutRackGrid(m, 1366, kHeight768, 5, 2, true);
    CHECK(now.rows == 1);
    CHECK(now.stripWidth == single);
}
