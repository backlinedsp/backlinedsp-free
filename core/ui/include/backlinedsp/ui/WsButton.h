#pragma once

#include "backlinedsp/ui/WsComponent.h"

#include <functional>

namespace backlinedsp::ui
{
// Botón base. Acción principal con clic/toque/teclado; acción contextual con pulsación larga (500 ms) o clic derecho.
// Nada depende de hover: el estado "pulsado" se pinta mientras hay contacto.
class WsButton : public WsComponent, private juce::Timer
{
public:
    static constexpr int longPressMs = 500;

    explicit WsButton(juce::String text = {});

    void setText(const juce::String& text);
    const juce::String& text() const noexcept
    {
        return text_;
    }

    // Resalta el botón como seleccionado (p. ej. densidad activa). Se distingue por color y por borde.
    void setSelected(bool selected);
    bool isSelected() const noexcept
    {
        return selected_;
    }

    // Ancho ideal para el texto con la densidad actual.
    int idealWidth() const;

    std::function<void()> onClick;
    std::function<void()> onLongPress; // pulsación larga o clic derecho
    /// WS-081: se suelta el contacto tras una pulsación larga (la pulsación larga no dispara `onClick`). Sirve para las
    /// vistas previas que duran mientras se mantiene pulsado.
    std::function<void()> onLongPressEnd;
    /// WS-081: el ratón entra (true) o sale (false). Solo ratón: un dedo no pasa "por encima". Nada depende de esto.
    std::function<void(bool)> onHover;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseEnter(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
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
    void timerCallback() override;

    juce::String text_;
    bool selected_ = false;
    bool pressed_ = false;
    bool longPressFired_ = false;
};
} // namespace backlinedsp::ui
