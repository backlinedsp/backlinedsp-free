#include "TortureProcessor.h"

#include "TortureAllocations.h"
#include "TortureConfig.h"
#include "TortureEditor.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace backlinedsp::torture
{
namespace
{
constexpr int kStateMagic = 0x54545357; // "WSTT"
constexpr int kLatencyPollMs = 10;

/// Tira el proceso a propósito. En Windows es una violación de acceso (código 0xC0000005, como un plugin real con un
/// puntero nulo); en el resto, SIGABRT.
[[noreturn]] void crashNow()
{
#if JUCE_WINDOWS
    volatile int* nothing = nullptr;
    *nothing = 1;
#endif
    std::abort();
}

template <typename Parameter, typename... Args> Parameter* add(juce::AudioProcessor& processor, Args&&... args)
{
    auto* parameter = new Parameter(std::forward<Args>(args)...);
    processor.addParameter(parameter);
    return parameter;
}
} // namespace

TortureProcessor::TortureProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true))
{
    using BoolAttributes = juce::AudioParameterBoolAttributes;
    using ChoiceAttributes = juce::AudioParameterChoiceAttributes;

    latency_ = add<juce::AudioParameterInt>(*this, juce::ParameterID{id::latency, 1}, "Latency", 0, kMaxLatency, 0,
                                            juce::AudioParameterIntAttributes().withLabel("samples"));
    latencyFromAudio_ =
        add<juce::AudioParameterBool>(*this, juce::ParameterID{id::latencyFromAudio, 1}, "Latency from audio", false);
    tail_ = add<juce::AudioParameterFloat>(*this, juce::ParameterID{id::tail, 1}, "Tail",
                                           juce::NormalisableRange<float>(0.0f, 30.0f), 0.0f,
                                           juce::AudioParameterFloatAttributes().withLabel("s"));
    cpuBurn_ = add<juce::AudioParameterFloat>(*this, juce::ParameterID{id::cpuBurn, 1}, "CPU burn",
                                              juce::NormalisableRange<float>(0.0f, 100.0f), 0.0f,
                                              juce::AudioParameterFloatAttributes().withLabel("%"));
    hangMs_ = add<juce::AudioParameterInt>(*this, juce::ParameterID{id::hangMs, 1}, "Hang", 0, kMaxHangMs, 0,
                                           juce::AudioParameterIntAttributes().withLabel("ms"));
    allocInProcess_ =
        add<juce::AudioParameterBool>(*this, juce::ParameterID{id::allocInProcess, 1}, "Alloc in process", false);
    output_ = add<juce::AudioParameterChoice>(*this, juce::ParameterID{id::output, 1}, "Output",
                                              juce::StringArray{"passthrough", "silence", "nan", "dc"}, 0);
    crashOn_ = add<juce::AudioParameterChoice>(*this, juce::ParameterID{id::crashOn, 1}, "Crash on",
                                               juce::StringArray{"none", "load", "prepare", "process", "editor"}, 0,
                                               ChoiceAttributes().withAutomatable(false));
    armed_ = add<juce::AudioParameterBool>(*this, juce::ParameterID{id::armed, 1}, "Armed", false,
                                           BoolAttributes().withAutomatable(false));
    gain_ = add<juce::AudioParameterFloat>(*this, juce::ParameterID{id::gain, 1}, "Gain",
                                           juce::NormalisableRange<float>(0.0f, 2.0f), 1.0f);
    processAllocs_ = add<juce::AudioParameterInt>(*this, juce::ParameterID{id::processAllocs, 1}, "Process allocs", 0,
                                                  kMaxCounter, 0,
                                                  juce::AudioParameterIntAttributes()
                                                      .withCategory(juce::AudioProcessorParameter::outputMeter)
                                                      .withAutomatable(false));

    applyConfigSources(*this);

    if (isArmed() && crashOn_->getIndex() == static_cast<int>(CrashOn::Load))
        crashNow();

    appliedLatency_.store(latency_->get());
    setLatencySamples(latency_->get());
    startTimer(kLatencyPollMs);
}

TortureProcessor::~TortureProcessor()
{
    stopTimer();
}

bool TortureProcessor::isArmed() const noexcept
{
    return armed_->get();
}

void TortureProcessor::timerCallback()
{
    if (!latencyFromAudio_->get())
        applyRequestedLatencyOnMain();
}

void TortureProcessor::applyRequestedLatencyOnMain()
{
    const int wanted = latency_->get();
    if (wanted != appliedLatency_.load())
    {
        appliedLatency_.store(wanted);
        setLatencySamples(wanted); // updateHostDisplay(kLatencyChanged) -> restartComponent en el host
    }
}

const juce::String TortureProcessor::getName() const
{
    return "BacklineDSP Torture";
}

void TortureProcessor::prepareToPlay(double sampleRate, int)
{
    sampleRate_ = sampleRate;
    if (isArmed() && crashOn_->getIndex() == static_cast<int>(CrashOn::Prepare))
        crashNow();
}

void TortureProcessor::releaseResources()
{
}

bool TortureProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    return (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo()) &&
           layouts.getMainInputChannelSet() == out;
}

void TortureProcessor::burnCpu(double seconds) const noexcept
{
    const auto ticksPerSecond = static_cast<double>(juce::Time::getHighResolutionTicksPerSecond());
    const auto end = juce::Time::getHighResolutionTicks() + static_cast<juce::int64>(seconds * ticksPerSecond);
    volatile double accumulator = 1.0;
    while (juce::Time::getHighResolutionTicks() < end)
        for (int i = 0; i < 64; ++i)
            accumulator = accumulator * 1.0000001 + std::sin(accumulator);
}

void TortureProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const auto totalBefore = processAllocationTotal();
    {
        ScopedProcessAllocationCount counting;

        if (isArmed())
        {
            if (crashOn_->getIndex() == static_cast<int>(CrashOn::Process))
                crashNow();
            if (const int hang = hangMs_->get(); hang > 0)
                juce::Thread::sleep(hang);
        }

        if (latencyFromAudio_->get())
        {
            const int wanted = latency_->get();
            if (wanted != appliedLatency_.load())
            {
                appliedLatency_.store(wanted);
                setLatencySamples(wanted); // como hacen algunos plugins: desde el hilo de audio
            }
        }

        const int numSamples = buffer.getNumSamples();
        if (const float burn = cpuBurn_->get(); burn > 0.0f && sampleRate_ > 0.0)
            burnCpu(static_cast<double>(numSamples) / sampleRate_ * static_cast<double>(burn) / 100.0);

        if (allocInProcess_->get())
        {
            auto* block = new float[256];
            block[0] = 1.0f;
            allocationSink_.store(block);
            delete[] static_cast<float*>(allocationSink_.exchange(nullptr));
        }

        switch (static_cast<OutputMode>(output_->getIndex()))
        {
        case OutputMode::Passthrough:
            if (const float gain = gain_->get(); gain != 1.0f)
                buffer.applyGain(gain);
            break;
        case OutputMode::Silence:
            buffer.clear();
            break;
        case OutputMode::Nan:
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                std::fill_n(buffer.getWritePointer(channel), numSamples, std::numeric_limits<float>::quiet_NaN());
            break;
        case OutputMode::Dc:
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                std::fill_n(buffer.getWritePointer(channel), numSamples, 0.5f);
            break;
        }
    }

    // Publica el contador sólo cuando este bloque asignó algo: con todo por defecto no hay escrituras ni avisos al
    // host.
    const auto totalAfter = processAllocationTotal();
    if (totalAfter != totalBefore)
        *processAllocs_ =
            static_cast<int>(std::min<std::uint64_t>(totalAfter, static_cast<std::uint64_t>(kMaxCounter)));
}

double TortureProcessor::getTailLengthSeconds() const
{
    return static_cast<double>(tail_->get());
}

bool TortureProcessor::acceptsMidi() const
{
    return false;
}

bool TortureProcessor::producesMidi() const
{
    return false;
}

juce::AudioProcessorEditor* TortureProcessor::createEditor()
{
    if (isArmed() && crashOn_->getIndex() == static_cast<int>(CrashOn::Editor))
        crashNow();
    return new TortureEditor(*this);
}

bool TortureProcessor::hasEditor() const
{
    return true;
}

int TortureProcessor::getNumPrograms()
{
    return 1;
}

int TortureProcessor::getCurrentProgram()
{
    return 0;
}

void TortureProcessor::setCurrentProgram(int)
{
}

const juce::String TortureProcessor::getProgramName(int)
{
    return "Default";
}

void TortureProcessor::changeProgramName(int, const juce::String&)
{
}

void TortureProcessor::getStateInformation(juce::MemoryBlock& destination)
{
    juce::MemoryOutputStream stream(destination, false);
    stream.writeInt(kStateMagic);
    stream.writeInt(kStateVersion);
    int count = 0;
    for (auto* parameter : getParameters())
        if (dynamic_cast<juce::RangedAudioParameter*>(parameter) != nullptr && parameter != processAllocs_)
            ++count;
    stream.writeInt(count);
    for (auto* parameter : getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameter);
        if (ranged == nullptr || ranged == processAllocs_)
            continue;
        stream.writeString(ranged->paramID);
        stream.writeFloat(ranged->getValue());
    }
}

void TortureProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    juce::MemoryInputStream stream(data, static_cast<size_t>(sizeInBytes), false);
    if (stream.readInt() != kStateMagic)
        return;
    if (stream.readInt() > kStateVersion)
        return; // de una versión futura: se ignora entero
    const int count = stream.readInt();
    for (int i = 0; i < count && !stream.isExhausted(); ++i)
    {
        const auto key = stream.readString();
        const float value = stream.readFloat();
        for (auto* parameter : getParameters())
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameter);
                ranged != nullptr && ranged != processAllocs_ && ranged->paramID == key)
                ranged->setValueNotifyingHost(value);
    }
    applyRequestedLatencyOnMain(); // cambio de latencia en caliente desde main (recall de estado)
}
} // namespace backlinedsp::torture

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new backlinedsp::torture::TortureProcessor();
}
