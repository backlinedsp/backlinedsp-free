// WS-096: los interruptores se detectan por el flag `boolean` o por dos valores (`steps` = número de valores del
// plugin, 2 = interruptor), se excluyen del relleno estricto del mini-panel y la tolerancia discreta es media distancia
// entre valores contiguos. Sin JUCE ni red. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/KeyParamsLogic.h"
#include "backlinedsp/ui/rack/PluginDetail.h"
#include "backlinedsp/ui/rack/PluginScreenState.h"
#include "backlinedsp/ui/rack/SnapshotDiffLogic.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp::ui;
using Catch::Approx;

namespace
{
ParamView param(std::uint32_t id, const char* name, int steps = 0, bool boolean = false, bool discrete = false)
{
    ParamView p;
    p.id = backlinedsp::ParamId{id};
    p.name = name;
    p.steps = steps;
    p.boolean = boolean;
    p.discrete = discrete;
    return p;
}
} // namespace

TEST_CASE("ws096 logic: interruptor por flag boolean o por dos valores, lista con flag discrete no lo es",
          "[ws096][keyparams]")
{
    CHECK(paramIsBoolean(param(1, "A", 2)));                    // dos valores sin flags
    CHECK(paramIsBoolean(param(1, "A", 2, true, true)));        // el motor manda boolean + discrete
    CHECK(paramIsBoolean(param(1, "A", 0, true)));              // sólo el flag
    CHECK_FALSE(paramIsBoolean(param(1, "A", 2, false, true))); // dos opciones de una lista
    CHECK_FALSE(paramIsBoolean(param(1, "A", 3)));
    CHECK_FALSE(paramIsBoolean(param(1, "A", 1))); // un solo valor ya no es interruptor
    CHECK_FALSE(paramIsBoolean(param(1, "A", 0)));
    CHECK(paramIsDiscrete(param(1, "A", 3)));
    CHECK(paramIsDiscrete(param(1, "A", 0, false, true)));
    CHECK_FALSE(paramIsDiscrete(param(1, "A", 0)));
}

TEST_CASE("ws096 logic: el relleno estricto del mini-panel salta los interruptores", "[ws096][keyparams]")
{
    // Interruptores primero (por dos valores y por flag), después cinco continuos: el mini-panel toma continuos.
    const std::vector<ParamView> params = {param(1, "Activo", 2), param(2, "Enabled", 2, true, true),
                                           param(3, "Tono"),      param(4, "Color"),
                                           param(5, "Cuerpo"),    param(6, "Aire"),
                                           param(7, "Brillo")};
    const auto ids = chooseKeyParams(params);
    REQUIRE(ids.size() == 4);
    CHECK(ids[0].value == 3);
    CHECK(ids[1].value == 4);
    CHECK(ids[2].value == 5);
    CHECK(ids[3].value == 6);

    // Una lista de dos opciones (`discrete` sin `boolean`) sí cuenta como parámetro útil.
    const std::vector<ParamView> mixed = {param(1, "Modo", 2, false, true), param(2, "A"), param(3, "B"),
                                          param(4, "C")};
    CHECK(chooseKeyParams(mixed).front().value == 1);

    // Con menos de dos candidatos no booleanos, el mínimo de dos admite interruptores.
    const std::vector<ParamView> few = {param(1, "Activo", 2), param(2, "Otro", 2), param(3, "Solo")};
    const auto minimal = chooseKeyParams(few);
    REQUIRE(minimal.size() == 2);
    CHECK(minimal[0].value == 3);
    CHECK(minimal[1].value == 1);
}

TEST_CASE("ws096 logic: tolerancia discreta con 2, 3 y 10 valores y rejilla de los controles", "[ws096][snapshot]")
{
    CHECK(paramTolerance(0) == kDiffParamToleranceFraction);
    CHECK(paramTolerance(2) == Approx(0.5f));  // valores 0 y 1
    CHECK(paramTolerance(3) == Approx(0.25f)); // 0, 0,5 y 1
    CHECK(paramTolerance(10) == Approx(0.5f / 9.0f));

    ParamView toggle = param(1, "T", 2, true, true);
    CHECK(paramIntervals(toggle) == 1);
    CHECK(snapParamValue(toggle, 0.4f) == Approx(0.0f));
    CHECK(snapParamValue(toggle, 0.6f) == Approx(1.0f));
    ParamView three = param(2, "M", 3);
    CHECK(snapParamValue(three, 0.4f) == Approx(0.5f));
    three.value = 0.0f;
    CHECK(stepParamValue(three, 1, false) == Approx(0.5f));
}
