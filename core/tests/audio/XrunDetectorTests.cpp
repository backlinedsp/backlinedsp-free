// WS-010: detección de xruns con tiempos sintéticos. Misma definición que WS-003: overrun = callback > periodo;
// hueco = más de 2 periodos entre inicios de callback (entre 1,5 y 2 periodos es jitter, no xrun).

#include "audio/XrunDetector.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstdint>

using namespace backlinedsp::audio_detail;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr std::int64_t kMs = 1'000'000;
constexpr std::int64_t kPeriod480 = 10 * kMs; // 480 muestras a 48 kHz
} // namespace

TEST_CASE("audio: cadencia regular sin xruns y carga suavizada", "[audio][xruns]")
{
    XrunDetector detector;
    detector.prepare(48000.0);
    for (int i = 0; i < 1000; ++i)
    {
        const std::int64_t start = i * kPeriod480;
        const auto flags = detector.record(start, start + 2 * kMs, 480);
        CHECK_FALSE(flags.overrun);
        CHECK_FALSE(flags.gap);
    }
    const auto s = detector.snapshot();
    CHECK(s.callbacks == 1000);
    CHECK(s.samples == 480'000);
    CHECK(s.overruns == 0);
    CHECK(s.gaps == 0);
    CHECK(s.maxGapNs == kPeriod480);
    CHECK(s.maxCallbackNs == 2 * kMs);
    CHECK_THAT(s.cpuLoad, WithinAbs(0.2, 0.01)); // 2 ms de 10 ms tras 10 s
}

TEST_CASE("audio: overrun cuando el callback tarda mas que su periodo", "[audio][xruns]")
{
    XrunDetector detector;
    detector.prepare(48000.0);
    CHECK_FALSE(detector.record(0, 10 * kMs, 480).overrun); // igual al periodo: no es overrun
    CHECK(detector.record(10 * kMs, 21 * kMs, 480).overrun);
    // Con 64 muestras el periodo es 1,333 ms: 1,4 ms ya es overrun.
    CHECK(detector.record(21 * kMs, 21 * kMs + 1'400'000, 64).overrun);
    CHECK(detector.snapshot().overruns == 2);
}

TEST_CASE("audio: hueco solo por encima de 2 periodos", "[audio][xruns]")
{
    XrunDetector detector;
    detector.prepare(48000.0);
    CHECK_FALSE(detector.record(0, kMs, 480).gap);               // primero: sin anterior
    CHECK_FALSE(detector.record(15 * kMs, 16 * kMs, 480).gap);   // 1,5 periodos: jitter
    CHECK_FALSE(detector.record(35 * kMs, 36 * kMs, 480).gap);   // exactamente 2 periodos
    const auto flags = detector.record(60 * kMs, 61 * kMs, 480); // 2,5 periodos: buffer perdido
    CHECK(flags.gap);
    CHECK(flags.gapNs == 25 * kMs);
    CHECK(detector.snapshot().gaps == 1);
    CHECK(detector.snapshot().maxGapNs == 25 * kMs);
}

TEST_CASE("audio: restart() olvida el callback anterior y resetCounters() conserva la cadencia", "[audio][xruns]")
{
    XrunDetector detector;
    detector.prepare(48000.0);
    detector.record(0, kMs, 480);
    detector.record(10 * kMs, 30 * kMs, 480); // overrun
    detector.restart();                       // el stream se paró y se rearranca
    CHECK_FALSE(detector.record(5000 * kMs, 5001 * kMs, 480).gap);
    CHECK(detector.snapshot().gaps == 0);
    CHECK(detector.snapshot().overruns == 1);

    detector.resetCounters();
    const auto s = detector.snapshot();
    CHECK(s.overruns == 0);
    CHECK(s.gaps == 0);
    CHECK(s.maxCallbackNs == 0);
    CHECK(s.callbacks == 3);
    CHECK(s.samples == 3 * 480);
}

// --- WS-153: clasificación de los cortes (gracia, rearme, deduplicación e interrupción) ---------------------------

namespace
{
constexpr std::int64_t kSecond = 1'000 * kMs;

/// Avanza la cadencia normal de 10 ms (480 a 48 kHz) desde `from` durante `count` callbacks de 1 ms.
std::int64_t steady(XrunDetector& d, std::int64_t from, int count)
{
    std::int64_t t = from;
    for (int i = 0; i < count; ++i)
    {
        t += kPeriod480;
        d.record(t, t + kMs, 480);
    }
    return t;
}
} // namespace

TEST_CASE("ws153 xruns: inside the startup grace a gap or an overrun counts as startup, not as a cut",
          "[audio][xruns][ws153]")
{
    XrunDetector d;
    d.prepare(48000.0);
    d.record(0, kMs, 480); // primer callback: arma la gracia hasta t = 2 s
    // Hueco de 30 ms (3 periodos) y un callback de 12 ms, los dos dentro de la gracia.
    auto flags = d.record(30 * kMs, 31 * kMs, 480);
    CHECK(flags.gap);
    CHECK(flags.gapClass == XrunClass::Startup);
    CHECK(flags.sinceStreamStartNs == 30 * kMs);
    CHECK(flags.periodNs == kPeriod480);
    flags = d.record(40 * kMs, 52 * kMs, 480);
    CHECK(flags.overrun);
    CHECK(flags.overrunClass == XrunClass::Startup);
    auto s = d.snapshot();
    CHECK(s.startupXruns == 2);
    CHECK(s.overloads == 0);
    CHECK(s.lateCallbacks == 0);
    // En bruto siguen contando como siempre.
    CHECK(s.gaps == 1);
    CHECK(s.overruns == 1);

    // Pasada la gracia, lo mismo ya es una llamada tardía y una sobrecarga.
    auto t = steady(d, 52 * kMs, 200); // hasta t = 2,052 s
    REQUIRE(t > 2 * kSecond);
    flags = d.record(t + 30 * kMs, t + 31 * kMs, 480);
    CHECK(flags.gapClass == XrunClass::Late);
    t += 30 * kMs;
    flags = d.record(t + kPeriod480, t + kPeriod480 + 12 * kMs, 480);
    CHECK(flags.overrunClass == XrunClass::Overload);
    s = d.snapshot();
    CHECK(s.lateCallbacks == 1);
    CHECK(s.overloads == 1);
    CHECK(s.startupXruns == 2);
}

TEST_CASE("ws153 xruns: every restart of the stream rearms the startup grace", "[audio][xruns][ws153]")
{
    XrunDetector d;
    d.prepare(48000.0);
    d.record(0, kMs, 480);
    auto t = steady(d, 0, 300); // 3 s: gracia vencida
    CHECK(d.record(t + 30 * kMs, t + 31 * kMs, 480).gapClass == XrunClass::Late);
    t += 30 * kMs;

    // Rearranque (setRenderer al conectar el grafo): el primer callback no compara y rearma la gracia.
    d.restart();
    const auto restartAt = t + 500 * kMs;
    auto flags = d.record(restartAt, restartAt + kMs, 480);
    CHECK_FALSE(flags.gap);
    CHECK(flags.sinceStreamStartNs == 0);
    flags = d.record(restartAt + 40 * kMs, restartAt + 41 * kMs, 480);
    CHECK(flags.gapClass == XrunClass::Startup);
    CHECK(flags.sinceStreamStartNs == 40 * kMs);
    const auto s = d.snapshot();
    CHECK(s.lateCallbacks == 1);
    CHECK(s.startupXruns == 1);
}

TEST_CASE("ws153 xruns: the gap after an overload is its consequence unless the system also waited",
          "[audio][xruns][ws153]")
{
    XrunDetector d;
    d.prepare(48000.0);
    d.record(0, kMs, 480);
    auto t = steady(d, 0, 250); // fuera de la gracia
    // Callback de 25 ms (sobrecarga); el siguiente empieza en cuanto acaba: hueco de 26 ms = consecuencia.
    auto flags = d.record(t + kPeriod480, t + kPeriod480 + 25 * kMs, 480);
    CHECK(flags.overrunClass == XrunClass::Overload);
    t += kPeriod480;
    flags = d.record(t + 26 * kMs, t + 27 * kMs, 480);
    CHECK(flags.gap);                         // en bruto sí es un hueco
    CHECK(flags.gapClass == XrunClass::None); // pero no suma: ya contó la sobrecarga
    t += 26 * kMs;
    // Otra sobrecarga de 15 ms y después el sistema tarda 40 ms más: 55 - 15 = 40 > 2 periodos -> también tardía.
    flags = d.record(t + kPeriod480, t + kPeriod480 + 15 * kMs, 480);
    CHECK(flags.overrunClass == XrunClass::Overload);
    t += kPeriod480;
    flags = d.record(t + 55 * kMs, t + 56 * kMs, 480);
    CHECK(flags.gapClass == XrunClass::Late);
    // Una llamada tardía que además se pasa de su periodo: dos causas, dos cortes.
    t += 55 * kMs;
    flags = d.record(t + 35 * kMs, t + 35 * kMs + 11 * kMs, 480);
    CHECK(flags.gapClass == XrunClass::Late);
    CHECK(flags.overrunClass == XrunClass::Overload);
    const auto s = d.snapshot();
    CHECK(s.overloads == 3);
    CHECK(s.lateCallbacks == 2);
    CHECK(s.gaps == 3);
    CHECK(s.overruns == 3);
}

TEST_CASE("ws153 xruns: a gap over one second without an overload is an interruption", "[audio][xruns][ws153]")
{
    XrunDetector d;
    d.prepare(48000.0);
    d.record(0, kMs, 480);
    // Dentro de la gracia también: la interrupción manda (suspensión justo después de abrir).
    CHECK(d.record(1'500 * kMs, 1'501 * kMs, 480).gapClass == XrunClass::Interruption);
    auto t = steady(d, 1'500 * kMs, 100);
    // Fuera de la gracia: 1,2 s sin callbacks.
    CHECK(d.record(t + 1'200 * kMs, t + 1'201 * kMs, 480).gapClass == XrunClass::Interruption);
    t += 1'200 * kMs;
    // Un plugin colgado 1,5 s: la sobrecarga cuenta y el hueco que deja es su consecuencia, no una interrupción.
    CHECK(d.record(t + kPeriod480, t + kPeriod480 + 1'500 * kMs, 480).overrunClass == XrunClass::Overload);
    t += kPeriod480;
    CHECK(d.record(t + 1'501 * kMs, t + 1'502 * kMs, 480).gapClass == XrunClass::None);
    auto s = d.snapshot();
    CHECK(s.interruptions == 2);
    CHECK(s.overloads == 1);
    CHECK(s.lateCallbacks == 0);

    // resetCounters pone a cero los clasificados (y no la gracia, que ya venció).
    d.resetCounters();
    s = d.snapshot();
    CHECK(s.interruptions == 0);
    CHECK(s.overloads == 0);
    CHECK(s.startupXruns == 0);
}

TEST_CASE(
    "ws153 xruns: the grace ends exactly two seconds after the first callback and one second is not an interruption",
    "[audio][xruns][ws153]")
{
    constexpr std::int64_t kGrace = kXrunStartupGraceNs;
    SECTION("a late gap 1 ns before the end of the grace is startup, at the end it is late")
    {
        XrunDetector d;
        d.prepare(48000.0);
        d.record(0, kMs, 480);
        auto t = steady(d, 0, 197);                                                        // t = 1 970 ms
        CHECK(d.record(kGrace - 1, kGrace - 1 + kMs, 480).gapClass == XrunClass::Startup); // hueco de 30 ms - 1 ns
        XrunDetector e;
        e.prepare(48000.0);
        e.record(0, kMs, 480);
        t = steady(e, 0, 197);
        CHECK(e.record(kGrace, kGrace + kMs, 480).gapClass == XrunClass::Late); // en el borde ya no hay gracia
        (void)t;
    }
    SECTION("a gap of exactly one second is late, one nanosecond more is an interruption")
    {
        XrunDetector d;
        d.prepare(48000.0);
        d.record(0, kMs, 480);
        auto t = steady(d, 0, 300); // fuera de la gracia
        CHECK(d.record(t + kXrunInterruptionNs, t + kXrunInterruptionNs + kMs, 480).gapClass == XrunClass::Late);
        t += kXrunInterruptionNs;
        CHECK(d.record(t + kXrunInterruptionNs + 1, t + kXrunInterruptionNs + 1 + kMs, 480).gapClass ==
              XrunClass::Interruption);
        const auto s = d.snapshot();
        CHECK(s.lateCallbacks == 1);
        CHECK(s.interruptions == 1);
    }
}
