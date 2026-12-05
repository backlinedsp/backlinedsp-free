#include "backlinedsp/ui/WsComponent.h"

namespace backlinedsp::ui
{
void WsComponent::setStyle(const Theme& theme, Density density)
{
    theme_ = theme;
    density_ = density;
    // WS-180 (a): el pulgar de las barras de desplazamiento sale de los tokens (si no, JUCE pone su azul `#42A2C8`).
    for (auto* child : getChildren())
        if (auto* viewport = dynamic_cast<juce::Viewport*>(child))
        {
            viewport->getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, theme_.outline());
            viewport->getHorizontalScrollBar().setColour(juce::ScrollBar::thumbColourId, theme_.outline());
        }
    styleChanged(); // después: una vista puede dar su propio color al pulgar
    repaint();
}
} // namespace backlinedsp::ui
