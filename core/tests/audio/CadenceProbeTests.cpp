// WS-010: sonda de cadencia de open() con los casos medidos en WS-003 (SPIKE-juce-host) sobre la Realtek.

#include "audio/CadenceProbe.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstdint>
#include <vector>

using namespace backlinedsp::audio_detail;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr std::int64_t kProbeNs = 1'500'000'000; // kCadenceProbeMs
} // namespace

TEST_CASE("audio: la sonda acepta un driver que cumple el buffer", "[audio][cadence]")
{
    // WASAPI compartido, Realtek: 480 muestras cada 10 ms.
    const auto v = evaluateCadence({150, 150 * 480, kProbeNs}, 48000.0);
    CHECK(v.ok);
    CHECK_THAT(v.deliveredRatio, WithinAbs(1.0, 1.0e-9));
    CHECK_THAT(v.measuredPeriodMs, WithinAbs(10.0, 1.0e-4));
    CHECK(v.effectiveBufferSize == 480);

    // La ventana corta un callback por cada extremo: un bloque menos sigue siendo correcto.
    CHECK(evaluateCadence({149, 149 * 480, kProbeNs}, 48000.0).ok);
    // Buffers grandes: 4096 a 44,1 kHz son 15-16 callbacks en 1,5 s.
    CHECK(evaluateCadence({15, 15 * 4096, kProbeNs}, 44100.0).ok);
}

TEST_CASE("audio: la sonda rechaza buffers aceptados que el driver no cumple", "[audio][cadence]")
{
    // WASAPI exclusivo con 144 muestras: la Realtek sigue despertando cada ~10 ms.
    const auto v144 = evaluateCadence({150, 150 * 144, kProbeNs}, 48000.0);
    CHECK_FALSE(v144.ok);
    CHECK_THAT(v144.deliveredRatio, WithinAbs(0.3, 1.0e-9));
    CHECK(v144.effectiveBufferSize == 480); // lo que la cadencia implica

    // 384 muestras: 96 % de los callbacks (SPIKE-juce-host).
    const auto callbacks384 = static_cast<std::uint64_t>(0.96 * 1.5 * 48000.0 / 384.0);
    CHECK_FALSE(evaluateCadence({callbacks384, callbacks384 * 384, kProbeNs}, 48000.0).ok);

    // Sin callbacks: el stream no arrancó.
    const auto none = evaluateCadence({0, 0, kProbeNs}, 48000.0);
    CHECK_FALSE(none.ok);
    CHECK(none.effectiveBufferSize == 0);
}

TEST_CASE("audio: siguiente tamano de buffer mayor", "[audio][cadence]")
{
    const std::vector<int> available{512, 144, 2048, 256, 480, 192};
    CHECK(nextLargerBufferSize(available, 144) == 192);
    CHECK(nextLargerBufferSize(available, 256) == 480);
    CHECK(nextLargerBufferSize(available, 300) == 480);
    CHECK(nextLargerBufferSize(available, 2048) == 0);
    CHECK(nextLargerBufferSize({}, 64) == 0);
}

TEST_CASE("audio: tras una sonda fallida se salta al buffer que cubre la cadencia medida", "[audio][cadence]")
{
    // Tamaños que ofrece la Realtek en WASAPI exclusivo (06-measure.log); su tamaño nativo es 480.
    const std::vector<int> available{144, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 480, 512, 576, 640, 2048};
    constexpr int kNative = 480;

    // 160 pedidas: un callback de 160 cada ~10 ms (efectivo 481) -> 480, no 192.
    CadenceVerdict v160;
    v160.effectiveBufferSize = 481;
    CHECK(nextBufferSizeToTry(available, 160, v160, kNative) == 480);
    CHECK(nextBufferSizeToTry(available, 160, v160, 0) == 480); // la cadencia basta, sin tamaño nativo

    // 144 pedidas: un único callback en 1,5 s (efectivo 72110, fuera de rango): cadencia inutilizable -> nativo.
    CadenceVerdict v144;
    v144.effectiveBufferSize = 72110;
    CHECK(nextBufferSizeToTry(available, 144, v144, kNative) == 480);
    CHECK(nextBufferSizeToTry(available, 144, v144, 0) == 160); // sin nativo: el siguiente mayor

    // Cadencia que no indica un buffer mayor y nativo no mayor que el actual -> el siguiente mayor.
    CadenceVerdict vSame;
    vSame.effectiveBufferSize = 512;
    CHECK(nextBufferSizeToTry(available, 512, vSame, kNative) == 576);

    // Sin tamaños mayores -> 0 (open() devuelve error).
    CHECK(nextBufferSizeToTry(available, 2048, v160, kNative) == 0);
}
