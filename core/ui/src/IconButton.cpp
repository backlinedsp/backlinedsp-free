#include "backlinedsp/ui/IconButton.h"

#include <algorithm>

namespace backlinedsp::ui
{
void IconButton::setIcon(Icon icon)
{
    icon_ = icon;
    repaint();
}

void IconButton::setText(const juce::String& text)
{
    text_ = text;
    repaint();
}

void IconButton::setIconTrailing(bool trailing)
{
    trailing_ = trailing;
    repaint();
}

void IconButton::setNoIcon(bool noIcon)
{
    noIcon_ = noIcon;
    repaint();
}

void IconButton::setTabStyle(bool tab)
{
    tab_ = tab;
    repaint();
}

void IconButton::setToggleable(bool toggleable)
{
    toggleable_ = toggleable;
}

void IconButton::setToggled(bool toggled)
{
    if (toggled_ == toggled)
        return;
    toggled_ = toggled;
    repaint();
    if (auto* handler = getAccessibilityHandler())
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
}

void IconButton::setTone(ButtonTone tone)
{
    tone_ = tone;
    repaint();
}

void IconButton::setAccessibleName(const juce::String& name)
{
    setTitle(name);
}

int IconButton::iconSide() const
{
    // 16 px en Compacto, 22 en Normal y 24 en Táctil: el icono respira dentro del objetivo de `ctl`.
    return std::clamp(metrics().ctl / 2, 16, 24);
}

int IconButton::idealWidth() const
{
    if (text_.isEmpty())
        return metrics().ctl;
    const int pad = metrics().gap + 4;
    if (tab_)
        return std::max(metrics().ctl, metrics().gap + iconSide() + metrics().gap / 2 +
                                           textWidth(consoleFont(ConsoleRole::ModeLabel), text_.toUpperCase()));
    if (noIcon_)
        return std::max(metrics().ctl, 2 * pad + textWidth(font(TypeRole::BodyStrong), text_));
    return std::max(metrics().ctl, 2 * pad + iconSide() + metrics().gap + textWidth(font(TypeRole::BodyStrong), text_));
}

bool IconButton::contentFits() const
{
    return text_.isEmpty() || getWidth() >= idealWidth();
}

void IconButton::paint(juce::Graphics& g)
{
    if (tab_)
    {
        paintTab(g);
        return;
    }
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    const bool on = toggled_ || tone_ == ButtonTone::Accent;
    const bool enabled = isEnabled();

    std::uint32_t fill = t.surface3;
    std::uint32_t ink = t.fg;
    if (on)
    {
        switch (tone_)
        {
        case ButtonTone::Bypass:
            fill = t.bypass;
            ink = t.onBypass;
            break;
        case ButtonTone::Danger:
            fill = t.dangerFill;
            ink = t.onDanger;
            break;
        case ButtonTone::Neutral:
        case ButtonTone::Accent:
            fill = t.accent;
            ink = t.onAccent;
            break;
        }
    }
    if (pressed_ && !on)
        fill = t.surface2;
    const float alpha = enabled ? 1.0f : 0.45f;

    g.setColour(colour(fill).withMultipliedAlpha(alpha));
    g.fillRoundedRectangle(bounds, radius);
    if (!on)
    {
        const float w = static_cast<float>(std::max(1, finish().controlBorderPx));
        g.setColour(colour(controlBorder()).withMultipliedAlpha(alpha));
        g.drawRoundedRectangle(bounds.reduced(w * 0.5f), radius, w);
        paintRelief(g, bounds, radius);
    }

    const int side = noIcon_ ? 0 : iconSide();
    const int gapToText = side > 0 ? metrics().gap : 0;
    const auto font_ = font(on ? TypeRole::BodyStrong : TypeRole::Body);
    const int tw =
        text_.isEmpty()
            ? 0
            : std::max(0, std::min(textWidth(font_, text_), getWidth() - 2 * (metrics().gap + 4) - side - gapToText));
    const int total = side + (tw > 0 ? gapToText + tw : 0);
    int x = (getWidth() - total) / 2;
    const auto inkColour = colour(ink).withMultipliedAlpha(alpha);
    const auto iconBox = [&](int ix)
    {
        return juce::Rectangle<float>(static_cast<float>(ix),
                                      (static_cast<float>(getHeight()) - static_cast<float>(side)) * 0.5f,
                                      static_cast<float>(side), static_cast<float>(side));
    };
    const auto drawText = [&](int tx)
    {
        g.setColour(inkColour);
        g.setFont(font_);
        g.drawText(text_, tx, 0, tw, getHeight(), juce::Justification::centredLeft, true);
    };
    if (tw > 0 && trailing_ && side > 0)
    {
        drawText(x);
        drawIcon(g, icon_, iconBox(x + tw + metrics().gap), inkColour);
    }
    else
    {
        if (side > 0)
            drawIcon(g, icon_, iconBox(x), inkColour);
        if (tw > 0)
            drawText(x + side + gapToText);
    }
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds, radius);
}

void IconButton::paintTab(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const float alpha = isEnabled() ? 1.0f : 0.45f;
    if (toggled_ || pressed_)
    {
        g.setColour(colour(t.surface2).withMultipliedAlpha(alpha));
        g.fillRect(bounds);
    }
    if (toggled_)
    {
        g.setColour(colour(t.accent).withMultipliedAlpha(alpha));
        g.fillRect(juce::Rectangle<float>(bounds.getX(), bounds.getBottom() - 3.0f, bounds.getWidth(), 3.0f));
    }
    const auto inkColour = colour(toggled_ ? t.fg : t.fg3).withMultipliedAlpha(alpha);
    const auto font_ = consoleFont(ConsoleRole::ModeLabel);
    const auto label = text_.toUpperCase();
    const int side = noIcon_ ? 0 : iconSide();
    const int gapToText = side > 0 && label.isNotEmpty() ? metrics().gap / 2 : 0;
    const int tw = label.isEmpty()
                       ? 0
                       : std::max(0, std::min(textWidth(font_, label), getWidth() - metrics().gap - side - gapToText));
    const int x = (getWidth() - (side + gapToText + tw)) / 2;
    if (side > 0)
        drawIcon(g, icon_,
                 juce::Rectangle<float>(static_cast<float>(x),
                                        (static_cast<float>(getHeight()) - static_cast<float>(side)) * 0.5f,
                                        static_cast<float>(side), static_cast<float>(side)),
                 inkColour);
    if (tw > 0)
    {
        g.setColour(inkColour);
        g.setFont(font_);
        g.drawText(label, x + side + gapToText, 0, tw, getHeight(), juce::Justification::centredLeft, true);
    }
    if (hasKeyboardFocus(false))
        paintFocusRing(g, getLocalBounds().toFloat(), 0.0f);
}

void IconButton::activate()
{
    if (!isEnabled())
        return;
    if (toggleable_)
        setToggled(!toggled_);
    if (onClick)
        onClick();
}

void IconButton::mouseDown(const juce::MouseEvent& e)
{
    if (!isEnabled())
        return;
    if (e.mods.isPopupMenu())
    {
        longPressFired_ = true;
        if (onLongPress)
            onLongPress();
        return;
    }
    pressed_ = true;
    longPressFired_ = false;
    if (onLongPress)
        startTimer(timing::longPressMs);
    repaint();
}

void IconButton::mouseDrag(const juce::MouseEvent& e)
{
    if (pressed_ && !getLocalBounds().contains(e.getPosition()))
    {
        pressed_ = false;
        stopTimer();
        repaint();
    }
}

void IconButton::mouseEnter(const juce::MouseEvent& e)
{
    if (onHover && e.source.isMouse())
        onHover(true);
}

void IconButton::mouseExit(const juce::MouseEvent& e)
{
    if (onHover && e.source.isMouse())
        onHover(false);
}

void IconButton::mouseUp(const juce::MouseEvent& e)
{
    stopTimer();
    const bool endLong = longPressFired_;
    const bool fire = pressed_ && !longPressFired_ && getLocalBounds().contains(e.getPosition());
    pressed_ = false;
    repaint();
    if (endLong && onLongPressEnd)
        onLongPressEnd();
    if (fire)
        activate();
}

void IconButton::timerCallback()
{
    stopTimer();
    if (pressed_ && !longPressFired_)
    {
        longPressFired_ = true;
        pressed_ = false;
        repaint();
        if (onLongPress)
            onLongPress();
    }
}

bool IconButton::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        activate();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> IconButton::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, toggleable_ ? juce::AccessibilityRole::toggleButton : juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, [this] { activate(); }));
}
} // namespace backlinedsp::ui
