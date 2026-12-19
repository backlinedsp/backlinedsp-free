#pragma once

// WS-367 (a): dirección en la que el OSC enlaza su entrada UDP. Función pura, sin sockets.

#include <cstdint>
#include <string>
#include <string_view>

namespace backlinedsp
{
/// ¿Es `text` una IPv4 en notación de puntos (cuatro números 0-255)? Sin espacios ni ceros de más raros.
[[nodiscard]] inline bool isIpv4Literal(std::string_view text) noexcept
{
    int parts = 0;
    std::size_t i = 0;
    while (i <= text.size())
    {
        std::size_t digits = 0;
        int value = 0;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9')
        {
            value = value * 10 + (text[i] - '0');
            ++digits;
            ++i;
            if (digits > 3)
                return false;
        }
        if (digits == 0 || value > 255 || (digits > 1 && text[i - digits] == '0')) // sin ceros a la izquierda
            return false;
        ++parts;
        if (i == text.size())
            break;
        if (text[i] != '.')
            return false;
        ++i;
    }
    return parts == 4;
}

/// Dirección de enlace de la entrada OSC: `""` = todas las interfaces (JUCE). Con puerto 0 (efímero, tests) sólo
/// loopback. `override` es el valor de `BACKLINEDSP_OSC_BIND_ADDRESS`: costura de diagnóstico y de tests; vacío o que
/// no sea una IPv4 válida se ignora (nunca deja el OSC sin abrir por un valor raro).
[[nodiscard]] inline std::string oscBindAddress(std::uint16_t inPort, std::string_view override)
{
    if (isIpv4Literal(override))
        return std::string(override);
    return inPort == 0 ? "127.0.0.1" : "";
}
} // namespace backlinedsp
