#pragma once

#include <optional>
#include <string_view>

// Densidades de la UI: Compacto 32 px / Normal 44 px / Táctil 56 px de altura de control. Lógica pura, sin
// JUCE.
namespace backlinedsp::ui
{
enum class Density
{
    Compact,
    Normal,
    Touch
};

struct DensityMetrics
{
    int controlHeight;   // altura de botones y toggles; también objetivo táctil mínimo
    int margin;          // margen exterior de paneles (múltiplo de 4)
    int gap;             // separación entre controles (múltiplo de 4)
    int fontHeight;      // texto mínimo 13 px
    int faderGripWidth;  // zona de agarre del fader, siempre >= 44 px
    int faderTrackWidth; // ancho visual del carril, >= 12 px
    int meterWidth;      // ancho del medidor de nivel
};

// WS-085: tamaño de texto, independiente de la densidad. Escala la tipografía (y con ella las alturas de línea); la
// altura de control nunca baja de la de la densidad. Pasos: Normal 1,0 / Grande 1,15 / Muy
// grande 1,3.
enum class TextScale
{
    Normal,
    Large,
    XLarge
};

constexpr float textScaleFactor(TextScale s) noexcept
{
    switch (s)
    {
    case TextScale::Normal:
        return 1.0f;
    case TextScale::Large:
        return 1.15f;
    case TextScale::XLarge:
        return 1.3f;
    }
    return 1.0f;
}

constexpr DensityMetrics baseMetricsFor(Density d) noexcept
{
    switch (d)
    {
    case Density::Compact:
        return {32, 8, 4, 13, 44, 12, 20};
    case Density::Normal:
        return {44, 12, 8, 14, 44, 12, 24};
    case Density::Touch:
        return {56, 16, 12, 16, 56, 16, 28};
    }
    return {44, 12, 8, 14, 44, 12, 24};
}

// WS-072 (ADR-0010, decisión 3): píxeles de em escalados por el tamaño de texto y redondeados (aritmética entera: 100,
// 115 o 130 %). Es la única fórmula de escala de la tipografía v2 (TypeScale.h) y de la altura de control.
constexpr int scaledEmPx(int emPx, TextScale s) noexcept
{
    const int pct = s == TextScale::Large ? 115 : (s == TextScale::XLarge ? 130 : 100);
    return (emPx * pct + 50) / 100;
}

/// Alto de línea de la v2: ceil(1,3 x em) (métrica hhea de IBM Plex).
constexpr int lineHeightForEm(int emPx) noexcept
{
    return (emPx * 13 + 9) / 10;
}

/// Em del cuerpo (`body`) por densidad con escala 1,0 (anexo B del ADR-0010): 13 / 14 / 15.
constexpr int bodyEmPx(Density d) noexcept
{
    return d == Density::Compact ? 13 : (d == Density::Normal ? 14 : 15);
}

// Métricas de una densidad con un tamaño de texto dado. Pura. Sólo cambia `fontHeight` (redondeado, heredado de la v1)
// y, si el texto escalado lo exigiera, `controlHeight`. WS-072: regla del ADR-0010 (sustituye a `2·fontHeight + 4` de
// WS-085): la altura de control es la mayor entre la de la densidad y la línea del cuerpo más 12 px. Normal y Táctil no
// cambian con ninguna escala; Compacto sube a 35 px con «Muy grande».
constexpr DensityMetrics metricsFor(Density d, TextScale s) noexcept
{
    auto m = baseMetricsFor(d);
    const float scaled = static_cast<float>(m.fontHeight) * textScaleFactor(s) + 0.5f;
    m.fontHeight = static_cast<int>(scaled);
    const int needed = lineHeightForEm(scaledEmPx(bodyEmPx(d), s)) + 12;
    if (needed > m.controlHeight)
        m.controlHeight = needed;
    return m;
}

// Tamaño de texto vigente de la app (estado de proceso, lo fija AppShell al arrancar y al cambiar Ajustes; hilo de
// mensajes). Las métricas de abajo lo leen, de modo que todo el layout y las fuentes escalan sin tocar cada vista.
inline TextScale& currentTextScaleRef() noexcept
{
    static TextScale value = TextScale::Normal;
    return value;
}
inline TextScale currentTextScale() noexcept
{
    return currentTextScaleRef();
}
inline void setCurrentTextScale(TextScale s) noexcept
{
    currentTextScaleRef() = s;
}

inline DensityMetrics metricsFor(Density d) noexcept
{
    return metricsFor(d, currentTextScale());
}

inline int controlHeight(Density d) noexcept
{
    return metricsFor(d).controlHeight;
}

// Objetivo táctil mínimo por densidad: 44 px en Normal, 56 px en Táctil (Compacto es sólo ratón).
inline int minTouchTarget(Density d) noexcept
{
    return metricsFor(d).controlHeight;
}

inline const char* densityName(Density d) noexcept
{
    switch (d)
    {
    case Density::Compact:
        return "compact";
    case Density::Normal:
        return "normal";
    case Density::Touch:
        return "touch";
    }
    return "normal";
}

inline const char* textScaleName(TextScale s) noexcept
{
    switch (s)
    {
    case TextScale::Normal:
        return "normal";
    case TextScale::Large:
        return "large";
    case TextScale::XLarge:
        return "xlarge";
    }
    return "normal";
}

/// Acepta el nombre ("normal|large|xlarge") o el factor ("1.0", "1.15", "1.3", también con coma).
inline std::optional<TextScale> textScaleFromName(std::string_view n) noexcept
{
    if (n == "normal" || n == "1" || n == "1.0" || n == "1,0")
        return TextScale::Normal;
    if (n == "large" || n == "1.15" || n == "1,15")
        return TextScale::Large;
    if (n == "xlarge" || n == "1.3" || n == "1,3" || n == "1.30")
        return TextScale::XLarge;
    return std::nullopt;
}

inline std::optional<Density> densityFromName(std::string_view n) noexcept
{
    if (n == "compact")
        return Density::Compact;
    if (n == "normal")
        return Density::Normal;
    if (n == "touch")
        return Density::Touch;
    return std::nullopt;
}
} // namespace backlinedsp::ui
