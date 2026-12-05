#pragma once

// Arranque de JUCE para programas de consola y tests (WS-010): crea el MessageManager en el hilo que construye el
// objeto (ese hilo pasa a ser "main" en el sentido de ADR-0005) y permite despachar mensajes un tiempo, que es lo que
// necesitan los temporizadores de AudioEngine y los avisos de cambio de dispositivo. La app usa JUCEApplication y no
// lo necesita. Sin JUCE en la cabecera. No es API pública.

#include <memory>

namespace backlinedsp::audio_detail
{
/// @thread main (el hilo que lo crea) @owner el llamante @blocking ver métodos
class ScopedJuceRuntime
{
public:
    /// @thread main @owner inicializa JUCE (COM/OLE en Windows) @blocking no
    ScopedJuceRuntime();
    ~ScopedJuceRuntime();

    ScopedJuceRuntime(const ScopedJuceRuntime&) = delete;
    ScopedJuceRuntime& operator=(const ScopedJuceRuntime&) = delete;

    /// Despacha mensajes de JUCE durante `milliseconds`. @thread main @owner sin transferencia
    /// @blocking sí (el tiempo pedido)
    void runFor(int milliseconds);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace backlinedsp::audio_detail
