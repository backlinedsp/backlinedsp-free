// WS-209 (b): lógica pura de la columna derecha del canal en la pantalla de plugin: anchos de las columnas laterales
// (`panelSideWidths`) y colocación de la columna (`planPanelChannelColumn`): medidores de `meterWidth / 2`, fader con
// el resto, «M» a todo el ancho útil y (WS-214) sin medidor de entrada cuando éste vive en su franja. Sin JUCE. Nombres
// de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/PanelSideLogic.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp::ui;

namespace
{
bool inside(const PanelRect& r, int w, int h)
{
    return r.x >= 0 && r.y >= 0 && r.right() <= w && r.bottom() <= h;
}
bool disjoint(const PanelRect& a, const PanelRect& b)
{
    return a.right() <= b.x || b.right() <= a.x || a.bottom() <= b.y || b.bottom() <= a.y;
}
} // namespace

TEST_CASE("ws209b logic: the side widths follow the ctl and gap of each density", "[ws209][ws209b][logic]")
{
    const auto normal = panelSideWidths(44, 8);
    CHECK(normal.expanded == 220);
    CHECK(normal.rail == 52);
    CHECK(normal.right == 96);
    CHECK(normal.gap == 8);
    const auto touch = panelSideWidths(56, 12);
    CHECK(touch.expanded == 280);
    CHECK(touch.rail == 64);
    CHECK(touch.right == 124);
    CHECK(touch.gap == 12);
}

TEST_CASE("ws209b logic: the channel column plan has meters of meterWidth/2, a fader and a full width mute",
          "[ws209][ws209b][logic]")
{
    struct Case
    {
        int ctl, gap, meter, faderMin, valueLine;
    };
    for (const auto& c : {Case{44, 8, 24, 2 * 44 + 16, 24}, Case{56, 12, 28, 2 * 56 + 24, 28}})
    {
        const auto w = panelSideWidths(c.ctl, c.gap).right;
        for (const int h : {400, 520, 640, 780, 1000})
        {
            INFO("ctl " << c.ctl << " alto " << h);
            const auto p = planPanelChannelColumn(w, h, c.ctl, c.gap, c.meter, c.faderMin, c.valueLine, false);
            CHECK(p.meterIn.w == c.meter / 2);
            CHECK(p.meterOut.w == c.meter / 2);
            CHECK(p.fader.w >= c.ctl);
            CHECK(p.mute.h == c.ctl);
            CHECK(p.mute.w >= c.ctl);
            // medidores y fader comparten banda; nada se pisa ni se sale de la columna
            CHECK(p.meterIn.y == p.fader.y);
            CHECK(p.meterIn.h == p.fader.h);
            CHECK(p.meterOut.h == p.fader.h);
            for (const auto* r : {&p.meterIn, &p.fader, &p.meterOut, &p.mute})
                CHECK(inside(*r, w, h));
            CHECK(disjoint(p.meterIn, p.fader));
            CHECK(disjoint(p.fader, p.meterOut));
            CHECK(disjoint(p.meterIn, p.meterOut));
            CHECK(disjoint(p.zone, p.mute));
            CHECK(p.mute.bottom() <= h);
            // el alto del cuerpo basta para el fader mínimo desde 640 px (1366 x 768 y mayores)
            if (h >= 640)
                CHECK(p.fits);
        }
    }
}

TEST_CASE("ws209b logic: without the input meter (WS-214) the fader takes its place and nothing else moves",
          "[ws209][ws209b][logic]")
{
    const int ctl = 44, gap = 8, h = 640, mw = 12;
    const auto with = planPanelChannelColumn(96, h, ctl, gap, 24, 2 * ctl + 2 * gap, 24, false, true);
    const auto without = planPanelChannelColumn(68, h, ctl, gap, 24, 2 * ctl + 2 * gap, 24, false, false);
    CHECK(without.meterIn.empty()); // la columna no coloca el medidor de entrada: vive en la franja
    CHECK(without.fader.x == kPanelColumnInset);
    CHECK(without.fader.w == ctl); // un objetivo táctil de ancho
    CHECK(without.meterOut.x == without.fader.right() + kPanelColumnMeterGap);
    CHECK(without.meterOut.w == mw);
    CHECK(without.meterOut.right() + kPanelColumnInset == 68);
    CHECK(without.zone.h == with.zone.h);
    CHECK(without.mute.h == with.mute.h);
    CHECK(disjoint(without.fader, without.meterOut));
}

TEST_CASE("ws209b logic: a column too short to hold the fader says it does not fit and never goes negative",
          "[ws209][ws209b][logic]")
{
    for (const int h : {0, 20, 60, 120, 150})
    {
        const auto p = planPanelChannelColumn(96, h, 44, 8, 24, 104, 24, false);
        INFO("alto " << h);
        CHECK_FALSE(p.fits);
        CHECK(p.zone.h >= 0);
        CHECK(p.fader.h >= 0);
        CHECK(p.mute.h == 44);
    }
}
