#include "backlinedsp/ui/HoldButton.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
int textWidthOf(const juce::Font& f, const juce::String& s)
{
    return juce::GlyphArrangement::getStringWidthInt(f, s);
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// HoldButton
// ---------------------------------------------------------------------------------------------------------------------
void HoldButton::setText(const juce::String& text)
{
    text_ = text;
    repaint();
}

void HoldButton::setIcon(Icon icon)
{
    icon_ = icon;
    repaint();
}

void HoldButton::setActive(bool active)
{
    if (active_ == active)
        return;
    active_ = active;
    repaint();
}

void HoldButton::setAccentTone(bool accent)
{
    if (accentTone_ == accent)
        return;
    accentTone_ = accent;
    repaint();
}

void HoldButton::setOutlined(bool outlined)
{
    if (outlined_ == outlined)
        return;
    outlined_ = outlined;
    repaint();
}

void HoldButton::setPaintHeld(bool paintHeld)
{
    if (paintHeld_ == paintHeld)
        return;
    paintHeld_ = paintHeld;
    repaint();
}

void HoldButton::setLatching(bool latching)
{
    if (latching_ == latching)
        return;
    release();
    latching_ = latching;
}

std::int64_t HoldButton::nowMs() const
{
    return clock ? clock() : static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
}

// WS-229 (c): el contacto que pulsó termina (mouseUp, vigilante o movimiento sin botón): corto fija, largo suelta.
void HoldButton::finishPointerPress()
{
    if (!pending_)
        return;
    pending_ = false;
    if (held_ && nowMs() - downAt_ < kLongPressMs)
    {
        latched_ = true;
        cause_ = Cause::None; // fijo: ya no depende de ninguna causa física
        pointer_.reset();
        repaint();
    }
    else
        release();
}

void HoldButton::setShowText(bool show)
{
    if (showText_ == show)
        return;
    showText_ = show;
    repaint();
}

int HoldButton::idealWidth() const
{
    const int side = std::clamp(metrics().ctl / 2, 16, 24);
    const int pad = metrics().gap + 4;
    return std::max(metrics().ctl, 2 * pad + side + metrics().gap + textWidthOf(font(TypeRole::BodyStrong), text_));
}

void HoldButton::press()
{
    if (held_ || !isEnabled())
        return;
    held_ = true;
    repaint();
    watch_.startTimer(250);
    if (onPress)
        onPress();
}

bool HoldButton::pressCauseActive() const
{
    if (cause_ == Cause::None)
        return true;
    if (causeProbe)
        return causeProbe();
    if (cause_ == Cause::Key)
        return juce::KeyPress::isKeyCurrentlyDown(causeKey_);
    if (pointer_.has_value() && pointerCheckFor(pointer_->getType()) == PointerCheck::InputSource)
        return pointer_->isDragging(); // dedo o lápiz: el contacto de esa fuente
    return juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown(); // ratón: sólo el botón físico
}

HoldButton::PointerCheck HoldButton::pointerCheckFor(juce::MouseInputSource::InputSourceType type) noexcept
{
    return type == juce::MouseInputSource::InputSourceType::mouse ? PointerCheck::PhysicalButton
                                                                  : PointerCheck::InputSource;
}

void HoldButton::release()
{
    if (!held_)
        return;
    held_ = false;
    latched_ = false;
    pending_ = false;
    offOnUp_ = false;
    heldByKey_ = false;
    cause_ = Cause::None;
    pointer_.reset();
    watch_.stopTimer();
    repaint();
    if (onRelease)
        onRelease();
}

void HoldButton::mouseDown(const juce::MouseEvent& e)
{
    if (latching_)
    {
        if (held_ && latched_)
        {
            offOnUp_ = true; // otro toque: apaga al soltar
            return;
        }
        if (held_) // pulsado por la API: no se pisa
            return;
        cause_ = Cause::Pointer;
        pointer_ = e.source;
        pending_ = true;
        downAt_ = nowMs();
        press();
        if (!held_) // deshabilitado
            pending_ = false;
        return;
    }
    heldByKey_ = false;
    if (!held_)
    {
        cause_ = Cause::Pointer;
        pointer_ = e.source;
    }
    press();
}

void HoldButton::mouseUp(const juce::MouseEvent&)
{
    if (latching_)
    {
        if (offOnUp_)
            release();
        else
            finishPointerPress();
        return;
    }
    release();
}

bool HoldButton::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        if (latching_)
        {
            if (!keyDownSeen_) // el auto-repetir de la tecla no alterna otra vez
            {
                keyDownSeen_ = true;
                if (held_)
                    release();
                else
                {
                    cause_ = Cause::None;
                    press();
                    latched_ = held_;
                }
            }
            return true;
        }
        if (!held_)
        {
            heldByKey_ = true;
            cause_ = Cause::Key;
            causeKey_ = key.getKeyCode();
            press();
        }
        return true;
    }
    return false;
}

bool HoldButton::keyStateChanged(bool)
{
    if (latching_)
    {
        if (!juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::spaceKey) &&
            !juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::returnKey))
            keyDownSeen_ = false;
        return false;
    }
    if (held_ && heldByKey_ && !juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::spaceKey) &&
        !juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::returnKey))
    {
        release();
        return true;
    }
    return false;
}

void HoldButton::visibilityChanged()
{
    if (!isShowing())
        release();
}

void HoldButton::enablementChanged()
{
    if (!isEnabled())
        release();
    repaint();
}

void HoldButton::focusLost(FocusChangeType)
{
    if (!latching_ || pending_) // fijo, perder el foco no lo apaga (WS-229 c); momentáneo sí
        release();              // con tecla, ratón o dedo: perder el foco suelta (WS-219 b3)
    repaint();
}

void HoldButton::mouseMove(const juce::MouseEvent& e)
{
    // el puntero ya no está capturado (se perdió el mouseUp): un movimiento sin botón pulsado suelta
    if (!e.source.canHover())
        return; // en una pantalla táctil no hay movimientos sin contacto: lo decide el vigilante de la causa
    if (held_ && !heldByKey_ && !e.mods.isAnyMouseButtonDown())
    {
        if (latching_)
            finishPointerPress();
        else
            release();
    }
}

void HoldButton::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto& m = metrics();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(m.radiusCard);
    const bool on = (paintHeld_ && held_) || active_;
    const float alpha = isEnabled() ? 1.0f : 0.45f;
    const auto tone = accentTone_ ? t.accent : t.bypass;
    const auto toneInk = accentTone_ ? t.onAccent : t.onBypass;
    g.setColour(colour(on ? tone : t.surface3).withMultipliedAlpha(alpha));
    g.fillRoundedRectangle(bounds, radius);
    const bool ring = outlined_ && !on; // WS-219 (c): lo mantiene otro cliente
    g.setColour(colour(on || ring ? tone : t.line).withMultipliedAlpha(alpha));
    g.drawRoundedRectangle(bounds.reduced(on || ring ? 1.0f : 0.5f), radius, on || ring ? 2.0f : 1.0f);
    const auto ink = colour(on ? toneInk : (ring ? tone : t.fg)).withMultipliedAlpha(alpha);
    const int side = std::clamp(m.ctl / 2, 16, 24);
    const auto f = font(TypeRole::BodyStrong);
    const int tw = showText_ ? std::min(textWidthOf(f, text_), getWidth() - 2 * (m.gap + 4) - side - m.gap) : 0;
    const int total = side + m.gap + std::max(0, tw);
    int x = (getWidth() - (showText_ ? total : side)) / 2;
    drawIcon(g, icon_,
             juce::Rectangle<float>(static_cast<float>(x),
                                    (static_cast<float>(getHeight()) - static_cast<float>(side)) * 0.5f,
                                    static_cast<float>(side), static_cast<float>(side)),
             ink);
    g.setColour(ink);
    g.setFont(f);
    g.drawText(text_, x + side + m.gap, 0, std::max(0, tw), getHeight(), juce::Justification::centredLeft, true);
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds, radius);
}

std::unique_ptr<juce::AccessibilityHandler> HoldButton::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(*this, juce::AccessibilityRole::button);
}
} // namespace backlinedsp::ui
