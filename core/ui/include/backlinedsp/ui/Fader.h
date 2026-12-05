#pragma once

#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/WsComponent.h"

#include <functional>

namespace backlinedsp::ui
{
// Fader vertical en dB. Carril visual de >= 12 px; el componente mide >= 44 px de ancho (zona de agarre).
// Interacción: arrastrar, flechas arriba/abajo (1 dB, Mayús 0,1 dB), doble toque/clic o tecla Inicio = 0 dB.
class Fader : public WsComponent
{
public:
    explicit Fader(juce::String accessibleName = {});

    void setValueDb(float db, bool notify = false);
    float valueDb() const noexcept
    {
        return valueDb_;
    }

    // Ancho que debe darle el contenedor según densidad (zona de agarre).
    static int gripWidth(Density d) noexcept
    {
        return metricsFor(d).faderGripWidth;
    }

    std::function<void(float)> onValueChanged;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;
    void focusGained(FocusChangeType) override
    {
        repaint();
    }
    void focusLost(FocusChangeType) override
    {
        repaint();
    }

protected:
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    juce::Rectangle<float> trackBounds() const;
    int thumbHeight() const;
    void setFromY(float y);
    void commit(float db);

    float valueDb_ = 0.0f;
};
} // namespace backlinedsp::ui
