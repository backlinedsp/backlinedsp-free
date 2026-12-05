#include "backlinedsp/ui/ValueLabel.h"
#include "backlinedsp/ui/MeterScale.h"

namespace backlinedsp::ui
{
ValueLabel::ValueLabel()
{
    setInterceptsMouseClicks(false, false);
}

void ValueLabel::setText(const juce::String& text)
{
    if (text == text_)
        return;
    text_ = text;
    setTitle(text);
    repaint();
}

void ValueLabel::setDb(float db)
{
    setText(juce::String::fromUTF8(formatDb(db).c_str()));
}

void ValueLabel::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto bounds = getLocalBounds().toFloat().reduced(1.0f);
    g.setColour(t.surface());
    g.fillRoundedRectangle(bounds, theme().cornerRadius());
    g.setColour(t.textPrimary());
    g.setFont(t.monoFont(density()));
    g.drawFittedText(text_, getLocalBounds().reduced(spacing::s, 0), juce::Justification::centredRight, 1);
}
} // namespace backlinedsp::ui
