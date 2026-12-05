#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

// WS-072 / WS-140: formato único de valores de la interfaz, puro (sin JUCE). Coma decimal, menos tipográfico (U+2212),
// «+» en lo positivo cuando se pide, espacio antes de la unidad y «−∞» en silencio. Es el ÚNICO sitio donde se formatea
// un dB, un Hz, un ms o un % para la app; el texto de valores que devuelve un plugin no pasa por aquí.
namespace backlinedsp::ui
{
inline constexpr const char* kMinusSign = "\xe2\x88\x92";                // U+2212
inline constexpr const char* kInfinityText = "\xe2\x88\x92\xe2\x88\x9e"; // −∞

/// Un número con coma decimal y menos U+2212. `plus` antepone «+» a lo positivo y al cero. Nunca da un cero negativo.
[[nodiscard]] inline std::string formatNumberText(double value, int decimals = 1, bool plus = false)
{
    char buf[48];
    // Redondeo «hacia fuera» (62,5 -> 63), no el del printf (par más cercano).
    const double scale = std::pow(10.0, std::max(decimals, 0));
    std::snprintf(buf, sizeof buf, "%.*f", std::max(decimals, 0), std::round(std::fabs(value) * scale) / scale);
    std::string digits = buf;
    for (auto& c : digits)
        if (c == '.')
            c = ',';
    const bool zero = digits.find_first_not_of("0,") == std::string::npos;
    if (value < 0.0 && !zero)
        return kMinusSign + digits;
    return (plus ? "+" : "") + digits;
}

/// Como `formatNumberText` pero sin ceros decimales sobrantes: 48 -> «48», 44,10 -> «44,1», 5,0 -> «5».
[[nodiscard]] inline std::string formatNumberTrimText(double value, int decimals = 1, bool plus = false)
{
    std::string text = formatNumberText(value, decimals, plus);
    if (const auto comma = text.find(','); comma != std::string::npos)
    {
        while (text.back() == '0')
            text.pop_back();
        if (text.back() == ',')
            text.pop_back();
    }
    return text;
}

/// Un valor en dB sin unidad. `plus` antepone «+» a lo positivo. Por debajo de -60 dB (o NaN) da «−∞».
[[nodiscard]] inline std::string formatDbText(double db, int decimals = 1, bool plus = false)
{
    if (!(db == db) || db <= -60.0)
        return kInfinityText;
    return formatNumberText(db, decimals, plus);
}

/// Un valor en dB con su unidad: «−3,0 dB», «+0,0 dB», «−∞ dB». Es el texto de ganancia de todas las vistas.
[[nodiscard]] inline std::string formatDbUnitText(double db, int decimals = 1, bool plus = true)
{
    return formatDbText(db, decimals, plus) + " dB";
}

/// Frecuencia: «112 Hz» por debajo de 1000 y «3,10 kHz» desde ahí.
[[nodiscard]] inline std::string formatHzText(double hz)
{
    if (!(hz == hz))
        return "-";
    if (std::round(std::fabs(hz)) >= 1000.0) // 999,7 Hz redondea a 1000: «1,00 kHz», no «1000 Hz»
        return formatNumberText(hz / 1000.0, 2) + " kHz";
    return formatNumberText(hz, 0) + " Hz";
}

/// Frecuencia de muestreo: «48 kHz», «44,1 kHz» (una décima, sin «,0»).
[[nodiscard]] inline std::string formatSampleRateText(double hz)
{
    std::string text = formatNumberText(hz / 1000.0, 1);
    if (text.size() > 2 && text.compare(text.size() - 2, 2, ",0") == 0)
        text.erase(text.size() - 2);
    return text + " kHz";
}

/// Tiempo en milisegundos con una décima: «2,7 ms».
[[nodiscard]] inline std::string formatMsValueText(double ms, int decimals = 1)
{
    return formatNumberText(ms, decimals) + " ms";
}

/// Porcentaje de una fracción 0..1: «50 %».
[[nodiscard]] inline std::string formatPercentText(double fraction, int decimals = 0)
{
    return formatNumberText(fraction * 100.0, decimals) + " %";
}
} // namespace backlinedsp::ui
