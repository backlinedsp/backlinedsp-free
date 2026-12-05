#pragma once

#include "backlinedsp/ui/Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace backlinedsp::ui
{
// Base de los widgets: guarda tema y densidad y repinta sólo ese widget al cambiarlos.
class WsComponent : public juce::Component
{
public:
    void setStyle(const Theme& theme, Density density);
    const Theme& theme() const noexcept
    {
        return theme_;
    }
    Density density() const noexcept
    {
        return density_;
    }

protected:
    virtual void styleChanged()
    {
    }

private:
    Theme theme_;
    Density density_ = Density::Normal;
};
} // namespace backlinedsp::ui
