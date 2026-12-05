#include "audio/PassthroughRenderer.h"

#include <algorithm>

namespace backlinedsp::audio_detail
{
PassthroughRenderer::PassthroughRenderer(float gain) noexcept : gain_(gain)
{
}

void PassthroughRenderer::prepareToRender(const RenderSpec& spec)
{
    lastSpec_ = spec;
    prepareCount_.fetch_add(1, std::memory_order_relaxed);
}

void PassthroughRenderer::render(const DeviceBlock& block) noexcept
{
    renderedBlocks_.fetch_add(1, std::memory_order_relaxed);
    if (block.inputs == nullptr || block.outputs == nullptr)
        return;
    const float gain = gain_.load(std::memory_order_relaxed);
    const int channels = std::min(block.numInputs, block.numOutputs);
    for (int ch = 0; ch < channels; ++ch)
    {
        const float* src = block.inputs[ch];
        float* dst = block.outputs[ch];
        if (src == nullptr || dst == nullptr)
            continue;
        for (int s = 0; s < block.numSamples; ++s)
            dst[s] += gain * src[s];
    }
}

void PassthroughRenderer::releaseRender()
{
    releaseCount_.fetch_add(1, std::memory_order_relaxed);
}

void PassthroughRenderer::setGain(float gain) noexcept
{
    gain_.store(gain, std::memory_order_relaxed);
}

int PassthroughRenderer::prepareCount() const noexcept
{
    return prepareCount_.load(std::memory_order_relaxed);
}

int PassthroughRenderer::releaseCount() const noexcept
{
    return releaseCount_.load(std::memory_order_relaxed);
}

std::uint64_t PassthroughRenderer::renderedBlocks() const noexcept
{
    return renderedBlocks_.load(std::memory_order_relaxed);
}

RenderSpec PassthroughRenderer::lastSpec() const noexcept
{
    return lastSpec_;
}
} // namespace backlinedsp::audio_detail
