#include "backlinedsp/ui/WsButton.h"

namespace backlinedsp::ui
{
WsButton::WsButton(juce::String text) : text_(std::move(text))
{
    setWantsKeyboardFocus(true);
    setTitle(text_);
}

void WsButton::setText(const juce::String& text)
{
    text_ = text;
    setTitle(text);
    repaint();
}

void WsButton::setSelected(bool selected)
{
    if (selected_ == selected)
        return;
    selected_ = selected;
    repaint();
}

int WsButton::idealWidth() const
{
    const auto font = theme().uiFont(density());
    return juce::GlyphArrangement::getStringWidthInt(font, text_) + 2 * spacing::l;
}

void WsButton::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto state = selected_ ? ControlState::Selected : ControlState::Idle;
    auto fill = t.stateFill(state);
    if (pressed_)
        fill = fill.brighter(0.25f);

    const auto bounds = getLocalBounds().toFloat().reduced(1.0f);
    g.setColour(fill);
    g.fillRoundedRectangle(bounds, theme().cornerRadius());

    // Borde: más grueso si está seleccionado o con foco de teclado (no se codifica sólo por color).
    g.setColour(t.outline());
    g.drawRoundedRectangle(bounds, theme().cornerRadius(), selected_ ? theme().emphasisBorder() : theme().hairline());
    if (hasKeyboardFocus(false)) // WS-141: foco = anillo azul, distinto del relleno ámbar de «seleccionado»
        t.paintFocusRing(g, bounds, theme().cornerRadius());

    g.setColour(t.stateText(state));
    g.setFont(t.uiFont(density(), selected_));
    g.drawFittedText(text_, getLocalBounds().reduced(spacing::s, 0), juce::Justification::centred, 1);
}

void WsButton::mouseDown(const juce::MouseEvent& e)
{
    longPressFired_ = false;
    if (e.mods.isPopupMenu())
    {
        longPressFired_ = true;
        if (onLongPress)
            onLongPress();
        return;
    }
    pressed_ = true;
    repaint();
    if (onLongPress)
        startTimer(longPressMs);
}

void WsButton::mouseDrag(const juce::MouseEvent& e)
{
    if (!getLocalBounds().contains(e.getPosition()) && pressed_)
    {
        pressed_ = false;
        stopTimer();
        repaint();
    }
}

void WsButton::mouseEnter(const juce::MouseEvent& e)
{
    if (onHover && e.source.isMouse())
        onHover(true);
}

void WsButton::mouseExit(const juce::MouseEvent& e)
{
    if (onHover && e.source.isMouse())
        onHover(false);
}

void WsButton::mouseUp(const juce::MouseEvent& e)
{
    stopTimer();
    const bool wasPressed = pressed_;
    pressed_ = false;
    repaint();
    if (longPressFired_ && onLongPressEnd)
        onLongPressEnd();
    if (wasPressed && !longPressFired_ && getLocalBounds().contains(e.getPosition()) && onClick)
        onClick();
}

bool WsButton::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        if (onClick)
            onClick();
        return true;
    }
    return false;
}

void WsButton::timerCallback()
{
    stopTimer();
    if (!pressed_)
        return;
    longPressFired_ = true;
    pressed_ = false;
    repaint();
    if (onLongPress)
        onLongPress();
}

std::unique_ptr<juce::AccessibilityHandler> WsButton::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press,
                                               [this]
                                               {
                                                   if (onClick)
                                                       onClick();
                                               }));
}
} // namespace backlinedsp::ui
