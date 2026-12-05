#pragma once

// Ocupa un puerto UDP en exclusiva mientras viva (tests de WS-025). Los sockets de JUCE activan SO_REUSEADDR, asi que
// otro socket de JUCE no basta para simular "puerto ocupado": en Windows este usa SO_EXCLUSIVEADDRUSE y en los demas
// sistemas un bind normal sin reutilizacion. Vive en su propia unidad de traduccion para no mezclar winsock2.h con las
// cabeceras de JUCE.

#include <cstdint>

namespace backlinedsp::testing
{
class UdpPortBlocker
{
public:
    UdpPortBlocker();
    ~UdpPortBlocker();
    UdpPortBlocker(const UdpPortBlocker&) = delete;
    UdpPortBlocker& operator=(const UdpPortBlocker&) = delete;

    /// Puerto ocupado; 0 si no se pudo reservar.
    [[nodiscard]] std::uint16_t port() const noexcept
    {
        return port_;
    }

private:
    std::intptr_t socket_ = -1;
    std::uint16_t port_ = 0;
};
} // namespace backlinedsp::testing
