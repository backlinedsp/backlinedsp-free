#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <functional>

namespace backlinedsp::ui
{
/// WS-277 (a): registro único del proceso de la última rueda del ratón (hora y número de orden), para la salvaguarda de
/// los faders: sólo se quedan la rueda si el evento anterior fue suyo o llegó hace tiempo, de modo que desplazar el
/// Rack con el puntero pasando por encima de un fader nunca lo mueve. Es un `MouseListener` global del escritorio
/// (JUCE llama antes al componente que a los oyentes globales: el fader ve siempre el evento anterior). Sólo apunta una
/// hora y un contador: no asigna memoria en el camino. @thread main
class WheelLatch final : public juce::MouseListener, public juce::DeletedAtShutdown
{
public:
    WheelLatch();
    ~WheelLatch() override;
    JUCE_DECLARE_SINGLETON(WheelLatch, false)

    struct Last
    {
        bool has = false;
        std::int64_t ms = 0;
        std::uint64_t seq = 0;
    };

    /// Instala el oyente global si no lo estaba (lo llama el constructor de cada fader).
    static void ensureInstalled();
    /// Hora en milisegundos. Con reloj inyectado (sólo tests) es la de éste.
    [[nodiscard]] static std::int64_t nowMs();
    static void setClockForTesting(std::function<std::int64_t()> clock);

    [[nodiscard]] Last last() const noexcept
    {
        return last_;
    }
    /// Lo que hace el oyente global con cada rueda; los tests lo llaman para imitar el orden de JUCE (después de que el
    /// componente haya atendido el evento).
    void noteWheel() noexcept;
    void resetForTesting() noexcept;

    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override
    {
        noteWheel();
    }

private:
    Last last_;
    bool installed_ = false;
};
} // namespace backlinedsp::ui
