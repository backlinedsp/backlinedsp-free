#include "backlinedsp/ui/Icons.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>

namespace backlinedsp::ui
{
namespace
{
const std::array<juce::Path, kIconCount>& cache()
{
    static const std::array<juce::Path, kIconCount> paths = []
    {
        std::array<juce::Path, kIconCount> out;
        for (std::size_t i = 0; i < out.size(); ++i)
        {
            const auto& spec = kIconSpecs[i];
            out[i] = juce::Drawable::parseSVGPath(juce::String(spec.d.data(), spec.d.size()));
        }
        return out;
    }();
    return paths;
}
} // namespace

const juce::Path& iconPath(Icon icon)
{
    return cache()[static_cast<std::size_t>(icon)];
}

juce::String iconName(Icon icon)
{
    const auto& n = iconSpec(icon).name;
    return juce::String(n.data(), n.size());
}

void drawIcon(juce::Graphics& g, Icon icon, juce::Rectangle<float> bounds, juce::Colour colour)
{
    const float side = std::min(bounds.getWidth(), bounds.getHeight());
    if (side <= 0.0f)
        return;
    const float scale = side / kIconGrid;
    const auto transform = juce::AffineTransform::scale(scale).translated(bounds.getCentreX() - side * 0.5f,
                                                                          bounds.getCentreY() - side * 0.5f);
    const auto& path = iconPath(icon);
    g.setColour(colour);
    const auto style = iconSpec(icon).style;
    if (style != IconStyle::Stroke)
        g.fillPath(path, transform);
    if (style != IconStyle::Fill)
        g.strokePath(path,
                     juce::PathStrokeType(kIconStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded),
                     transform);
}
} // namespace backlinedsp::ui
