#pragma once

#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/TypeScale.h"

#include <algorithm>

// WS-072 (ADR-0010, anexo B y C): métricas v2 de tarjetas, tiras y secciones. Pura, sin JUCE. Todas las fórmulas
// redondean con floor(x + 0,5).
namespace backlinedsp::ui
{
struct LayoutMetrics
{
    int ctl;                       ///< altura de control = mayor entre la de la densidad y la línea del cuerpo + 12
    int gap, margin;               ///< de DensityMetrics
    int barPad, stripPad, cardGap; ///< 4/8/8, 4/6/8, 4
    int cardFull,
        cardCompact; ///< módulo de plugin lleno (WS-180 b: mayor entre ctl + 20 y dos líneas + 23) y compacto (= ctl)
    int faderMin, faderMax; ///< 2·ctl + 2·gap y 6·ctl
    int valueLine;          ///< alto de línea de `value` (valor del fader)
    int stripMinWidth;      ///< 200 / 200 / 220
    int paramMin;           ///< ancho mínimo de una barra de parámetro: 112 / 120 / 132
    int textMin;            ///< 6 x em de `bodyStrong`
    int meterWidth;         ///< de DensityMetrics
    int glyphFull,
        glyphCompact; ///< lado de la caja de identidad de la biblioteca = `libraryRow` − 12 (compacta: ctl − 12)
    int thumbWidth;   ///< miniatura 4:3 en la tarjeta llena = r(4/3 x glyphFull)
    int radiusCard, radiusStrip; ///< 6/10, 8/12, 10/14
    int channelBar;              ///< barra de color de canal: 4
    int libraryRow; ///< WS-180 (b): fila de la biblioteca = la altura de la tarjeta de la v2 (mayor entre ctl + 12 y
                    ///< dos líneas + 12)
};

constexpr LayoutMetrics layoutFor(Density d, TextScale s) noexcept
{
    const DensityMetrics dm = metricsFor(d, s);
    LayoutMetrics m{};
    m.ctl = dm.controlHeight;
    m.gap = dm.gap;
    m.margin = dm.margin;
    m.barPad = d == Density::Compact ? 4 : 8;
    m.stripPad = d == Density::Compact ? 4 : (d == Density::Normal ? 6 : 8);
    m.cardGap = 4;
    const int twoLines = lineHeight(TypeRole::BodyStrong, d, s) + lineHeight(TypeRole::Caption, d, s) + 12;
    m.libraryRow = std::max(m.ctl + 12, twoLines);
    // WS-180 (b): el módulo de plugin de la dirección A mide ctl + 20 (64 px en Normal, 76 en Táctil); con texto
    // grande, nombre + meta + 5 de hueco + 18 de relleno.
    m.cardFull = std::max(m.ctl + 20, twoLines + 11);
    m.cardCompact = m.ctl;
    m.faderMin = 2 * m.ctl + 2 * m.gap;
    m.faderMax = 6 * m.ctl;
    m.valueLine = lineHeight(TypeRole::Value, d, s);
    m.stripMinWidth = d == Density::Touch ? 220 : 200;
    m.paramMin = d == Density::Compact ? 112 : (d == Density::Normal ? 120 : 132);
    m.textMin = 6 * typeToken(TypeRole::BodyStrong, d, s).emPx;
    m.meterWidth = dm.meterWidth;
    m.glyphFull = m.libraryRow - 12;
    m.glyphCompact = m.cardCompact - 12;
    m.thumbWidth = (8 * m.glyphFull + 3) / 6;
    m.radiusCard = d == Density::Compact ? 6 : (d == Density::Normal ? 8 : 10);
    m.radiusStrip = d == Density::Compact ? 10 : (d == Density::Normal ? 12 : 14);
    m.channelBar = 4;
    return m;
}

/// Ancho de la sección de salida: 2·stripPad + max(3·ctl, salidas·meterWidth + 4·(salidas − 1)). 144 px con 2 en
/// Normal.
constexpr int outWidth(const LayoutMetrics& m, int outputs) noexcept
{
    outputs = std::max(outputs, 0);
    return 2 * m.stripPad + std::max(3 * m.ctl, outputs * m.meterWidth + 4 * std::max(outputs - 1, 0));
}

/// Alto de cliente que ocupan las barras superior e inferior más sus huecos: wc = 2·(ctl + 2·barPad) + 2·gap.
constexpr int windowChrome(const LayoutMetrics& m) noexcept
{
    return 2 * (m.ctl + 2 * m.barPad) + 2 * m.gap;
}

/// Cromo de una tira: sc = 4 + ctl + 3·stripPad + valueLine + gap + ctl.
constexpr int stripChrome(const LayoutMetrics& m) noexcept
{
    return 4 + m.ctl + 3 * m.stripPad + m.valueLine + m.gap + m.ctl;
}

/// Métricas de la densidad con los radios del tema (WS-116 b): los clásicos conservan los de la densidad.
constexpr LayoutMetrics layoutForTheme(ThemeMode mode, Density density, TextScale scale) noexcept
{
    auto m = layoutFor(density, scale);
    const auto f = finishFor(mode);
    if (f.radiusCard > 0)
        m.radiusCard = f.radiusCard;
    if (f.radiusStrip > 0)
        m.radiusStrip = f.radiusStrip;
    return m;
}
} // namespace backlinedsp::ui
