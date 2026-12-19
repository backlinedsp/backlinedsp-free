#pragma once

// Ocupa un puerto UDP en exclusiva mientras viva (tests de WS-025). Los sockets de JUCE activan SO_REUSEADDR, asi que
// otro socket de JUCE no basta para simular "puerto ocupado": en Windows este usa SO_EXCLUSIVEADDRUSE y en los demas
// sistemas un bind normal sin reutilizacion. Vive en su propia unidad de traduccion para no mezclar winsock2.h con las
// cabeceras de JUCE.

#include <cstdint>
#include <string>

namespace backlinedsp::testing
{
/// WS-367 (a): mientras viva, el OSC del producto enlaza su entrada en 127.0.0.1 en vez de en todas las interfaces
/// (variable `BACKLINEDSP_OSC_BIND_ADDRESS`, leída sólo por `Osc.cpp`). Enlazar en todas las interfaces hace saltar el
/// aviso del cortafuegos de Windows; un bloqueador en loopback sólo choca con un bind en loopback. Restaura el valor
/// anterior al destruirse.
class ScopedOscLoopbackBind
{
public:
    ScopedOscLoopbackBind();
    ~ScopedOscLoopbackBind();
    ScopedOscLoopbackBind(const ScopedOscLoopbackBind&) = delete;
    ScopedOscLoopbackBind& operator=(const ScopedOscLoopbackBind&) = delete;

private:
    bool hadPrevious_ = false;
    std::string previous_;
};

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
    ScopedOscLoopbackBind loopbackBind_; // el bloqueador va en loopback: el producto debe enlazar también en loopback
    std::intptr_t socket_ = -1;
    std::uint16_t port_ = 0;
};
} // namespace backlinedsp::testing
