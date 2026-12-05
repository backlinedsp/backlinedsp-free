#include "TortureEditor.h"

namespace backlinedsp::torture
{
namespace
{
constexpr int kBannerHeight = 28;
}

TortureEditor::TortureEditor(juce::AudioProcessor& processor) : AudioProcessorEditor(processor), generic_(processor)
{
    banner_.setText("PLUGIN DE TORTURA", juce::dontSendNotification);
    banner_.setJustificationType(juce::Justification::centred);
    banner_.setColour(juce::Label::textColourId, juce::Colours::red);
    banner_.setFont(juce::FontOptions(18.0f, juce::Font::bold));
    addAndMakeVisible(banner_);
    addAndMakeVisible(generic_);
    setSize(420, generic_.getHeight() + kBannerHeight);
}

void TortureEditor::resized()
{
    auto area = getLocalBounds();
    banner_.setBounds(area.removeFromTop(kBannerHeight));
    generic_.setBounds(area);
}
} // namespace backlinedsp::torture
