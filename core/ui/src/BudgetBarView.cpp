#include "backlinedsp/ui/BudgetBarView.h"

namespace backlinedsp::ui
{
namespace
{
constexpr int kBarHeight = 8;
constexpr int kBarGap = 4;

std::string label(const BudgetBar& b)
{
    return b.text + " · " + b.word; // «4,2 / 5 ms · dentro»
}
} // namespace

void BudgetBarView::setBudget(float budgetMs, double usedMs)
{
    bar_ = budgetBar(budgetMs, usedMs);
    setTitle(bar_.level == BudgetLevel::None ? juce::String() : ws(label(bar_)));
    repaint();
}

int BudgetBarView::preferredHeight() const
{
    return bar_.level == BudgetLevel::None ? 0 : kBarHeight + kBarGap + lineOf(TypeRole::Caption);
}

int BudgetBarView::idealWidth() const
{
    const int icon = lineOf(TypeRole::Caption);
    return icon + 4 + textWidth(font(TypeRole::Caption), ws(label(bar_)));
}

void BudgetBarView::paint(juce::Graphics& g)
{
    if (bar_.level == BudgetLevel::None)
        return;
    const auto& t = tokens();
    const auto zones = meterZonesFor(themeMode()); // zonas del medidor sobre el pozo
    std::uint32_t fill = zones.ok;
    std::uint32_t text = t.okText;
    Icon icon = Icon::Check;
    if (bar_.level == BudgetLevel::Warning)
    {
        fill = zones.warn;
        text = t.accentText;
        icon = Icon::Warning;
    }
    else if (bar_.level == BudgetLevel::Over)
    {
        fill = zones.danger;
        text = t.dangerText;
        icon = Icon::Error;
    }

    const auto track =
        juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(getWidth()), static_cast<float>(kBarHeight));
    const float radius = std::min(static_cast<float>(metrics().radiusCard), track.getHeight() * 0.5f);
    g.setColour(colour(t.meterTrack));
    g.fillRoundedRectangle(track, radius);
    g.setColour(colour(fill));
    g.fillRoundedRectangle(track.withWidth(std::max(track.getHeight(), track.getWidth() * bar_.fraction)), radius);

    const int line = lineOf(TypeRole::Caption);
    const int y = kBarHeight + kBarGap;
    drawIcon(g, icon,
             juce::Rectangle<float>(0.0f, static_cast<float>(y), static_cast<float>(line), static_cast<float>(line)),
             colour(text));
    g.setColour(colour(text));
    g.setFont(font(TypeRole::Caption));
    g.drawText(ws(label(bar_)), line + 4, y, getWidth() - line - 4, line, juce::Justification::centredLeft, true);
}
} // namespace backlinedsp::ui
