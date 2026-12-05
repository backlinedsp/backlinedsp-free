#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "backlinedsp/ui/ThemeData.generated.h"

// Tokens de diseño puros (sin JUCE): paletas oscura/clara, espaciado base de 4 px y colores por estado.
// Es el único lugar donde viven valores de color literales (sanity de colores sueltos de WS-030).
namespace backlinedsp::ui
{
// Tema de la interfaz. `Dark` y `Light` son los «Clásico oscuro» y «Clásico claro» de la v2 (ADR-0010) y conservan su
// valor numérico; los otros tres son los temas de la identidad v3 (WS-116 b), todos oscuros. El orden es el de
// `gen::kThemeIds` (tools/themes/themes.json).
enum class ThemeMode
{
    Dark,
    Light,
    Estudio,
    Escenario,
    Consola
};

inline constexpr ThemeMode kAllThemes[gen::kThemeCount] = {ThemeMode::Estudio, ThemeMode::Escenario, ThemeMode::Consola,
                                                           ThemeMode::Dark, ThemeMode::Light};

/// Sólo el clásico claro es claro; los demás son oscuros (el medidor y los rellenos de canal lo usan).
constexpr bool isLightTheme(ThemeMode m) noexcept
{
    return m == ThemeMode::Light;
}

constexpr int themeIndex(ThemeMode m) noexcept
{
    return static_cast<int>(m);
}

// Estado visual de un control. Nunca se codifica sólo por color: el widget añade letra, borde o icono.
enum class ControlState
{
    Idle,
    Selected,
    Bypass,
    Safe,
    Mute,
    Solo,
    Disabled
};

namespace spacing
{
inline constexpr int unit = 4; // base de la rejilla
inline constexpr int xs = unit;
inline constexpr int s = unit * 2;
inline constexpr int m = unit * 3;
inline constexpr int l = unit * 4;
inline constexpr int xl = unit * 6;
inline constexpr int cornerRadius = 6;
} // namespace spacing

// Colores como ARGB de 32 bits.
struct Palette
{
    std::uint32_t background;
    std::uint32_t surface;
    std::uint32_t surfaceRaised;
    std::uint32_t outline;
    std::uint32_t textPrimary;
    std::uint32_t textSecondary;
    std::uint32_t textOnAccent;
    std::uint32_t selection;
    std::uint32_t bypass;
    std::uint32_t safe;
    std::uint32_t mute;
    std::uint32_t solo;
    std::uint32_t meterBackground;
    std::uint32_t meterGreen;
    std::uint32_t meterAmber;
    std::uint32_t meterRed;
    std::uint32_t warning; // aviso persistente (barra del modo SHOW); el texto encima usa textOnAccent
};

// WS-141 (decisión del proyecto, 2026-11-11: ámbar para todo lo activo o seleccionado; azul sólo foco de teclado):
// `selection` de los clásicos es el `accent` de sus tokens v2 (F2B53A / B07800). El texto sobre lo seleccionado ya no
// es siempre `textOnAccent` (en Light el blanco sobre B07800 da 3,8:1): `stateTextColour(Selected)` elige el de mayor
// contraste.
// Colores que el usuario puede dar a un snapshot (WS-035). Son datos de sesión, como el color de un canal; viven aquí
// para que no haya colores sueltos en la vista. Cada uno va acompañado siempre de su número y nombre.
inline constexpr std::uint32_t kSnapshotColours[8] = {0xFFE5534B, 0xFFF59E42, 0xFFF2D13C, 0xFF3DDC84,
                                                      0xFF38C6D9, 0xFF4C8DFF, 0xFFB58CFF, 0xFFE06AA8};

/// Paleta v1 de un tema nuevo: los 17 campos derivados de los tokens v2 (generado desde tools/themes/themes.json).
constexpr Palette paletteFromWords(const std::uint32_t (&w)[gen::kLegacyCount]) noexcept
{
    return {w[0], w[1],  w[2],  w[3],  w[4],  w[5],  w[6],  w[7], w[8],
            w[9], w[10], w[11], w[12], w[13], w[14], w[15], w[16]};
}

// WS-180 (a): los dos clásicos pasan al carbón neutro de la dirección A (mismos valores que sus tokens v2 en
// tools/themes/themes.json). La paleta v1 conserva sus tintas propias (`textOnAccent`, `solo` amarillo distinto del
// ámbar de la selección) porque las pantallas antiguas dependen de ellas.
constexpr Palette darkPalette() noexcept
{
    return {0xFF0B0C0E, 0xFF131519, 0xFF23272E, 0xFF6F7682, 0xFFE6E8EC, 0xFFB3B9C3, 0xFF14100A, 0xFFF2B53A, 0xFFFFA726,
            0xFFA78BFA, 0xFFFF4B3E, 0xFFFFD23F, 0xFF000000, 0xFF7BE88A, 0xFFFFA726, 0xFFFF4B3E, 0xFFFFA726};
}

constexpr Palette lightPalette() noexcept
{
    return {0xFFECEDEF, 0xFFFFFFFF, 0xFFE3E5E8, 0xFF8A94A1, 0xFF0F1114, 0xFF454B54, 0xFFFFFFFF, 0xFFB07800, 0xFFB35400,
            0xFF7B3FD6, 0xFFC62828, 0xFF7A5F00, 0xFFD5D9DE, 0xFF1E8E4E, 0xFFB37400, 0xFFC62828, 0xFFB35400};
}

constexpr Palette paletteFor(ThemeMode m) noexcept
{
    switch (m)
    {
    case ThemeMode::Dark:
        return darkPalette();
    case ThemeMode::Light:
        return lightPalette();
    default:
        return paletteFromWords(gen::kLegacyPalette[themeIndex(m)]);
    }
}

inline double relativeLuminance(std::uint32_t argb) noexcept
{
    const auto lin = [](std::uint32_t c8)
    {
        const double c = static_cast<double>(c8) / 255.0;
        return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * lin((argb >> 16) & 0xFFu) + 0.7152 * lin((argb >> 8) & 0xFFu) + 0.0722 * lin(argb & 0xFFu);
}

// Relación de contraste WCAG 2.x (AA exige >= 4.5 para texto normal).
inline double contrastRatio(std::uint32_t a, std::uint32_t b) noexcept
{
    const double la = relativeLuminance(a);
    const double lb = relativeLuminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

// Color de fondo de un control según su estado.
constexpr std::uint32_t stateColour(const Palette& p, ControlState s) noexcept
{
    switch (s)
    {
    case ControlState::Idle:
        return p.surfaceRaised;
    case ControlState::Selected:
        return p.selection;
    case ControlState::Bypass:
        return p.bypass;
    case ControlState::Safe:
        return p.safe;
    case ControlState::Mute:
        return p.mute;
    case ControlState::Solo:
        return p.solo;
    case ControlState::Disabled:
        return p.surface;
    }
    return p.surfaceRaised;
}

// Color del texto que va sobre stateColour().
inline std::uint32_t stateTextColour(const Palette& p, ControlState s) noexcept
{
    switch (s)
    {
    case ControlState::Idle:
        return p.textPrimary;
    case ControlState::Disabled:
        return p.textSecondary;
    case ControlState::Selected:
    {
        // WS-141: el mejor contraste sobre `selection` entre el texto sobre acento del tema, el oscuro y el blanco.
        std::uint32_t best = p.textOnAccent;
        for (const std::uint32_t candidate : {0xFF1A1304u, 0xFFFFFFFFu})
            if (contrastRatio(candidate, p.selection) > contrastRatio(best, p.selection) + 0.5)
                best = candidate;
        return best;
    }
    default:
        return p.textOnAccent;
    }
}

// Anillo del foco de teclado (WS-141): el ÚNICO uso del azul en la interfaz; nunca es el color de una selección. Es
// azul en los temas oscuros y un azul más hondo en el claro (contra el fondo da >= 3:1 en los cinco temas). Sobre el
// relleno ámbar del elemento seleccionado ningún azul llega a 3:1, por eso el anillo lleva un halo de 1 px del color de
// fondo (Theme::paintFocusRing).
constexpr std::uint32_t focusRingColour(ThemeMode m) noexcept
{
    return m == ThemeMode::Light ? 0xFF1F5FD6u : 0xFF4C8DFFu;
}

} // namespace backlinedsp::ui
