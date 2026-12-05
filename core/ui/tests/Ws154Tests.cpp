// WS-154: lógica pura de la burbuja de ayuda (dónde se coloca respecto al control, sin salirse de la ventana ni
// quedar debajo del hueco de un editor acoplado) y el hueco del botón «?» en la franja de modos. Sin JUCE, sin
// ventanas. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/BarsLogic.h"
#include "backlinedsp/ui/rack/HelpLogic.h"
#include "backlinedsp/ui/rack/LayerAvoidLogic.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
const IRect kWindow{0, 0, 1366, 768};

bool inside(const IRect& r, const IRect& bounds)
{
    return r.x >= bounds.x && r.y >= bounds.y && r.right() <= bounds.right() && r.bottom() <= bounds.bottom();
}
} // namespace

TEST_CASE("ws154 placement: goes below the control when there is room", "[ws154][placement]")
{
    const IRect anchor{100, 100, 80, 44};
    const auto box = placeHelpBubble(anchor, 200, 60, kWindow, {}, 6);
    CHECK(box.y == anchor.bottom() + 6);
    CHECK(box.x == anchor.x);
    CHECK(box.w == 200);
    CHECK(box.h == 60);
    CHECK(!rectsOverlap(box, anchor));
}

TEST_CASE("ws154 placement: goes above when there is no room below", "[ws154][placement]")
{
    const IRect anchor{100, 700, 80, 44};
    const auto box = placeHelpBubble(anchor, 200, 60, kWindow, {}, 6);
    CHECK(box.bottom() + 6 == anchor.y);
    CHECK(inside(box, kWindow));
}

TEST_CASE("ws154 placement: stays inside the window at the right edge", "[ws154][placement]")
{
    const IRect anchor{1300, 100, 60, 44};
    const auto box = placeHelpBubble(anchor, 300, 60, kWindow, {}, 6);
    CHECK(inside(box, kWindow));
    CHECK(!rectsOverlap(box, anchor));
}

TEST_CASE("ws154 placement: never covers the docked editor gap", "[ws154][placement]")
{
    // El editor ocupa todo lo que hay debajo del control: la burbuja sube.
    const IRect anchor{100, 200, 80, 44};
    const IRect gap{0, 250, 1366, 518};
    const auto box = placeHelpBubble(anchor, 220, 70, kWindow, {gap}, 6);
    CHECK(!rectsOverlap(box, gap));
    CHECK(!rectsOverlap(box, anchor));
    CHECK(inside(box, kWindow));

    // Un control dentro del propio hueco no existe (el editor lo taparía), pero si el hueco está al lado, también se
    // aparta.
    const IRect beside{0, 0, 90, 768};
    const auto box2 = placeHelpBubble({95, 300, 80, 44}, 220, 70, kWindow, {beside}, 6);
    CHECK(!rectsOverlap(box2, beside));
    CHECK(inside(box2, kWindow));
}

TEST_CASE("ws154 placement: a control just above the gap puts the bubble above it", "[ws154][placement]")
{
    // Fila de herramientas de la pantalla de plugin: el hueco del editor empieza justo debajo.
    const IRect anchor{600, 130, 80, 44};
    const IRect gap{0, 190, 1366, 578};
    const auto box = placeHelpBubble(anchor, 260, 70, kWindow, {gap}, 6);
    CHECK(box.bottom() + 6 == anchor.y);
    CHECK(!rectsOverlap(box, gap));
    CHECK(!rectsOverlap(box, anchor));
}

TEST_CASE("ws154 placement: with no room anywhere it stays inside the window", "[ws154][placement]")
{
    // Control pegado al borde superior con el hueco justo debajo y una burbuja más alta que lo que queda: no hay sitio
    // libre; al menos nunca se sale de la ventana.
    const IRect anchor{600, 0, 80, 44};
    const IRect gap{0, 44, 1366, 724};
    const auto box = placeHelpBubble(anchor, 260, 70, kWindow, {gap}, 6);
    CHECK(inside(box, kWindow));
}

TEST_CASE("ws154 placement: avoids several obstacles at once", "[ws154][placement]")
{
    // El hueco del editor debajo y la franja del modo ayuda arriba: la burbuja va a un lado.
    const IRect anchor{600, 300, 80, 44};
    const IRect gap{0, 350, 1366, 418};
    const IRect banner{300, 240, 700, 50};
    const auto box = placeHelpBubble(anchor, 260, 70, kWindow, {gap, banner}, 6);
    CHECK(!rectsOverlap(box, gap));
    CHECK(!rectsOverlap(box, banner));
    CHECK(!rectsOverlap(box, anchor));
    CHECK(inside(box, kWindow));
}

TEST_CASE("ws154 mode bar plan: the help button sits at the right edge and fits", "[ws154][bars]")
{
    ModeBarMeasure m;
    m.width = 1100;
    m.gap = 8;
    m.ctl = 44;
    for (auto& w : m.modeLabelled)
        w = 110;
    m.helpW = 44;
    m.libraryW = 44;
    const auto plan = planModeBar(m);
    CHECK(plan.help.width == 44);
    CHECK(plan.help.right() == m.width);
    CHECK(plan.settings.right() + m.gap == plan.help.x);
    CHECK(plan.fits);

    ModeBarMeasure none = m;
    none.helpW = 0;
    const auto without = planModeBar(none);
    CHECK(without.help.empty());
    CHECK(without.settings.right() == none.width);
}
