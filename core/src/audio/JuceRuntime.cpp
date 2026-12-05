#include "audio/JuceRuntime.h"

#include <juce_events/juce_events.h>

#if !JUCE_MODAL_LOOPS_PERMITTED
#error "JuceRuntime necesita JUCE_MODAL_LOOPS_PERMITTED=1 (core/src/audio/CMakeLists.txt)"
#endif

namespace backlinedsp::audio_detail
{
struct ScopedJuceRuntime::Impl
{
    juce::ScopedJuceInitialiser_GUI juce;
};

ScopedJuceRuntime::ScopedJuceRuntime() : impl_(std::make_unique<Impl>())
{
}

ScopedJuceRuntime::~ScopedJuceRuntime() = default;

void ScopedJuceRuntime::runFor(int milliseconds)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil(milliseconds);
}
} // namespace backlinedsp::audio_detail
