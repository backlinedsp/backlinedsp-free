#include "backlinedsp/ui/StateToggle.h"

namespace backlinedsp::ui
{
StateToggle::StateToggle(juce::String letter, ControlState activeState, juce::String accessibleName)
    : letter_(std::move(letter)), activeState_(activeState)
{
    setWantsKeyboardFocus(true);
    setTitle(accessibleName.isEmpty() ? letter_ : accessibleName);
}

void StateToggle::setActive(bool active)
{
    if (active_ == active)
        return;
    active_ = active;
    repaint();
    // WS-031: el estado marcado/no marcado se publica a los lectores de pantalla (Narrador, VoiceOver).
    if (auto* handler = getAccessibilityHandler())
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
}

void StateToggle::toggle()
{
    setActive(!active_);
    if (onToggle)
        onToggle(active_);
}

void StateToggle::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto state = active_ ? activeState_ : ControlState::Idle;
    const auto bounds = getLocalBounds().toFloat().reduced(1.0f);
    const float radius = theme().cornerRadius();

    g.setColour(t.stateFill(state));
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(active_ ? t.stateText(state) : t.outline());
    g.drawRoundedRectangle(bounds, radius, active_ ? theme().emphasisBorder() : theme().hairline());
    if (hasKeyboardFocus(false)) // WS-141: foco = anillo azul
        t.paintFocusRing(g, bounds, radius);

    g.setColour(t.stateText(state));
    g.setFont(t.uiFont(density(), active_));
    g.drawFittedText(letter_, getLocalBounds(), juce::Justification::centred, 1);
}

void StateToggle::mouseDown(const juce::MouseEvent& e)
{
    if (!e.mods.isPopupMenu())
        toggle();
}

bool StateToggle::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        toggle();
        return true;
    }
    return false;
}

namespace
{
// Rol "interruptor" con estado marcable: sin esto un lector de pantalla sólo oye "botón" y no sabe si M/S/B está
// activo.
class ToggleAccessibilityHandler final : public juce::AccessibilityHandler
{
public:
    ToggleAccessibilityHandler(StateToggle& toggle, std::function<void()> press)
        : juce::AccessibilityHandler(
              toggle, juce::AccessibilityRole::toggleButton,
              juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, std::move(press))),
          toggle_(toggle)
    {
    }

    juce::AccessibleState getCurrentState() const override
    {
        auto state = juce::AccessibilityHandler::getCurrentState().withCheckable();
        return toggle_.isActive() ? state.withChecked() : state;
    }

private:
    StateToggle& toggle_;
};
} // namespace

std::unique_ptr<juce::AccessibilityHandler> StateToggle::createAccessibilityHandler()
{
    return std::make_unique<ToggleAccessibilityHandler>(*this, [this] { toggle(); });
}
} // namespace backlinedsp::ui
