#include "backlinedsp/ui/Fader.h"
#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/Tr.h"

#include <cmath>

namespace backlinedsp::ui
{
Fader::Fader(juce::String accessibleName)
{
    setWantsKeyboardFocus(true);
    setTitle(accessibleName.isEmpty() ? tr("app.rack.fader") : accessibleName);
}

int Fader::thumbHeight() const
{
    return std::max(24, controlHeight(density()) * 3 / 4);
}

juce::Rectangle<float> Fader::trackBounds() const
{
    const float w = static_cast<float>(metricsFor(density()).faderTrackWidth);
    const float half = static_cast<float>(thumbHeight()) * 0.5f;
    return {(static_cast<float>(getWidth()) - w) * 0.5f, half, w,
            std::max(1.0f, static_cast<float>(getHeight()) - 2.0f * half)};
}

void Fader::setValueDb(float db, bool notify)
{
    const float c = clampDb(db);
    if (c == valueDb_)
        return;
    valueDb_ = c;
    repaint();
    // WS-031: el valor del fader se publica a los lectores de pantalla.
    if (auto* handler = getAccessibilityHandler())
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
    if (notify && onValueChanged)
        onValueChanged(valueDb_);
}

void Fader::commit(float db)
{
    setValueDb(db, true);
}

void Fader::setFromY(float y)
{
    const auto track = trackBounds();
    const float f = 1.0f - (y - track.getY()) / track.getHeight();
    commit(fractionToDb(f));
}

void Fader::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto track = trackBounds();
    const float radius = track.getWidth() * 0.5f;

    g.setColour(t.surface());
    g.fillRoundedRectangle(track, radius);
    g.setColour(t.outline());
    g.drawRoundedRectangle(track, radius, 1.0f);

    // Marca de 0 dB
    const float zeroY = track.getBottom() - dbToFraction(0.0f) * track.getHeight();
    g.setColour(t.textSecondary());
    g.drawHorizontalLine(static_cast<int>(zeroY), track.getX() - 6.0f, track.getRight() + 6.0f);

    // Relleno hasta el valor
    const float thumbY = track.getBottom() - dbToFraction(valueDb_) * track.getHeight();
    g.setColour(t.selection());
    g.fillRoundedRectangle(track.withTop(thumbY), radius);

    // Tirador: ocupa toda la zona de agarre
    const juce::Rectangle<float> thumb(1.0f, thumbY - static_cast<float>(thumbHeight()) * 0.5f,
                                       static_cast<float>(getWidth()) - 2.0f, static_cast<float>(thumbHeight()));
    g.setColour(t.surfaceRaised());
    g.fillRoundedRectangle(thumb, theme().cornerRadius());
    g.setColour(t.outline());
    g.drawRoundedRectangle(thumb, theme().cornerRadius(), 1.0f);
    if (hasKeyboardFocus(false)) // WS-141: foco = anillo azul
        t.paintFocusRing(g, thumb, theme().cornerRadius());
    g.setColour(t.textPrimary());
    g.drawHorizontalLine(static_cast<int>(thumb.getCentreY()), thumb.getX() + 8.0f, thumb.getRight() - 8.0f);
}

void Fader::mouseDown(const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    setFromY(e.position.y);
}

void Fader::mouseDrag(const juce::MouseEvent& e)
{
    setFromY(e.position.y);
}

void Fader::mouseDoubleClick(const juce::MouseEvent&)
{
    commit(0.0f);
}

bool Fader::keyPressed(const juce::KeyPress& key)
{
    const float step = key.getModifiers().isShiftDown() ? 0.1f : 1.0f;
    if (key == juce::KeyPress::upKey || key.getKeyCode() == juce::KeyPress::upKey)
        commit(valueDb_ + step);
    else if (key.getKeyCode() == juce::KeyPress::downKey)
        commit(valueDb_ - step);
    else if (key.getKeyCode() == juce::KeyPress::homeKey)
        commit(0.0f);
    else
        return false;
    return true;
}

namespace
{
// Valor en dB con rango y paso de 0,1 dB; el texto es el mismo que ve el usuario ("+0,0 dB", "−∞ dB").
class FaderValueInterface final : public juce::AccessibilityValueInterface
{
public:
    explicit FaderValueInterface(Fader& fader) : fader_(fader)
    {
    }

    bool isReadOnly() const override
    {
        return false;
    }
    double getCurrentValue() const override
    {
        return static_cast<double>(fader_.valueDb());
    }
    void setValue(double newValue) override
    {
        fader_.setValueDb(static_cast<float>(newValue), true);
    }
    juce::String getCurrentValueAsString() const override
    {
        return juce::String::fromUTF8(formatDb(fader_.valueDb()).c_str());
    }
    void setValueAsString(const juce::String& text) override
    {
        if (const auto parsed = parseNumberText(text.toRawUTF8())) // WS-297: coma o punto
            setValue(*parsed);
    }
    AccessibleValueRange getRange() const override
    {
        return {{static_cast<double>(kMinDb), static_cast<double>(kMaxDb)}, 0.1};
    }

private:
    Fader& fader_;
};
} // namespace

std::unique_ptr<juce::AccessibilityHandler> Fader::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::slider, juce::AccessibilityActions{},
        juce::AccessibilityHandler::Interfaces{std::make_unique<FaderValueInterface>(*this)});
}
} // namespace backlinedsp::ui
