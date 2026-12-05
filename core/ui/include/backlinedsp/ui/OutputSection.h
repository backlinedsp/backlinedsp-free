#pragma once

#include "backlinedsp/ui/BigMeter.h"
#include "backlinedsp/ui/rack/MeterHold.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <functional>
#include <memory>
#include <vector>

namespace backlinedsp::ui
{
/// Sección de salida del Rack v2 (WS-075, ADR-0010): columna fija a la derecha con un
/// medidor vertical por cada salida física en uso (punto `out` de `meters`), el pico retenido encima y el número de
/// salida debajo. Caben 8 medidores; con más sale una línea «+N salidas». No hay fader ni mute (no existe nodo máster):
/// lo dice el texto «Salida: control en el dispositivo». Un toque abre I/O, salvo con SHOW activo. No toca el motor.
/// @thread main
class OutputSection : public DesignComponent
{
public:
    OutputSection();

    /// Salidas físicas en uso (desde 1, ordenadas). Se dibujan como mucho 8.
    void setOutputs(std::vector<int> physical);
    /// Niveles por salida física (índice 0 = salida 1); lo que falta se ve a -inf. `nowMs` = reloj monótono (ms).
    void setLevels(const std::vector<MeterLevels>& byPhysical, std::int64_t nowMs);
    /// WS-143 / WS-146: banda (y de inicio y de fin, en coordenadas de la sección) de los medidores de las tiras de su
    /// fila. Los pozos de la salida empiezan en `top` (el pico retenido se sube sobre él) y los medidores acaban en
    /// `bottom`, de modo que pozo y etiqueta coinciden con los de las tiras. 0 / 0 = justo bajo la cabecera y sobre el
    /// pie.
    void setWellBand(int top, int bottom);
    /// Con SHOW activo el toque no abre I/O.
    void setLocked(bool locked);
    [[nodiscard]] bool locked() const noexcept
    {
        return locked_;
    }

    [[nodiscard]] int meterCount() const noexcept
    {
        return static_cast<int>(meters_.size());
    }
    [[nodiscard]] int hiddenCount() const noexcept
    {
        return hidden_;
    }
    [[nodiscard]] BigMeter* meter(int index) noexcept
    {
        return index >= 0 && index < meterCount() ? meters_[static_cast<std::size_t>(index)].get() : nullptr;
    }
    [[nodiscard]] const std::vector<int>& outputs() const noexcept
    {
        return outputs_;
    }

    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }
    /// Lo que hace un toque: abre I/O (salvo con SHOW activo).
    void activate();

    std::function<void()> onOpenIo;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseUp(const juce::MouseEvent&) override;

protected:
    void styleChanged() override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    juce::Rectangle<int> footerBounds() const;

    std::vector<int> outputs_;
    int hidden_ = 0;
    bool locked_ = false;
    std::vector<std::unique_ptr<BigMeter>> meters_;
    std::vector<MeterHold> holds_;
    juce::Rectangle<int> headerArea_;
    juce::Rectangle<int> hiddenArea_;
    int wellTop_ = 0;
    int wellBottom_ = 0;
};
} // namespace backlinedsp::ui
