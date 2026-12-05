#include "audio/AudioCallbackCore.h"

#include <algorithm>
#include <chrono>

namespace backlinedsp::audio_detail
{
std::int64_t steadyClockNs() noexcept
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

AudioCallbackCore::AudioCallbackCore(MonotonicClock clock)
    : clock_(clock != nullptr ? clock : &steadyClockNs), events_(kEngineEventQueueCapacity)
{
}

void AudioCallbackCore::prepare(const RenderSpec& spec, std::span<const int> activeInputs,
                                std::span<const int> activeOutputs)
{
    spec_ = spec;
    const auto numInputs = static_cast<std::size_t>(std::max(0, spec.numInputs));
    const auto numOutputs = static_cast<std::size_t>(std::max(0, spec.numOutputs));
    inputTable_.assign(numInputs, nullptr);
    outputTable_.assign(numOutputs, nullptr);

    activeInputs_.clear();
    for (const int ch : activeInputs)
        if (ch >= 0 && static_cast<std::size_t>(ch) < numInputs)
            activeInputs_.push_back(ch);
    activeOutputs_.clear();
    for (const int ch : activeOutputs)
        if (ch >= 0 && static_cast<std::size_t>(ch) < numOutputs)
            activeOutputs_.push_back(ch);

    meters_.prepare(activeInputs_, activeOutputs_, spec.sampleRate);
    xruns_.prepare(spec.sampleRate);
    blockIndex_ = 0;
    blocksPublished_.store(0, std::memory_order_relaxed);
    droppedEvents_.store(0, std::memory_order_relaxed);
    EngineEvent stale;
    while (events_.tryPop(stale))
    {
    }
}

void AudioCallbackCore::setRenderer(AudioRenderer* renderer) noexcept
{
    renderer_.store(renderer, std::memory_order_release);
}

void AudioCallbackCore::aboutToStart() noexcept
{
    xruns_.restart();
    startPending_.store(true, std::memory_order_release);
}

void AudioCallbackCore::process(const float* const* in, int numIn, float* const* out, int numOut, int numSamples,
                                std::uint64_t hostTimeNs) noexcept
{
    const auto startNs = clock_();
    if (startPending_.exchange(false, std::memory_order_acq_rel))
        pushEvent({EngineEventKind::StreamStarted, XrunClass::None, blockIndex_, startNs, 0, 0, 0});

    const int maxBlock = spec_.maxBlockSize > 0 ? spec_.maxBlockSize : std::max(1, numSamples);
    auto* renderer = renderer_.load(std::memory_order_acquire);

    for (int pos = 0; pos < numSamples; pos += maxBlock)
    {
        const int n = std::min(maxBlock, numSamples - pos);

        // Tabla física: los canales inactivos se quedan en nullptr desde prepare().
        for (std::size_t i = 0; i < activeInputs_.size(); ++i)
        {
            const auto idx = static_cast<int>(i);
            const float* src = idx < numIn && in != nullptr ? in[idx] : nullptr;
            inputTable_[static_cast<std::size_t>(activeInputs_[i])] = src != nullptr ? src + pos : nullptr;
        }
        for (std::size_t i = 0; i < activeOutputs_.size(); ++i)
        {
            const auto idx = static_cast<int>(i);
            float* dst = idx < numOut && out != nullptr ? out[idx] : nullptr;
            if (dst != nullptr)
            {
                dst += pos;
                std::fill_n(dst, n, 0.0f); // DeviceBlock: las salidas llegan a cero
            }
            outputTable_[static_cast<std::size_t>(activeOutputs_[i])] = dst;
        }

        const DeviceBlock block{inputTable_.data(),
                                static_cast<int>(inputTable_.size()),
                                outputTable_.data(),
                                static_cast<int>(outputTable_.size()),
                                n,
                                blockIndex_,
                                hostTimeNs};
        if (renderer != nullptr)
            renderer->render(block);
        meters_.process(block);
        ++blockIndex_;
    }

    // Salidas que el driver entrega de más respecto a lo preparado: silencio.
    for (int i = static_cast<int>(activeOutputs_.size()); i < numOut && out != nullptr; ++i)
        if (out[i] != nullptr)
            std::fill_n(out[i], numSamples, 0.0f);

    blocksPublished_.store(blockIndex_, std::memory_order_relaxed);
    const auto endNs = clock_();
    const auto flags = xruns_.record(startNs, endNs, numSamples);
    // WS-153: cada evento lleva su clase, el periodo y el tiempo desde el arranque del stream (main los convierte en
    // cortes con hora de pared; aquí no se asigna nada).
    if (flags.gap)
        pushEvent({EngineEventKind::CallbackGap, flags.gapClass, blockIndex_, startNs, flags.gapNs, flags.periodNs,
                   flags.sinceStreamStartNs});
    if (flags.overrun)
        pushEvent({EngineEventKind::Overrun, flags.overrunClass, blockIndex_, startNs, endNs - startNs, flags.periodNs,
                   flags.sinceStreamStartNs});
}

bool AudioCallbackCore::popEvent(EngineEvent& out) noexcept
{
    return events_.tryPop(out);
}

std::uint64_t AudioCallbackCore::droppedEvents() const noexcept
{
    return droppedEvents_.load(std::memory_order_relaxed);
}

std::uint64_t AudioCallbackCore::blocksProcessed() const noexcept
{
    return blocksPublished_.load(std::memory_order_relaxed);
}

void AudioCallbackCore::pushEvent(const EngineEvent& event) noexcept
{
    if (!events_.tryPush(event))
        droppedEvents_.fetch_add(1, std::memory_order_relaxed);
}
} // namespace backlinedsp::audio_detail
