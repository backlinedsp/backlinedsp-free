#include "backlinedsp/ui/ConfirmButton.h"

#include <algorithm>

namespace backlinedsp::ui
{
ConfirmButton::ConfirmButton(juce::String text, bool allowDoubleTap, juce::String accessibleName)
    : text_(std::move(text)), gesture_(allowDoubleTap)
{
    setWantsKeyboardFocus(true);
    setTitle(accessibleName.isEmpty() ? text_ : accessibleName);
}

std::int64_t ConfirmButton::now()
{
    return static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
}

void ConfirmButton::setText(const juce::String& text)
{
    if (text_ == text)
        return;
    text_ = text;
    repaint();
}

void ConfirmButton::setArmedText(const juce::String& text)
{
    armedText_ = text;
}

void ConfirmButton::setLook(Look look)
{
    look_ = look;
    repaint();
}

void ConfirmButton::setDesignStyle(ThemeMode mode, Density density, TextScale scale)
{
    design_ = true;
    mode_ = mode;
    designDensity_ = density;
    scale_ = scale;
    tokens_ = tokensFor(mode);
    finish_ = finishFor(mode);
    lm_ = layoutForTheme(mode, density, scale);
    FontRegistry::instance().ensureLoaded();
    repaint();
}

void ConfirmButton::setIcon(std::optional<Icon> icon)
{
    icon_ = icon;
    repaint();
}

int ConfirmButton::idealWidthV2() const
{
    const auto font = FontRegistry::instance().consoleFont(ConsoleRole::ButtonCaps, designDensity_, scale_);
    const int side = std::clamp(lm_.ctl / 2, 16, 24);
    const int pad = lm_.gap + 4;
    const int text = juce::GlyphArrangement::getStringWidthInt(font, text_);
    return std::max(lm_.ctl, 2 * pad + (icon_ ? side + lm_.gap : 0) + text);
}

void ConfirmButton::setActivateOnTap(bool activateOnTap)
{
    activateOnTap_ = activateOnTap;
}

void ConfirmButton::setLatched(bool latched)
{
    if (latched_ == latched)
        return;
    latched_ = latched;
    gesture_.cancel();
    stopTimer();
    repaint();
    if (auto* handler = getAccessibilityHandler())
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
}

void ConfirmButton::setBlocked(bool blocked)
{
    if (blocked_ == blocked)
        return;
    blocked_ = blocked;
    setAlpha(blocked ? 0.45f : 1.0f);
}

bool ConfirmButton::isArmed() const
{
    return gesture_.armed(now());
}

void ConfirmButton::pressAt(std::int64_t nowMs)
{
    if (blocked_)
    {
        swallowRelease_ = true;
        if (onBlocked)
            onBlocked();
        return;
    }
    if (activateOnTap_ && !latched_)
    {
        swallowRelease_ = true;
        if (onActivate)
            onActivate();
        return;
    }
    swallowRelease_ = false;
    gesture_.press(nowMs);
    startTimerHz(25);
    repaint();
}

void ConfirmButton::tickAt(std::int64_t nowMs)
{
    if (gesture_.tick(nowMs) == ConfirmGesture::Outcome::Confirmed)
    {
        stopTimer();
        if (onConfirmed)
            onConfirmed();
    }
    else if (!gesture_.holding() && !gesture_.armed(nowMs))
        stopTimer();
    repaint();
}

void ConfirmButton::releaseAt(std::int64_t nowMs)
{
    if (swallowRelease_)
    {
        swallowRelease_ = false;
        return;
    }
    const bool wasHolding = gesture_.holding();
    const auto outcome = gesture_.release(nowMs);
    // Toque corto sin doble toque (borrar): avisa de que hay que mantener pulsado.
    if (outcome == ConfirmGesture::Outcome::None && wasHolding && onArmed)
        onArmed();
    if (outcome == ConfirmGesture::Outcome::Confirmed)
    {
        stopTimer();
        if (onConfirmed)
            onConfirmed();
    }
    else if (outcome == ConfirmGesture::Outcome::Armed && onArmed)
        onArmed();
    repaint();
}

void ConfirmButton::timerCallback()
{
    tickAt(now());
}

void ConfirmButton::mouseDown(const juce::MouseEvent& e)
{
    if (!e.mods.isPopupMenu())
        pressAt(now());
}

void ConfirmButton::mouseUp(const juce::MouseEvent&)
{
    releaseAt(now());
}

bool ConfirmButton::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        // Teclado de escritorio: Intro/Espacio equivale a un toque; para confirmar se repite dentro de la ventana.
        pressAt(now());
        releaseAt(now());
        return true;
    }
    return false;
}

void ConfirmButton::accessibilityPress()
{
    // Un lector de pantalla ya exige una activación deliberada: equivale al gesto completo.
    if (blocked_)
    {
        if (onBlocked)
            onBlocked();
    }
    else if (activateOnTap_ && !latched_)
    {
        if (onActivate)
            onActivate();
    }
    else if (onConfirmed)
        onConfirmed();
}

void ConfirmButton::paintV2(juce::Graphics& g)
{
    const auto col = [](std::uint32_t argb) { return juce::Colour(static_cast<juce::uint32>(argb)); };
    const auto& t = tokens_;
    const auto t0 = now();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(lm_.radiusCard);
    const bool armed = gesture_.armed(t0);

    // Apagado: superficie de control. Encendido: SHOW usa `lock`; el pánico invierte (blanco con texto y borde rojos).
    std::uint32_t fill = t.surface3, ink = t.fg, border = finish_.controlBorderStrong ? t.lineStrong : t.line;
    float borderWidth = static_cast<float>(std::max(1, finish_.controlBorderPx));
    if (look_ == Look::Danger)
    {
        fill = t.dangerFill;
        ink = t.onDanger;
        border = t.dangerFill;
    }
    else if (look_ == Look::Panic)
    {
        fill = latched_ ? t.onDanger : t.dangerFill;
        ink = latched_ ? t.dangerFill : t.onDanger;
        border = t.dangerFill;
        borderWidth = latched_ ? Theme(mode_).emphasisBorderStrong() : Theme(mode_).hairline();
    }
    else if (latched_)
    {
        fill = t.lock;
        ink = t.onLock;
        border = t.lock;
    }
    if (armed)
    {
        border = t.accent;
        borderWidth = 2.0f;
    }

    g.setColour(col(fill));
    g.fillRoundedRectangle(bounds, radius);
    const float progress = gesture_.holdProgress(t0);
    if (progress > 0.0f)
    {
        g.setColour(col(look_ == Look::Standard && !latched_ ? t.accent : ink).withAlpha(0.35f));
        g.fillRoundedRectangle(bounds.withWidth(bounds.getWidth() * progress), radius);
    }
    g.setColour(col(border));
    g.drawRoundedRectangle(bounds.reduced(borderWidth * 0.5f), radius, borderWidth);

    const auto& fonts = FontRegistry::instance();
    const auto font = fonts.consoleFont(ConsoleRole::ButtonCaps, designDensity_, scale_);
    const auto text = armed && armedText_.isNotEmpty() ? armedText_ : text_;
    const int side = std::clamp(lm_.ctl / 2, 16, 24);
    const int pad = lm_.gap + 4;
    if (text.containsChar('\n')) // pánico encendido: «PÁNICO» y debajo «activo · N s»
    {
        g.setColour(col(ink));
        g.setFont(font);
        g.drawFittedText(text, getLocalBounds().reduced(pad / 2, 2), juce::Justification::centred, 2);
        if (hasKeyboardFocus(false))
            Theme(mode_).paintFocusRing(g, bounds, radius); // WS-141: foco = anillo azul
        return;
    }
    const int avail = std::max(0, getWidth() - 2 * pad);
    const bool withIcon = icon_.has_value() && avail >= side;
    const int textAvail = std::max(0, avail - (withIcon ? side + lm_.gap : 0));
    const int tw = std::min(juce::GlyphArrangement::getStringWidthInt(font, text), textAvail);
    const int total = (withIcon ? side + (tw > 0 ? lm_.gap : 0) : 0) + tw;
    int x = (getWidth() - total) / 2;
    if (withIcon)
    {
        drawIcon(g, *icon_,
                 juce::Rectangle<float>(static_cast<float>(x), (static_cast<float>(getHeight()) - side) * 0.5f,
                                        static_cast<float>(side), static_cast<float>(side)),
                 col(ink));
        x += side + lm_.gap;
    }
    g.setColour(col(ink));
    g.setFont(font);
    g.drawFittedText(text, x, 0, tw, getHeight(), juce::Justification::centredLeft,
                     1); // WS-141 (H11): drawText con elipsis cambiaba de fuente con tildes

    if (hasKeyboardFocus(false))
        Theme(mode_).paintFocusRing(g, bounds, radius); // WS-141: foco = anillo azul
}

void ConfirmButton::paint(juce::Graphics& g)
{
    if (design_)
    {
        paintV2(g);
        return;
    }
    const auto& t = theme();
    const auto t0 = now();
    const auto bounds = getLocalBounds().toFloat().reduced(1.0f);
    const float radius = theme().cornerRadius();
    const bool armed = gesture_.armed(t0);
    const bool onBar = look_ == Look::OnWarningBar && latched_;

    juce::Colour fill = t.stateFill(ControlState::Idle);
    juce::Colour text = t.stateText(ControlState::Idle);
    if (look_ == Look::Danger)
    {
        fill = t.stateFill(ControlState::Mute);
        text = t.stateText(ControlState::Mute);
    }
    else if (onBar)
    {
        fill = Theme::colour(t.palette().textOnAccent);
        text = Theme::colour(t.palette().warning);
    }
    else if (look_ == Look::Panic)
    {
        // Apagado: relleno rojo. Encendido: colores invertidos con borde rojo grueso (el estado no depende sólo del
        // color: el texto cambia a "activo · N s").
        const auto red = Theme::colour(t.palette().mute);
        const auto onRed = Theme::colour(t.palette().textOnAccent);
        fill = latched_ ? onRed : red;
        text = latched_ ? red : onRed;
    }

    g.setColour(fill);
    g.fillRoundedRectangle(bounds, radius);

    // Progreso de la pulsación larga: barra que crece de izquierda a derecha.
    const float progress = gesture_.holdProgress(t0);
    if (progress > 0.0f)
    {
        g.setColour((onBar ? Theme::colour(t.palette().warning) : t.selection()).withAlpha(0.55f));
        g.fillRoundedRectangle(bounds.withWidth(bounds.getWidth() * progress), radius);
    }

    if (look_ == Look::Panic)
    {
        g.setColour(Theme::colour(t.palette().mute));
        g.drawRoundedRectangle(bounds, radius, latched_ ? theme().emphasisBorderStrong() : theme().hairline());
    }
    else
    {
        g.setColour(onBar ? text : t.outline());
        g.drawRoundedRectangle(bounds, radius, onBar || armed ? theme().emphasisBorder() : theme().hairline());
    }
    if (hasKeyboardFocus(false))
        t.paintFocusRing(g, bounds, radius); // WS-141: foco = anillo azul

    g.setColour(text);
    g.setFont(t.uiFont(density(), onBar || armed || look_ == Look::Panic));
    g.drawFittedText(armed && armedText_.isNotEmpty() ? armedText_ : text_, getLocalBounds().reduced(spacing::xs, 0),
                     juce::Justification::centred, 2);
}

class ConfirmAccessibility final : public juce::AccessibilityHandler
{
public:
    explicit ConfirmAccessibility(ConfirmButton& b)
        : juce::AccessibilityHandler(
              b, b.activateOnTap_ ? juce::AccessibilityRole::toggleButton : juce::AccessibilityRole::button,
              juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press,
                                                     [&b] { b.accessibilityPress(); })),
          button_(b)
    {
    }

    juce::AccessibleState getCurrentState() const override
    {
        auto state = juce::AccessibilityHandler::getCurrentState();
        if (button_.activateOnTap_)
        {
            state = state.withCheckable();
            if (button_.latched_)
                state = state.withChecked();
        }
        return state;
    }

private:
    ConfirmButton& button_;
};

std::unique_ptr<juce::AccessibilityHandler> ConfirmButton::createAccessibilityHandler()
{
    return std::make_unique<ConfirmAccessibility>(*this);
}
} // namespace backlinedsp::ui
