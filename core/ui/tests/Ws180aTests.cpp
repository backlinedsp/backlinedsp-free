// WS-180 (a): tokens y escala tipográfica de la dirección A «Consola». Lógica pura (sin JUCE). Nombres de TEST_CASE
// sólo ASCII.
//
// - Contraste WCAG AA del texto principal y del secundario sobre cada superficie, en los tres temas que se derivan de
// A:
//   Clásico oscuro (el de la maqueta), Clásico claro y Escenario (alto contraste).
// - Los colores de estado (verde, ámbar, rojo) se distinguen también por luminancia (daltonismo; además llevan siempre
//   forma o texto).
// - Las superficies del carbón de A son neutras (sin azulado fuerte) y la escala tipográfica es la de la maqueta.

#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/ThemeTokens.h"
#include "backlinedsp/ui/TypeScale.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

using namespace backlinedsp::ui;

namespace
{
constexpr ThemeMode kThemes[] = {ThemeMode::Dark, ThemeMode::Light, ThemeMode::Escenario};

int channel(std::uint32_t argb, int shift)
{
    return static_cast<int>((argb >> shift) & 0xFFu);
}
} // namespace

TEST_CASE("ws180a tokens: primary and secondary text reach AA on every surface in the three themes",
          "[ws180][ws180a][tokens]")
{
    for (const auto mode : kThemes)
    {
        const auto t = tokensFor(mode);
        const std::uint32_t surfaces[] = {t.bg, t.surface, t.surface2, t.surface3};
        for (const auto surface : surfaces)
        {
            CHECK(contrastRatio(t.fg, surface) >= 4.5);
            CHECK(contrastRatio(t.fg2, surface) >= 4.5);
            CHECK(contrastRatio(t.fg3, surface) >= 4.5); // leyendas y números pequeños
            CHECK(contrastRatio(t.lineStrong, surface) >= 3.0);
            // Texto de estado sobre cada superficie.
            CHECK(contrastRatio(t.okText, surface) >= 4.5);
            CHECK(contrastRatio(t.bypassText, surface) >= 4.5);
            CHECK(contrastRatio(t.dangerText, surface) >= 4.5);
            CHECK(contrastRatio(t.accentText, surface) >= 4.5);
            CHECK(contrastRatio(t.lockText, surface) >= 4.5);
        }
        // El texto principal manda sobre el secundario y éste sobre las leyendas.
        CHECK(relativeLuminance(t.fg) != relativeLuminance(t.fg2));
        CHECK(contrastRatio(t.fg, t.surface) > contrastRatio(t.fg2, t.surface));
        CHECK(contrastRatio(t.fg2, t.surface) > contrastRatio(t.fg3, t.surface));
        // Texto sobre los rellenos de estado.
        CHECK(contrastRatio(t.onAccent, t.accent) >= 4.5);
        CHECK(contrastRatio(t.onBypass, t.bypass) >= 4.5);
        CHECK(contrastRatio(t.onDanger, t.dangerFill) >= 4.5);
    }
}

TEST_CASE("ws180a tokens: ok, bypass and danger differ by luminance and not only by hue", "[ws180][ws180a][tokens]")
{
    for (const auto mode : kThemes)
    {
        const auto t = tokensFor(mode);
        const double ok = relativeLuminance(t.ok);
        const double bypass = relativeLuminance(t.bypass);
        const double danger = relativeLuminance(t.danger);
        INFO("tema " << themeIndex(mode));
        // Relación de contraste entre cada par de colores de estado >= 1,25 (el límite de «distintos» sin color).
        CHECK(contrastRatio(t.ok, t.bypass) >= 1.25);
        CHECK(contrastRatio(t.bypass, t.danger) >= 1.25);
        CHECK(contrastRatio(t.ok, t.danger) >= 1.25);
        CHECK(ok != bypass);
        CHECK(bypass != danger);
    }
    // El ámbar del medidor es el del bypass (verde < ámbar < rojo en la escala del medidor sigue siendo legible).
    CHECK(darkTokens().meterWarn == darkTokens().bypass);
}

TEST_CASE("ws180a tokens: the dark carbon of A is neutral and runs from 0B0C0E to E6E8EC", "[ws180][ws180a][tokens]")
{
    const auto d = darkTokens();
    CHECK(d.bg == 0xFF0B0C0E);
    CHECK(d.fg == 0xFFE6E8EC);
    // Superficies cada vez más claras y sin tinte marcado: el canal más alto no supera al más bajo en más de 12.
    const std::uint32_t order[] = {d.bg, d.surface, d.surface2, d.surface3, d.line};
    for (std::size_t i = 0; i < std::size(order); ++i)
    {
        const int hi = std::max({channel(order[i], 16), channel(order[i], 8), channel(order[i], 0)});
        const int lo = std::min({channel(order[i], 16), channel(order[i], 8), channel(order[i], 0)});
        CHECK(hi - lo <= 12);
        if (i > 0)
            CHECK(relativeLuminance(order[i]) > relativeLuminance(order[i - 1]));
    }
    // Ámbar = bypass y seleccionado; rojo = pánico y mute (mismo color de relleno); verde = activo y medidor.
    CHECK(d.accent == 0xFFF2B53A);
    CHECK(d.dangerFill == d.danger);
    CHECK(darkPalette().mute == d.dangerFill);
    CHECK(meterZonesFor(ThemeMode::Dark).ok == d.ok);
    CHECK(meterZonesFor(ThemeMode::Dark).danger == d.danger);
}

TEST_CASE("ws180a tokens: the classic themes use a strict grid with minimal radii and 1 px borders",
          "[ws180][ws180a][tokens]")
{
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
    {
        const auto f = finishFor(mode);
        CHECK(f.radiusCard >= 1);
        CHECK(f.radiusCard <= 2);
        CHECK(f.radiusStrip >= 1);
        CHECK(f.radiusStrip <= 2);
        CHECK(f.cardBorderPx == 1);
        CHECK(f.controlBorderPx == 1);
        CHECK(f.reliefPct == 0); // cero relieve: sin luz ni sombra
    }
}

TEST_CASE("ws180a type scale: the console scale of A is a token, not a literal in the widgets",
          "[ws180][ws180a][tokens]")
{
    // Normal: títulos 15-24 px, nombre de canal 19 px, lectura de dB 24 px.
    CHECK(consoleToken(ConsoleRole::Brand, Density::Normal, TextScale::Normal).emPx == 15);
    CHECK(consoleToken(ConsoleRole::CueTitle, Density::Normal, TextScale::Normal).emPx == 16);
    CHECK(consoleToken(ConsoleRole::ChannelName, Density::Normal, TextScale::Normal).emPx == 19);
    CHECK(consoleToken(ConsoleRole::ChannelNumber, Density::Normal, TextScale::Normal).emPx == 24);
    CHECK(consoleToken(ConsoleRole::DbReadout, Density::Normal, TextScale::Normal).emPx == 24);
    CHECK(consoleToken(ConsoleRole::DbReadout, Density::Normal, TextScale::Normal).mono);
    CHECK(consoleToken(ConsoleRole::ModeLabel, Density::Normal, TextScale::Normal).uppercase);
    CHECK(consoleToken(ConsoleRole::Brand, Density::Normal, TextScale::Normal).trackingEm > 0.1f);
    for (const auto d : {Density::Compact, Density::Normal, Density::Touch})
        for (int r = 0; r < kConsoleRoleCount; ++r)
        {
            const auto t = consoleToken(static_cast<ConsoleRole>(r), d, TextScale::Normal);
            CHECK(t.emPx >= 12); // mínimo de la escala (TypeScale.h)
            CHECK(t.emPx <= 28);
        }
    // El tamaño de texto del usuario (WS-085) escala la escala de la consola igual que la v2.
    CHECK(consoleToken(ConsoleRole::DbReadout, Density::Normal, TextScale::XLarge).emPx == 31);
}
