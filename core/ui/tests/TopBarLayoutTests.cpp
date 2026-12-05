// WS-039 (c) CC2: reparto del ancho de la zona de titulo de la barra superior (marca, nombre del show, insignia SHOW).
// Logica pura, sin JUCE. Nombres de caso solo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/TopBarLayout.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp::ui;

namespace
{
TopBarTitleInputs inputs(int width, bool show)
{
    TopBarTitleInputs in;
    in.areaWidth = width;
    in.gap = 12;
    in.showMode = show;
    in.brandWidth = 96;
    in.nameWidth = 190;
    in.minNameWidth = 98;
    in.badgeFull = 170;
    in.badgeMedium = 84;
    in.badgeShort = 40;
    return in;
}

bool disjointWithGap(const Span& a, const Span& b, int gap)
{
    if (a.empty() || b.empty())
        return true;
    return a.right() + gap <= b.x || b.right() + gap <= a.x;
}

bool inside(const Span& s, int width)
{
    return s.empty() || (s.x >= 0 && s.right() <= width);
}
} // namespace

TEST_CASE("ws039c topbar: outside SHOW mode the brand is followed by the name and there is no badge",
          "[ws039c][topbar]")
{
    const auto layout = layoutTopBarTitle(inputs(500, false));
    CHECK(layout.brand == Span{0, 96});
    CHECK(layout.name == Span{108, 190});
    CHECK(layout.badge.empty());
}

TEST_CASE("ws039c topbar: with room for everything SHOW mode shows brand, name and the full badge", "[ws039c][topbar]")
{
    const auto layout = layoutTopBarTitle(inputs(600, true));
    CHECK(layout.badgeText == BadgeText::Full);
    CHECK(layout.badge == Span{600 - 170, 170}); // pegada al borde derecho
    CHECK(layout.brand == Span{0, 96});
    CHECK(layout.name.x == 108);
    CHECK(layout.name.width == 190);
    CHECK(disjointWithGap(layout.name, layout.badge, 12));
}

TEST_CASE("ws039c topbar: a tighter bar shortens the badge text before it drops the name", "[ws039c][topbar]")
{
    const auto layout = layoutTopBarTitle(inputs(330, true)); // marca + nombre minimo + insignia mediana
    CHECK(layout.badgeText == BadgeText::Medium);
    CHECK_FALSE(layout.name.empty());
    CHECK(layout.name.width >= 98);
    CHECK(disjointWithGap(layout.name, layout.badge, 12));
    CHECK(disjointWithGap(layout.brand, layout.name, 12));
}

TEST_CASE("ws039c topbar: without room for the name it disappears and the badge stays", "[ws039c][topbar]")
{
    const auto layout = layoutTopBarTitle(inputs(180, true));
    CHECK(layout.name.empty());
    CHECK_FALSE(layout.badge.empty());
    CHECK_FALSE(layout.brand.empty());
    CHECK(disjointWithGap(layout.brand, layout.badge, 12));
}

TEST_CASE("ws039c topbar: a very narrow bar drops the brand and keeps the badge", "[ws039c][topbar]")
{
    const auto layout = layoutTopBarTitle(inputs(110, true));
    CHECK(layout.brand.empty());
    CHECK(layout.name.empty());
    CHECK(layout.badgeText == BadgeText::Medium); // 84 cabe en 110
    CHECK(layout.badge == Span{110 - 84, 84});

    const auto tiny = layoutTopBarTitle(inputs(60, true));
    CHECK(tiny.badgeText == BadgeText::Short);
    CHECK(tiny.badge == Span{60 - 40, 40});
}

TEST_CASE("ws039c topbar: an area smaller than the short badge clamps inside it", "[ws039c][topbar]")
{
    const auto layout = layoutTopBarTitle(inputs(25, true));
    CHECK(layout.badge.width <= 25);
    CHECK(inside(layout.badge, 25));
    CHECK(layout.badge.right() == 25);

    const auto none = layoutTopBarTitle(inputs(0, true));
    CHECK(inside(none.badge, 0));
    CHECK(inside(none.brand, 0));
}

TEST_CASE("ws039c topbar: the badge is never hidden and nothing overlaps at any width", "[ws039c][topbar]")
{
    for (int gap : {4, 8, 12})
        for (int width = 1; width <= 900; width += 3)
        {
            auto in = inputs(width, true);
            in.gap = gap;
            const auto layout = layoutTopBarTitle(in);
            INFO("width=" << width << " gap=" << gap);
            CHECK_FALSE(layout.badge.empty());
            CHECK(inside(layout.brand, width));
            CHECK(inside(layout.name, width));
            CHECK(inside(layout.badge, width));
            CHECK(disjointWithGap(layout.brand, layout.name, gap));
            CHECK(disjointWithGap(layout.name, layout.badge, gap));
            CHECK(disjointWithGap(layout.brand, layout.badge, gap));
            // Si hay nombre, es legible: nunca por debajo del minimo.
            CHECK((layout.name.empty() || layout.name.width >= in.minNameWidth));
        }
}

TEST_CASE("ws039c topbar: outside SHOW mode nothing overlaps either", "[ws039c][topbar]")
{
    for (int width = 0; width <= 600; width += 5)
    {
        const auto in = inputs(width, false);
        const auto layout = layoutTopBarTitle(in);
        INFO("width=" << width);
        CHECK(inside(layout.brand, width));
        CHECK(inside(layout.name, width));
        CHECK(disjointWithGap(layout.brand, layout.name, in.gap));
        CHECK(layout.badge.empty());
    }
}
