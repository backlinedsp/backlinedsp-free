#include "TortureConfig.h"

namespace backlinedsp::torture
{
namespace
{
bool applyValue(juce::AudioProcessor& processor, const juce::String& key, const juce::String& rawValue)
{
    for (auto* parameter : processor.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameter);
        if (ranged == nullptr || ranged->paramID != key)
            continue;

        const auto value = rawValue.trim();
        double number = 0.0;
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*>(ranged))
        {
            const int index = choice->choices.indexOf(value, true);
            number = index >= 0 ? index : value.getDoubleValue();
        }
        else if (dynamic_cast<juce::AudioParameterBool*>(ranged) != nullptr)
        {
            const auto lower = value.toLowerCase();
            number = (lower == "true" || lower == "on" || lower == "yes" || lower.getDoubleValue() != 0.0) ? 1.0 : 0.0;
        }
        else
        {
            number = value.getDoubleValue();
        }
        ranged->setValue(ranged->convertTo0to1(static_cast<float>(number)));
        return true;
    }
    return false;
}
} // namespace

int applyConfigText(juce::AudioProcessor& processor, const juce::String& text)
{
    int recognized = 0;
    for (const auto& item : juce::StringArray::fromTokens(text, ",", ""))
    {
        const int equals = item.indexOfChar('=');
        if (equals <= 0)
            continue;
        if (applyValue(processor, item.substring(0, equals).trim(), item.substring(equals + 1)))
            ++recognized;
    }
    return recognized;
}

void applyConfigSources(juce::AudioProcessor& processor)
{
    const auto file =
        juce::File::getSpecialLocation(juce::File::currentExecutableFile).getSiblingFile("ws-torture.json");
    if (file.existsAsFile())
    {
        const auto json = juce::JSON::parse(file);
        if (const auto* object = json.getDynamicObject())
            for (const auto& property : object->getProperties())
                applyValue(processor, property.name.toString(), property.value.toString());
    }

    const auto fromEnvironment = juce::SystemStats::getEnvironmentVariable("WS_TORTURE", {});
    if (fromEnvironment.isNotEmpty())
        applyConfigText(processor, fromEnvironment);
}
} // namespace backlinedsp::torture
