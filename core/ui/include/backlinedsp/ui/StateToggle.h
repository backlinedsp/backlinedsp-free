#pragma once

#include "backlinedsp/ui/WsComponent.h"

#include <functional>

namespace backlinedsp::ui
{
// Toggle de estado (M / S / B / SF). Activo: color del estado + letra en negrita + borde grueso, es decir,
// nunca se informa sólo por color.
class StateToggle : public WsComponent
{
public:
    StateToggle(juce::String letter, ControlState activeState, juce::String accessibleName = {});

    void setActive(bool active);
    bool isActive() const noexcept
    {
        return active_;
    }

    std::function<void(bool)> onToggle;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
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
    void toggle();

    juce::String letter_;
    ControlState activeState_;
    bool active_ = false;
};
} // namespace backlinedsp::ui
