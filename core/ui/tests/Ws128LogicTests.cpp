// WS-128: lógica pura de rectángulos para que ninguna capa quede debajo de un editor nativo: apartar un aviso del hueco
// y decidir qué flotantes oculta o restaura una capa que cubre. Sin JUCE ni ventanas. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/LayerAvoidLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace backlinedsp::ui;

namespace
{
bool has(const std::vector<std::uint32_t>& v, std::uint32_t id)
{
    return std::find(v.begin(), v.end(), id) != v.end();
}
} // namespace

TEST_CASE("ws128 logic: rectangles overlap only when they share area", "[ws128][logic]")
{
    const IRect a{0, 0, 100, 100};
    CHECK(rectsOverlap(a, {50, 50, 100, 100}));
    CHECK(rectsOverlap(a, {10, 10, 5, 5}));         // contenido
    CHECK_FALSE(rectsOverlap(a, {100, 0, 50, 50})); // se tocan por el borde
    CHECK_FALSE(rectsOverlap(a, {0, 100, 50, 50}));
    CHECK_FALSE(rectsOverlap(a, {200, 200, 10, 10}));
    CHECK_FALSE(rectsOverlap(a, {10, 10, 0, 20})); // vacío
    CHECK_FALSE(rectsOverlap({}, a));
    CHECK(rectsOverlap({-20, -20, 30, 30}, a)); // negativas
}

TEST_CASE("ws128 logic: keepOutOf lifts a box above the forbidden area and leaves the others alone", "[ws128][logic]")
{
    const IRect gap{16, 300, 1300, 400};
    const IRect low{400, 660, 480, 60}; // abajo, dentro del hueco
    const auto moved = keepOutOf(low, gap, 8, 0);
    CHECK(moved.x == low.x);
    CHECK(moved.w == low.w);
    CHECK(moved.h == low.h);
    CHECK(moved.y + moved.h + 8 <= gap.y); // queda por encima con su margen
    CHECK_FALSE(rectsOverlap(moved, gap));
    // Fuera del hueco: igual
    const IRect high{400, 100, 480, 60};
    CHECK(keepOutOf(high, gap, 8, 0).y == high.y);
    // Sin sitio arriba: se queda en minY
    const auto tight = keepOutOf({400, 20, 480, 60}, {0, 40, 1300, 400}, 8, 0);
    CHECK(tight.y == 0);
    // Idempotente
    CHECK(keepOutOf(moved, gap, 8, 0).y == moved.y);
}

TEST_CASE("ws128 logic: a covering layer hides the floating windows it overlaps and no others", "[ws128][logic]")
{
    const IRect layer{200, 100, 600, 400};
    const std::vector<FloatWindow> visible{{1, {250, 150, 300, 200}},  // dentro
                                           {2, {700, 450, 400, 300}},  // medio dentro
                                           {3, {2000, 100, 300, 200}}, // lejos
                                           {4, {800, 100, 100, 100}}}; // toca el borde derecho (x = 800)
    const auto plan = planFloatCover(layer, visible, {});
    CHECK(has(plan.hide, 1));
    CHECK(has(plan.hide, 2));
    CHECK_FALSE(has(plan.hide, 3));
    CHECK_FALSE(has(plan.hide, 4));
    CHECK(plan.show.empty());
}

TEST_CASE("ws128 logic: closing the layer restores everything it hid", "[ws128][logic]")
{
    const std::vector<FloatWindow> hidden{{1, {250, 150, 300, 200}}, {2, {700, 450, 400, 300}}};
    const auto plan = planFloatCover(std::nullopt, {}, hidden);
    CHECK(plan.hide.empty());
    CHECK(has(plan.show, 1));
    CHECK(has(plan.show, 2));
    // Sin capa y sin nada oculto: no hay nada que hacer
    const auto none = planFloatCover(std::nullopt, {{5, {0, 0, 10, 10}}}, {});
    CHECK(none.hide.empty());
    CHECK(none.show.empty());
}

TEST_CASE("ws128 logic: a window that no longer overlaps the new layer comes back, one that still does stays hidden",
          "[ws128][logic]")
{
    const std::vector<FloatWindow> hidden{{1, {250, 150, 300, 200}}, {2, {1500, 800, 300, 200}}};
    const auto plan = planFloatCover(IRect{200, 100, 600, 400}, {}, hidden);
    CHECK_FALSE(has(plan.show, 1)); // sigue bajo la capa
    CHECK(has(plan.show, 2));       // la capa cambió de sitio y ya no la solapa
    CHECK(plan.hide.empty());
    // Sin repetidos: una ventana oculta no vuelve a ocultarse
    const auto again = planFloatCover(IRect{200, 100, 600, 400}, {}, hidden);
    CHECK(again.hide.empty());
}
