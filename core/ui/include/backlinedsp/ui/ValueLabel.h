#pragma once

#include "backlinedsp/ui/WsComponent.h"

namespace backlinedsp::ui
{
// Etiqueta de valor numérico (tipografía monoespaciada, alineada a la derecha).
class ValueLabel : public WsComponent
{
public:
    ValueLabel();

    void setText(const juce::String& text);
    void setDb(float db);
    const juce::String& text() const noexcept
    {
        return text_;
    }

    void paint(juce::Graphics&) override;

private:
    juce::String text_;
};
} // namespace backlinedsp::ui
