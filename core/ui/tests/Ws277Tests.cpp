// WS-277 (a): lógica pura de los gestos del fader grande (zona de agarre, paso de la rueda y salvaguarda del
// desplazamiento), sin JUCE y con el tiempo como dato. Nombres de TEST_CASE sólo ASCII; etiqueta [ws277].

#include "backlinedsp/ui/rack/FaderGestureLogic.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <utility>

using namespace backlinedsp::ui::fader;
using Catch::Approx;

TEST_CASE("ws277 grip: the zone is the thumb grown to ctl and the offset keeps the value", "[ws277][logic]")
{
    // Normal: ctl 44, mando de 33. Táctil: ctl 56, mando de 42.
    for (const auto& [ctl, thumb] : {std::pair{44.0f, 33.0f}, std::pair{56.0f, 42.0f}})
    {
        const float centre = 200.0f;
        CHECK(gripExtent(thumb, ctl) >= ctl);
        CHECK(gripExtent(80.0f, ctl) == 80.0f); // un mando mayor que ctl no se encoge
        const float half = gripExtent(thumb, ctl) * 0.5f;
        CHECK(gripAt(centre, centre, thumb, ctl).inZone);
        CHECK(gripAt(centre + half, centre, thumb, ctl).inZone);
        CHECK(gripAt(centre - half, centre, thumb, ctl).inZone);
        CHECK_FALSE(gripAt(centre + half + 0.5f, centre, thumb, ctl).inZone);
        CHECK_FALSE(gripAt(centre - half - 0.5f, centre, thumb, ctl).inZone);
        // Más allá del mando visible pero dentro de ctl: agarra (la ampliación es invisible).
        CHECK(gripAt(centre + thumb * 0.5f + 1.0f, centre, thumb, ctl).inZone);
        // El desplazamiento devuelve el valor de partida: pos − offset = centro del mando.
        for (const float pos : {centre - 7.0f, centre, centre + 9.5f})
        {
            const auto g = gripAt(pos, centre, thumb, ctl);
            REQUIRE(g.inZone);
            CHECK(pos - g.offset == Approx(centre));
        }
    }
}

TEST_CASE("ws277 wheel step: one notch is 1 dB, shift 0.1 dB, reversed flips, inertia is ignored", "[ws277][logic]")
{
    float acc = 0.0f;
    WheelInput in;
    in.deltaY = 0.2f; // la magnitud de la muesca no importa, sólo el sentido
    CHECK(wheelStepDb(in, acc) == Approx(1.0f));
    in.deltaY = -1.0f;
    CHECK(wheelStepDb(in, acc) == Approx(-1.0f));
    in.shift = true;
    in.deltaY = 0.2f;
    CHECK(wheelStepDb(in, acc) == Approx(0.1f));
    in.shift = false;
    in.isReversed = true;
    CHECK(wheelStepDb(in, acc) == Approx(-1.0f));
    in.isReversed = false;
    in.isInertial = true;
    CHECK(wheelStepDb(in, acc) == 0.0f);
    in.isInertial = false;
    in.deltaY = 0.0f;
    CHECK(wheelStepDb(in, acc) == 0.0f);
    CHECK(acc == 0.0f);
}

TEST_CASE("ws277 wheel step: the smooth wheel accumulates 12 dB per unit in whole tenths", "[ws277][logic]")
{
    float acc = 0.0f;
    WheelInput in;
    in.isSmooth = true;
    in.deltaY = 0.05f;
    float total = 0.0f;
    for (int i = 0; i < 4; ++i)
        total += wheelStepDb(in, acc);
    CHECK(total == Approx(2.4f).margin(0.001));
    // Un gesto minúsculo no se pierde: se acumula hasta una décima.
    acc = 0.0f;
    in.deltaY = 0.004f;                                        // 0,048 dB
    CHECK(wheelStepDb(in, acc) == 0.0f);                       // 0,048 dB: aún no
    CHECK(wheelStepDb(in, acc) == 0.0f);                       // 0,096 dB: aún no
    CHECK(wheelStepDb(in, acc) == Approx(0.1f).margin(0.001)); // 0,144 dB: una décima, y queda 0,044
    CHECK(acc == Approx(0.044f).margin(0.001));
    // La inercia ni mueve ni toca el acumulador.
    const float before = acc;
    in.isInertial = true;
    in.deltaY = 0.5f;
    CHECK(wheelStepDb(in, acc) == 0.0f);
    CHECK(acc == before);
}

TEST_CASE("ws277 wheel gate: the wheel goes to the fader only after 250 ms inside and 400 ms of quiet or its own event",
          "[ws277][logic]")
{
    WheelGate g;
    g.hoverSinceMs = 1000;
    g.nowMs = 1249;
    CHECK_FALSE(wheelGoesToControl(g)); // 249 ms dentro
    g.nowMs = 1250;
    CHECK(wheelGoesToControl(g)); // sin evento anterior
    g.hasPrevious = true;
    g.previousMs = 1230; // ajeno y reciente: es un desplazamiento en curso
    CHECK_FALSE(wheelGoesToControl(g));
    g.previousMs = 1250 - 399;
    CHECK_FALSE(wheelGoesToControl(g));
    g.previousMs = 1250 - 400;
    CHECK(wheelGoesToControl(g));
    g.previousMs = 1249;
    g.previousWasOwn = true; // el anterior fue suyo: sigue mandando aunque sea inmediato
    CHECK(wheelGoesToControl(g));
    g.nowMs = 1100; // pero sin los 250 ms dentro, nunca
    CHECK_FALSE(wheelGoesToControl(g));

    CHECK_FALSE(wheelGestureEnded(1299, 1000));
    CHECK(wheelGestureEnded(1300, 1000));
}

TEST_CASE("ws277 grip owner: only the pointer that opened the grip can touch it", "[ws277][logic]")
{
    CHECK(pointerOwnsGesture(false, 0, 0, 1, 3)); // sin agarre, cualquiera
    CHECK(pointerOwnsGesture(true, 0, 2, 0, 2));  // el dueño
    CHECK_FALSE(pointerOwnsGesture(true, 0, 2, 0, 0));
    CHECK_FALSE(pointerOwnsGesture(true, 0, 0, 0, 1));
    // El ratón (tipo 0) y el primer dedo (tipo 1) comparten el índice 0: el tipo los distingue.
    CHECK_FALSE(pointerOwnsGesture(true, 0, 0, 1, 0));
    CHECK_FALSE(pointerOwnsGesture(true, 1, 0, 0, 0));
    CHECK(pointerOwnsGesture(true, 1, 0, 1, 0));
}

TEST_CASE("ws277 wheel step: the smooth quantum of a coarser control keeps slow gestures", "[ws277][logic]")
{
    // La barra de la escucha cuantiza a 0,5 dB: con décimas, un gesto lento se perdería al cuantizar; con 0,5 se
    // acumula.
    float acc = 0.0f;
    WheelInput in;
    in.isSmooth = true;
    in.deltaY = 0.004f; // 0,048 dB
    float total = 0.0f;
    for (int i = 0; i < 20; ++i)
        total += wheelStepDb(in, acc, kWheelNotchDb, kWheelFineDb, 0.5f);
    CHECK(total == Approx(0.5f)); // 0,96 dB acumulados: un solo paso completo de 0,5
    CHECK(acc == Approx(0.46f).margin(0.001));
    in.deltaY = -0.1f; // −1,2 dB
    CHECK(wheelStepDb(in, acc, kWheelNotchDb, kWheelFineDb, 0.5f) == Approx(-0.5f));
}
