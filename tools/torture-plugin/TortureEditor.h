#pragma once

// Editor del plugin de tortura (WS-020): el editor genérico de JUCE con un rótulo rojo. No se abre en los tests
// automáticos salvo comprobación de primer plano (regla de pruebas con ventanas del proyecto).

#include <juce_audio_processors/juce_audio_processors.h>

namespace backlinedsp::torture
{
class TortureEditor final : public juce::AudioProcessorEditor
{
public:
    explicit TortureEditor(juce::AudioProcessor& processor);

    void resized() override;

private:
    juce::Label banner_;
    juce::GenericAudioProcessorEditor generic_;
};
} // namespace backlinedsp::torture
