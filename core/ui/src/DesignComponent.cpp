#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/Theme.h"

#include <cmath>
#include <cstdio>

namespace backlinedsp::ui
{
void DesignComponent::setStyle(ThemeMode mode, Density density, TextScale scale)
{
    mode_ = mode;
    density_ = density;
    scale_ = scale;
    tokens_ = tokensFor(mode);
    finish_ = finishFor(mode);
    metrics_ = layoutForTheme(mode, density, scale);
    FontRegistry::instance().ensureLoaded();
    // WS-180 (a): el pulgar de las barras de desplazamiento sale de los tokens (si no, JUCE pone su azul `#42A2C8`).
    for (auto* child : getChildren())
        if (auto* viewport = dynamic_cast<juce::Viewport*>(child))
        {
            const auto thumb = colour(tokens_.lineStrong);
            viewport->getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, thumb);
            viewport->getHorizontalScrollBar().setColour(juce::ScrollBar::thumbColourId, thumb);
        }
    styleChanged(); // después: una vista puede dar su propio color al pulgar
    if (cascadesStyle())
        for (auto* child : getChildren())
            if (auto* d = dynamic_cast<DesignComponent*>(child))
                d->setStyle(mode, density, scale);
    repaint();
}

juce::Font DesignComponent::font(TypeRole role) const
{
    return FontRegistry::instance().font(role, density_, scale_);
}

juce::Font DesignComponent::consoleFont(ConsoleRole role) const
{
    return FontRegistry::instance().consoleFont(role, density_, scale_);
}

int DesignComponent::lineOf(TypeRole role) const
{
    return lineHeight(role, density_, scale_);
}

int DesignComponent::textWidth(const juce::Font& f, const juce::String& s)
{
    return juce::GlyphArrangement::getStringWidthInt(f, s);
}

void DesignComponent::paintRelief(juce::Graphics& g, juce::Rectangle<float> area, float radius) const
{
    if (finish_.reliefPct <= 0)
        return;
    // Línea de 1 px de luz en el borde superior, dentro de las esquinas redondeadas.
    g.setColour(juce::Colours::white.withAlpha(static_cast<float>(finish_.reliefPct) / 100.0f));
    g.fillRect(area.getX() + radius, area.getY() + 1.0f, std::max(0.0f, area.getWidth() - 2.0f * radius), 1.0f);
}

void DesignComponent::paintFocusRing(juce::Graphics& g, juce::Rectangle<float> area, float radius) const
{
    Theme(mode_).paintFocusRing(g, area, radius); // WS-141: el foco es azul y distinto del ámbar de «activo»
}
} // namespace backlinedsp::ui
