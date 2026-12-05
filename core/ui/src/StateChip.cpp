#include "backlinedsp/ui/StateChip.h"

namespace backlinedsp::ui
{
void StateChip::setKind(ChipKind kind)
{
    kind_ = kind;
    repaint();
}

void StateChip::setText(const juce::String& text)
{
    text_ = text;
    setTitle(text);
    repaint();
}

Icon StateChip::iconFor(ChipKind kind) noexcept
{
    switch (kind)
    {
    case ChipKind::Ok:
        return Icon::Check;
    case ChipKind::Warn:
        return Icon::Warning;
    case ChipKind::Danger:
        return Icon::Error;
    case ChipKind::Bypass:
        return Icon::Bypass;
    case ChipKind::Lock:
        return Icon::Lock;
    case ChipKind::Neutral:
        break;
    }
    return Icon::Info;
}

std::uint32_t StateChip::textColourFor(ChipKind kind) const noexcept
{
    const auto& t = tokens();
    switch (kind)
    {
    case ChipKind::Ok:
        return t.okText;
    case ChipKind::Warn:
        return t.accentText;
    case ChipKind::Danger:
        return t.dangerText;
    case ChipKind::Bypass:
        return t.bypassText;
    case ChipKind::Lock:
        return t.lockText;
    case ChipKind::Neutral:
        break;
    }
    return t.fg2;
}

int StateChip::chipHeight() const
{
    return lineOf(TypeRole::Caption) + 8;
}

int StateChip::idealWidth() const
{
    const int icon = lineOf(TypeRole::Caption);
    return 8 + icon + 4 + textWidth(font(TypeRole::Caption), text_) + 8;
}

void StateChip::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = bounds.getHeight() * 0.5f;
    const auto ink = colour(textColourFor(kind_));
    g.setColour(colour(t.surface3));
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(ink);
    g.drawRoundedRectangle(bounds.reduced(0.5f), radius, 1.0f);

    const int icon = lineOf(TypeRole::Caption);
    drawIcon(g, iconFor(kind_),
             juce::Rectangle<float>(8.0f, (bounds.getHeight() - static_cast<float>(icon)) * 0.5f,
                                    static_cast<float>(icon), static_cast<float>(icon)),
             ink);
    g.setColour(ink);
    g.setFont(font(TypeRole::Caption));
    g.drawText(text_, 8 + icon + 4, 0, getWidth() - (8 + icon + 4) - 8, getHeight(), juce::Justification::centredLeft,
               true);
}
} // namespace backlinedsp::ui
