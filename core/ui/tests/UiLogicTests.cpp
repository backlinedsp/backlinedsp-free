#include "WaitUntil.h"
#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/ThemeTokens.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <string>

using namespace backlinedsp::ui;

TEST_CASE("Densidad: alturas de control 32/44/56", "[ui][density]")
{
    CHECK(controlHeight(Density::Compact) == 32);
    CHECK(controlHeight(Density::Normal) == 44);
    CHECK(controlHeight(Density::Touch) == 56);
}

TEST_CASE("Densidad: objetivos tactiles >= 44 px en Normal y >= 56 px en Tactil", "[ui][density]")
{
    CHECK(minTouchTarget(Density::Normal) >= 44);
    CHECK(minTouchTarget(Density::Touch) >= 56);
    for (const auto d : {Density::Compact, Density::Normal, Density::Touch})
    {
        const auto m = metricsFor(d);
        CHECK(m.faderGripWidth >= 44);  // zona de agarre del fader
        CHECK(m.faderTrackWidth >= 12); // ancho visual minimo
        CHECK(m.fontHeight >= 13);      // texto minimo
        CHECK(m.controlHeight % spacing::unit == 0);
        CHECK(m.margin % spacing::unit == 0);
        CHECK(m.gap % spacing::unit == 0);
    }
    CHECK(metricsFor(Density::Touch).faderGripWidth >= 56);
}

TEST_CASE("Densidad: conversion de nombres", "[ui][density]")
{
    CHECK(densityFromName("touch") == Density::Touch);
    CHECK(densityFromName("compact") == Density::Compact);
    CHECK_FALSE(densityFromName("gigante").has_value());
    for (const auto d : {Density::Compact, Density::Normal, Density::Touch})
        CHECK(densityFromName(densityName(d)) == d);
}

TEST_CASE("Medidor: mapeo dB a fraccion y pixeles", "[ui][meter]")
{
    CHECK(dbToFraction(kMinDb) == Catch::Approx(0.0f));
    CHECK(dbToFraction(kMaxDb) == Catch::Approx(1.0f));
    CHECK(dbToFraction(-200.0f) == Catch::Approx(0.0f)); // se satura
    CHECK(dbToFraction(40.0f) == Catch::Approx(1.0f));
    CHECK(dbToFraction(std::nanf("")) == Catch::Approx(0.0f));
    CHECK(dbToFraction(0.0f) == Catch::Approx(60.0f / 66.0f));
    CHECK(dbToPixels(kMinDb, 200) == 0);
    CHECK(dbToPixels(kMaxDb, 200) == 200);
    CHECK(dbToPixels(-27.0f, 200) == 100); // punto medio del rango
    CHECK(dbToPixels(-10.0f, -5) == 0);
    for (float f : {0.0f, 0.25f, 0.5f, 0.9f, 1.0f})
        CHECK(dbToFraction(fractionToDb(f)) == Catch::Approx(f).margin(1e-6));
}

TEST_CASE("Medidor: zonas verde/ambar/rojo", "[ui][meter]")
{
    CHECK(zoneForDb(-60.0f) == MeterZone::Green);
    CHECK(zoneForDb(-12.1f) == MeterZone::Green);
    CHECK(zoneForDb(-12.0f) == MeterZone::Amber);
    CHECK(zoneForDb(-0.1f) == MeterZone::Amber);
    CHECK(zoneForDb(0.0f) == MeterZone::Red);
    CHECK(zoneForDb(3.0f) == MeterZone::Red);
}

TEST_CASE("Medidor: formato de valor en dB", "[ui][meter]")
{
    CHECK(formatDb(-3.0f) == "−3,0 dB");
    CHECK(formatDb(0.0f) == "+0,0 dB");
    CHECK(formatDb(kMinDb) == "−∞ dB");
    CHECK(formatDb(std::nanf("")) == "−∞ dB");
}

TEST_CASE("Tema: conversion de color por estado", "[ui][theme]")
{
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
    {
        const auto p = paletteFor(mode);
        CHECK(stateColour(p, ControlState::Selected) == p.selection);
        CHECK(stateColour(p, ControlState::Bypass) == p.bypass);
        CHECK(stateColour(p, ControlState::Safe) == p.safe);
        CHECK(stateColour(p, ControlState::Mute) == p.mute);
        CHECK(stateColour(p, ControlState::Solo) == p.solo);
        CHECK(stateColour(p, ControlState::Idle) == p.surfaceRaised);
        CHECK(stateTextColour(p, ControlState::Idle) == p.textPrimary);
        CHECK(stateTextColour(p, ControlState::Mute) == p.textOnAccent);
        // cada estado activo se distingue de los demas
        const std::array active{ControlState::Selected, ControlState::Bypass, ControlState::Safe,
                                ControlState::Mute,     ControlState::Solo,   ControlState::Idle};
        for (std::size_t i = 0; i < active.size(); ++i)
            for (std::size_t j = i + 1; j < active.size(); ++j)
                CHECK(stateColour(p, active[i]) != stateColour(p, active[j]));
    }
    CHECK(paletteFor(ThemeMode::Dark).background == 0xFF0B0C0Eu); // WS-180 (a): carbón de A
    CHECK(paletteFor(ThemeMode::Dark).surface == 0xFF131519u);
    CHECK(paletteFor(ThemeMode::Dark).textPrimary == 0xFFE6E8ECu);
}

TEST_CASE("Tema: contraste AA (>= 4.5) en ambos temas", "[ui][theme]")
{
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
    {
        const auto p = paletteFor(mode);
        CHECK(contrastRatio(p.textPrimary, p.background) >= 4.5);
        CHECK(contrastRatio(p.textPrimary, p.surface) >= 4.5);
        CHECK(contrastRatio(p.textPrimary, p.surfaceRaised) >= 4.5);
        CHECK(contrastRatio(p.textSecondary, p.background) >= 4.5);
        CHECK(contrastRatio(p.textSecondary, p.surface) >= 4.5);
        for (const auto s :
             {ControlState::Selected, ControlState::Bypass, ControlState::Safe, ControlState::Mute, ControlState::Solo})
            CHECK(contrastRatio(stateTextColour(p, s), stateColour(p, s)) >= 4.5);
    }
}

TEST_CASE("Tema: rejilla de espaciado de 4 px", "[ui][theme]")
{
    for (const int v : {spacing::xs, spacing::s, spacing::m, spacing::l, spacing::xl})
        CHECK(v % 4 == 0);
    CHECK(spacing::unit == 4);
}

// WS-106: helper de espera con condicion y plazo
TEST_CASE("ws106 waitUntil: exits as soon as the condition holds and pumps before each check", "[ws106][waituntil]")
{
    int pumps = 0;
    const auto result = backlinedsp::testing::waitUntil([&] { return pumps >= 3; }, [&] { ++pumps; });
    CHECK(result.ok);
    CHECK(static_cast<bool>(result));
    CHECK(result.message.empty());
    CHECK(pumps == 3);
    CHECK(result.elapsed < std::chrono::milliseconds(1000)); // sale en cuanto se cumple, no agota el plazo
}

TEST_CASE("ws106 waitUntil: an expired deadline fails with a clear message", "[ws106][waituntil]")
{
    int pumps = 0;
    const auto result = backlinedsp::testing::waitUntil([] { return false; }, [&] { ++pumps; },
                                                        std::chrono::milliseconds(30), "llega el estado del canal 1");
    CHECK_FALSE(result.ok);
    CHECK(pumps >= 1);
    CHECK(result.elapsed >= std::chrono::milliseconds(30));
    CHECK(result.message.find("plazo agotado") != std::string::npos);
    CHECK(result.message.find("llega el estado del canal 1") != std::string::npos);
    CHECK(result.message.find("30 ms") != std::string::npos);
}
