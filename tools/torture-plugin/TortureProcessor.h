#pragma once

// Plugin de tortura (WS-020): hace a propósito lo que un plugin malo puede hacer. Ver README.md.
//
// Seguridad: `crashOn` y `hangMs` sólo actúan con `armed` activo (por defecto apagado). Con todo por defecto es un
// plugin transparente: passthrough, latencia 0, sin cola, sin asignaciones ni bloqueos en processBlock.
//
// Hilos: processBlock sólo lee parámetros atómicos. La latencia pedida desde un parámetro (latencyFromAudio = false)
// la aplica un temporizador de main; con latencyFromAudio = true la aplica processBlock (como hacen algunos plugins).

#include "TortureParams.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

namespace backlinedsp::torture
{
class TortureProcessor final : public juce::AudioProcessor, private juce::Timer
{
public:
    TortureProcessor();
    ~TortureProcessor() override;

    // --- juce::AudioProcessor -------------------------------------------------------------------------------------
    const juce::String getName() const override;
    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    double getTailLengthSeconds() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& name) override;
    void getStateInformation(juce::MemoryBlock& destination) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

private:
    void timerCallback() override;
    void applyRequestedLatencyOnMain();
    bool isArmed() const noexcept;
    void burnCpu(double seconds) const noexcept;

    juce::AudioParameterInt* latency_ = nullptr;
    juce::AudioParameterBool* latencyFromAudio_ = nullptr;
    juce::AudioParameterFloat* tail_ = nullptr;
    juce::AudioParameterFloat* cpuBurn_ = nullptr;
    juce::AudioParameterInt* hangMs_ = nullptr;
    juce::AudioParameterBool* allocInProcess_ = nullptr;
    juce::AudioParameterChoice* output_ = nullptr;
    juce::AudioParameterChoice* crashOn_ = nullptr;
    juce::AudioParameterBool* armed_ = nullptr;
    juce::AudioParameterFloat* gain_ = nullptr;
    juce::AudioParameterInt* processAllocs_ = nullptr;

    std::atomic<int> appliedLatency_{0};
    std::atomic<void*> allocationSink_{nullptr}; ///< evita que el optimizador elimine el new/delete de allocInProcess
    double sampleRate_ = 48000.0;
};
} // namespace backlinedsp::torture
