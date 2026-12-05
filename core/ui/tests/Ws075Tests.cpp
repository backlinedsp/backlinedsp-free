// WS-075: lógica pura del Rack v2: retención de picos y clip, textos de la tira, salidas en uso y disposición del Rack
// (filas, anchos, sin scroll horizontal). Sin JUCE, sin ventanas. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/ColumnLayout.h"
#include "backlinedsp/ui/rack/MeterHold.h"
#include "backlinedsp/ui/rack/RackGrid.h"
#include "backlinedsp/ui/rack/StripLayout.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
LayoutMetrics normal()
{
    return layoutFor(Density::Normal, TextScale::Normal);
}
LayoutMetrics touch()
{
    return layoutFor(Density::Touch, TextScale::Normal);
}

bool overlap(const GridRect& a, const GridRect& b)
{
    return a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}
} // namespace

// ---- MeterHold
// -------------------------------------------------------------------------------------------------------

TEST_CASE("ws075 hold: the peak line holds for 1.5 s and then falls to the current level", "[ws075][hold]")
{
    MeterHold hold;
    CHECK(hold.update(-6.0f, 1000));
    CHECK(hold.holdDb() == -6.0f);
    CHECK_FALSE(hold.update(-20.0f, 1500)); // 0,5 s despues: sigue
    CHECK(hold.holdDb() == -6.0f);
    CHECK_FALSE(hold.update(-20.0f, 2400)); // 1,4 s: sigue
    CHECK(hold.holdDb() == -6.0f);
    CHECK(hold.update(-20.0f, 2500)); // 1,5 s: cae al nivel actual
    CHECK(hold.holdDb() == -20.0f);
    CHECK(hold.update(-3.0f, 2600)); // un pico mayor reemplaza al retenido al instante
    CHECK(hold.holdDb() == -3.0f);
}

TEST_CASE("ws075 hold: clip lights at 0 dBFS, stays 2 s and one tap clears it", "[ws075][hold]")
{
    MeterHold hold;
    hold.update(-12.0f, 0);
    CHECK_FALSE(hold.clip());
    CHECK(hold.update(0.5f, 100));
    CHECK(hold.clip());
    hold.update(-30.0f, 1000);
    CHECK(hold.clip()); // 0,9 s despues
    hold.update(-30.0f, 2099);
    CHECK(hold.clip());
    CHECK(hold.update(-30.0f, 2100)); // 2 s desde el ultimo toque de 0 dB
    CHECK_FALSE(hold.clip());

    hold.update(3.0f, 3000);
    REQUIRE(hold.clip());
    hold.clearClip();
    CHECK_FALSE(hold.clip());
    hold.update(-30.0f, 3010);
    CHECK_FALSE(hold.clip()); // un toque lo apaga y no vuelve solo
}

TEST_CASE("ws075 hold: NaN and values below the floor are clamped", "[ws075][hold]")
{
    MeterHold hold;
    hold.update(-200.0f, 10);
    CHECK(hold.holdDb() == kMinDb);
    hold.update(std::nanf(""), 20);
    CHECK(hold.holdDb() == kMinDb);
    hold.update(40.0f, 30);
    CHECK(hold.holdDb() == kMaxDb);
    hold.reset();
    CHECK(hold.holdDb() == kMinDb);
    CHECK_FALSE(hold.clip());
}

// ---- Textos y salidas
// ------------------------------------------------------------------------------------------------

TEST_CASE("ws075 strip text: the source of a channel", "[ws075][strip]")
{
    ChannelView c;
    c.in = {1};
    CHECK(sourceCaption(c) == "Ent 1");
    c.in = {1, 2};
    CHECK(sourceCaption(c) == "Ent 1-2");
    c.in = {2, 1, 2};
    CHECK(sourceCaption(c) == "Ent 1-2");
    c.in = {1, 3};
    CHECK(sourceCaption(c) == "Ent 1, 3");
    c.in = {};
    CHECK(sourceCaption(c) == "Sin entrada");
    c.bus = true;
    CHECK(sourceCaption(c) == "Env\xc3\xados");
    c.bus = false;
    c.sendSources = {ChannelId{1}};
    CHECK(sourceCaption(c) == "Env\xc3\xados");

    c.sends = {};
    CHECK(sendsCaption(c).empty());
    c.sends.resize(2);
    CHECK(sendsCaption(c) == "Env\xc3\xados: 2");
}

TEST_CASE("ws075 outputs: the physical outputs in use, sorted, without repeats, from active channels",
          "[ws075][outputs]")
{
    RackState st;
    CHECK(usedOutputs(st) == std::vector<int>{1, 2}); // sin canales: L y R
    ChannelView a, b, off;
    a.out = {2, 1};
    b.out = {2, 5};
    off.out = {7};
    off.active = false;
    st.channels = {a, b, off};
    CHECK(usedOutputs(st) == std::vector<int>{1, 2, 5});
    st.channels = {off};
    CHECK(usedOutputs(st) == std::vector<int>{1, 2}); // nada activo: las dos primeras
}

TEST_CASE("ws075 outputs: eight meters fit and the rest become a +N line", "[ws075][outputs]")
{
    CHECK(splitOutputs(2).shown == 2);
    CHECK(splitOutputs(2).hidden == 0);
    CHECK(splitOutputs(8).shown == 8);
    CHECK(splitOutputs(8).hidden == 0);
    CHECK(splitOutputs(11).shown == 8);
    CHECK(splitOutputs(11).hidden == 3);
    CHECK(splitOutputs(0).shown == 0);
}

// ---- Disposición
// -----------------------------------------------------------------------------------------------------

TEST_CASE("ws075 grid: strip widths match the table of docs/06 and ADR-0010 annex C", "[ws075][grid]")
{
    struct Row
    {
        int width;
        int normal;
        int touch; // 0 = no aplica
    };
    // 4 tiras y una salida de 2 medidores, texto Normal.
    const Row rows[] = {{1024, 206, 0},   {1180, 245, 229}, {1280, 270, 254},
                        {1366, 291, 275}, {1440, 310, 294}, {1920, 430, 414}};
    for (const auto& r : rows)
    {
        INFO("ancho " << r.width);
        const auto gridN = layoutRackGrid(normal(), r.width, 700, 4, 2);
        CHECK(gridN.rows == 1);
        CHECK(gridN.stripWidth == r.normal);
        if (r.touch != 0)
        {
            const auto gridT = layoutRackGrid(touch(), r.width, 700, 4, 2);
            CHECK(gridT.rows == 1);
            CHECK(gridT.stripWidth == r.touch);
        }
    }
}

TEST_CASE("ws075 grid: one row at the minimum windows of WS-085, with the output on the right", "[ws075][grid]")
{
    for (const auto& [m, w, h] : {std::tuple{normal(), 1024, 640}, std::tuple{touch(), 1180, 720}})
    {
        const auto g = layoutRackGrid(m, w, h - 2 * (m.ctl + 2 * m.barPad), 4, 2);
        CHECK(g.rows == 1);
        CHECK_FALSE(g.belowMinWidth);
        CHECK_FALSE(g.scrollVertical);
        REQUIRE(g.strips.size() == 4);
        for (std::size_t i = 0; i < g.strips.size(); ++i)
        {
            CHECK(g.strips[i].w >= m.stripMinWidth);
            CHECK(g.strips[i].right() <= g.output.x);
            if (i > 0)
                CHECK(g.strips[i].x >= g.strips[i - 1].right() + m.gap);
        }
        CHECK(g.output.right() == w - m.margin); // la salida pega con el margen derecho
        CHECK(g.output.w == outWidth(m, 2));
    }
}

TEST_CASE("ws075 grid: a window narrower than stripMinWidth x 5 uses two rows, 2+2, with the output in the second",
          "[ws075][grid]")
{
    const auto m = normal();
    const auto g = layoutRackGrid(m, 860, 760, 4, 2);
    CHECK(g.rows == 2);
    REQUIRE(g.strips.size() == 4);
    CHECK(g.strips[0].y == g.strips[1].y);
    CHECK(g.strips[2].y == g.strips[3].y);
    CHECK(g.strips[2].y > g.strips[0].bottom());
    CHECK(g.output.y == g.strips[2].y); // la salida va en la ultima fila
    CHECK(g.output.h == g.strips[2].h);
    CHECK(g.stripWidth >= m.stripMinWidth);
    for (const auto& s : g.strips)
    {
        CHECK(s.x >= m.margin);
        CHECK(s.right() <= 860 - m.margin);
    }
    CHECK(g.output.right() <= 860 - m.margin);
    CHECK_FALSE(g.scrollVertical);
    // Cada fila reparte el alto: 2 filas + 3 huecos verticales (arriba, en medio y abajo).
    CHECK(2 * g.rowHeight + 3 * m.gap <= 760);
    CHECK(g.clientHeight == g.rowHeight + windowChrome(m));
}

TEST_CASE("ws075 grid: no overlaps and nothing outside the width for any window and any number of channels",
          "[ws075][grid]")
{
    int checked = 0;
    for (const auto& m : {normal(), touch(), layoutFor(Density::Compact, TextScale::Normal)})
        for (int width = 600; width <= 2560; width += 97)
            for (int strips = 0; strips <= 16; ++strips)
                for (const int outputs : {1, 2, 5, 8, 12})
                {
                    INFO("ancho " << width << " tiras " << strips << " salidas " << outputs);
                    const auto g = layoutRackGrid(m, width, 760, strips, outputs);
                    REQUIRE(static_cast<int>(g.strips.size()) == strips);
                    for (std::size_t i = 0; i < g.strips.size(); ++i)
                    {
                        CHECK(g.strips[i].x >= 0);
                        CHECK(g.strips[i].right() <= width);
                        CHECK(g.strips[i].w >= 1);
                        CHECK_FALSE(overlap(g.strips[i], g.output));
                        for (std::size_t j = i + 1; j < g.strips.size(); ++j)
                            CHECK_FALSE(overlap(g.strips[i], g.strips[j]));
                    }
                    CHECK(g.output.right() <= width);
                    CHECK(g.output.x >= 0);
                    ++checked;
                }
    CHECK(checked > 1000);
}

TEST_CASE("ws075 grid: with many channels it adds rows before shrinking below the minimum width", "[ws075][grid]")
{
    const auto m = normal();
    const auto g = layoutRackGrid(m, 1366, 1400, 12, 2); // Pro: 12 canales
    CHECK(g.rows >= 2);
    CHECK(g.stripWidth >= m.stripMinWidth);
    CHECK_FALSE(g.belowMinWidth);
    CHECK_FALSE(g.scrollVertical); // con alto de sobra no hay scroll
    // Con poco alto, el scroll es vertical (nunca horizontal): las tiras siguen dentro del ancho.
    const auto tight = layoutRackGrid(m, 1366, 520, 12, 2);
    CHECK(tight.scrollVertical);
    CHECK(tight.rowHeight == minRowHeight(m));
    CHECK(tight.contentHeight > 520);
    for (const auto& s : tight.strips)
        CHECK(s.right() <= 1366);
}

TEST_CASE("ws075 grid: the effective client height is the row height plus the window chrome", "[ws075][grid]")
{
    const auto m = normal();
    const auto g = layoutRackGrid(m, 1366, 500, 4, 2);
    REQUIRE(g.rows == 1);
    CHECK(g.rowHeight == 500 - 2 * m.gap);
    CHECK(g.clientHeight == 500 - 2 * m.gap + windowChrome(m));
    // El Z de layoutStrip con ese Hc es lo que de verdad cabe en la tira: sc + F + Z = alto de fila.
    const int f = faderHeight(m, g.clientHeight);
    const int z = cardZoneHeight(m, g.clientHeight);
    CHECK(stripChrome(m) + f + z == g.rowHeight);
}

TEST_CASE("ws075 grid: the table of topes of annex C holds with the Hc of the table", "[ws075][grid]")
{
    // La tabla del ADR usa barras de 60 px; con ellas el alto de fila es Hc - wc. 1366x768: Hc 690, 4 llenas / 5
    // compactas.
    const auto m = normal();
    const auto zone = cardZoneHeight(m, 690);
    CHECK(cardCapacity(m, zone, CardForm::Full) == 4);
    CHECK(cardCapacity(m, zone, CardForm::Compact) == 5);
    const auto zone1080 = cardZoneHeight(m, 1002);
    CHECK(cardCapacity(m, zone1080, CardForm::Full) == 7); // WS-180 (b): módulo de 64 px (antes 8 de 56)
    CHECK(cardCapacity(m, zone1080, CardForm::Compact) == 10);

    // WS-091: las barras de la v2 miden 60 + 60 (antes 68 + 94). Con ellas la fila de 1366x768 es la de la tabla: las 4
    // llenas y 5 compactas caben y el mini-panel enseña 4 parametros (con las barras de la v1 eran 3 llenas en el Rack
    // real y 2 parametros).
    const auto g = layoutRackGrid(m, 1366, 690 - 60 - 60, 4, 2);
    const auto today = cardZoneHeight(m, g.clientHeight);
    CHECK(today == zone);
    CHECK(cardCapacity(m, today, CardForm::Full) == 4);
    CHECK(cardCapacity(m, today, CardForm::Compact) == 5);
    const std::vector<StripItem> items(2);
    for (const auto& [hc, expected] : {std::pair{690, 4}, std::pair{g.clientHeight, 4}})
    {
        StripLayoutInput in;
        in.clientHeight = hc;
        in.cardWidth = 291;
        in.items = items;
        in.openIndex = 0;
        in.profileParams = 8;
        CHECK(layoutStrip(m, in).panelParams == expected);
    }
}

TEST_CASE("ws075 grid: minimum row height is the strip chrome, the minimum fader and one compact card", "[ws075][grid]")
{
    for (const auto& m : {normal(), touch()})
        // WS-205: + el pie con la ruta de salida (una fila de `cardCompact` y su hueco)
        CHECK(minRowHeight(m) == stripChrome(m) + m.faderMin + m.cardCompact + stripFooterHeight(m, 1));
}
