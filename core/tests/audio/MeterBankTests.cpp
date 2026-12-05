// WS-010 CA4: medidores físicos con bloques sintéticos (sin dispositivo). Senoide de -6 dBFS, silencio, ventana RMS de
// 300 ms, pico desde la lectura anterior y cadencia de publicación de kMeterRateHz (30 Hz) contada en muestras.

#include "audio/MeterBank.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <numbers>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::audio_detail;
using Catch::Matchers::WithinAbs;

namespace
{
const double kMinus6dBFS = std::pow(10.0, -6.0 / 20.0); // 0,501187

std::vector<float> makeSine(double amplitude, double frequency, double sampleRate, int numSamples)
{
    std::vector<float> data(static_cast<std::size_t>(numSamples));
    for (int i = 0; i < numSamples; ++i)
        data[static_cast<std::size_t>(i)] =
            static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * frequency * i / sampleRate));
    return data;
}

/// Alimenta `bank` con `signal` en la entrada física 0, en bloques de `blockSize`.
void feedInput(MeterBank& bank, const std::vector<float>& signal, int blockSize)
{
    for (std::size_t pos = 0; pos < signal.size(); pos += static_cast<std::size_t>(blockSize))
    {
        const int n = static_cast<int>(std::min<std::size_t>(static_cast<std::size_t>(blockSize), signal.size() - pos));
        const float* inputs[] = {signal.data() + pos};
        DeviceBlock block{inputs, 1, nullptr, 0, n, 0, 0};
        bank.process(block);
    }
}

double toDb(double linear)
{
    return 20.0 * std::log10(linear);
}
} // namespace

TEST_CASE("audio: medidor de una senoide de -6 dBFS da pico y RMS correctos", "[audio][meters]")
{
    const auto [sampleRate, blockSize] = GENERATE(table<double, int>({{48000.0, 64}, {48000.0, 480}, {44100.0, 441}}));
    CAPTURE(sampleRate, blockSize);

    MeterBank bank;
    const int inputs[] = {0};
    bank.prepare(inputs, {}, sampleRate);
    REQUIRE(bank.meterCount() == 1);

    // 1 s a 1 kHz: la ventana de 300 ms contiene un número entero de periodos.
    feedInput(bank, makeSine(kMinus6dBFS, 1000.0, sampleRate, static_cast<int>(sampleRate)), blockSize);

    std::array<MeterReading, 1> readings{};
    REQUIRE(bank.readMeters(readings) == 1);
    CHECK(readings[0].key.point == MeterPoint::PhysicalInput);
    CHECK(readings[0].key.owner == 1); // canal físico 1 (ADR-0004: desde 1)
    CHECK(readings[0].key.lane == 0);
    CHECK_THAT(readings[0].peak, WithinAbs(kMinus6dBFS, 2.0e-3));
    CHECK_THAT(readings[0].rms, WithinAbs(kMinus6dBFS / std::numbers::sqrt2, 1.0e-4));
    CHECK_THAT(toDb(readings[0].peak), WithinAbs(-6.0, 0.05));
    CHECK_THAT(toDb(readings[0].rms), WithinAbs(-9.01, 0.01));

    // Leer pone el pico a cero; el RMS no cambia hasta la próxima publicación.
    const float rmsBefore = readings[0].rms;
    REQUIRE(bank.readMeters(readings) == 1);
    CHECK(readings[0].peak == 0.0f);
    CHECK(readings[0].rms == rmsBefore);
}

TEST_CASE("audio: medidor en silencio da cero y la ventana RMS dura 300 ms", "[audio][meters]")
{
    constexpr double sampleRate = 48000.0;
    MeterBank bank;
    const int inputs[] = {0};
    bank.prepare(inputs, {}, sampleRate);
    std::array<MeterReading, 1> readings{};

    SECTION("silencio desde el principio")
    {
        feedInput(bank, std::vector<float>(48000, 0.0f), 480);
        REQUIRE(bank.readMeters(readings) == 1);
        CHECK(readings[0].peak == 0.0f);
        CHECK(readings[0].rms == 0.0f);
    }

    SECTION("tras una senoide, el RMS llega a cero justo cuando el silencio llena la ventana")
    {
        feedInput(bank, makeSine(kMinus6dBFS, 1000.0, sampleRate, 48000), 480);
        const int perPublication = bank.samplesPerPublication();
        REQUIRE(perPublication == 1600);

        // 8 tramos de silencio: aún queda un tramo de senoide en la ventana de 9.
        feedInput(bank, std::vector<float>(static_cast<std::size_t>(8 * perPublication), 0.0f), 480);
        bank.readMeters(readings);
        CHECK(readings[0].rms > 0.1f);

        // El noveno tramo de silencio (300 ms en total) vacía la ventana.
        feedInput(bank, std::vector<float>(static_cast<std::size_t>(perPublication), 0.0f), 480);
        bank.readMeters(readings);
        CHECK(readings[0].rms == 0.0f);
        CHECK(readings[0].peak == 0.0f);
    }
}

TEST_CASE("audio: los medidores publican a 30 Hz de audio con cualquier tamano de bloque", "[audio][meters]")
{
    const auto [sampleRate, blockSize] =
        GENERATE(table<double, int>({{48000.0, 64}, {48000.0, 480}, {48000.0, 512}, {44100.0, 441}, {96000.0, 32}}));
    CAPTURE(sampleRate, blockSize);

    MeterBank bank;
    const int inputs[] = {0};
    bank.prepare(inputs, {}, sampleRate);
    CHECK(bank.samplesPerPublication() == static_cast<int>(std::lround(sampleRate / kMeterRateHz)));

    // 10 s de audio = 300 publicaciones (30 Hz) exactas, sin depender del reloj.
    feedInput(bank, std::vector<float>(static_cast<std::size_t>(10 * sampleRate), 0.25f), blockSize);
    CHECK(bank.publications() == 10u * kMeterRateHz);
}

TEST_CASE("audio: el pico es el maximo desde la lectura anterior", "[audio][meters]")
{
    MeterBank bank;
    const int inputs[] = {0};
    bank.prepare(inputs, {}, 48000.0);
    std::array<MeterReading, 1> readings{};

    feedInput(bank, std::vector<float>(64, -0.9f), 64); // pico negativo: se mide el valor absoluto
    feedInput(bank, std::vector<float>(640, 0.1f), 64);
    bank.readMeters(readings);
    CHECK_THAT(readings[0].peak, WithinAbs(0.9, 1.0e-6));

    feedInput(bank, std::vector<float>(64, 0.2f), 64);
    bank.readMeters(readings);
    CHECK_THAT(readings[0].peak, WithinAbs(0.2, 1.0e-6));
}

TEST_CASE("audio: un medidor por canal fisico activo, con claves desde 1", "[audio][meters]")
{
    MeterBank bank;
    const int inputs[] = {0, 2}; // canal físico 2 inactivo
    const int outputs[] = {1};
    bank.prepare(inputs, outputs, 48000.0);
    REQUIRE(bank.meterCount() == 3);

    const std::vector<float> in0(480, 0.5f), in2(480, 0.25f);
    std::vector<float> out1(480, 0.125f);
    const float* inTable[] = {in0.data(), nullptr, in2.data()};
    float* outTable[] = {nullptr, out1.data()};
    bank.process(DeviceBlock{inTable, 3, outTable, 2, 480, 0, 0});

    std::array<MeterReading, 4> readings{};
    REQUIRE(bank.readMeters(readings) == 3);
    CHECK(readings[0].key.point == MeterPoint::PhysicalInput);
    CHECK(readings[0].key.owner == 1);
    CHECK(readings[0].peak == 0.5f);
    CHECK(readings[1].key.point == MeterPoint::PhysicalInput);
    CHECK(readings[1].key.owner == 3);
    CHECK(readings[1].peak == 0.25f);
    CHECK(readings[2].key.point == MeterPoint::PhysicalOutput);
    CHECK(readings[2].key.owner == 2);
    CHECK(readings[2].peak == 0.125f);

    // Buffer del llamante más pequeño: copia sólo lo que cabe.
    std::array<MeterReading, 2> few{};
    CHECK(bank.readMeters(few) == 2);
}
