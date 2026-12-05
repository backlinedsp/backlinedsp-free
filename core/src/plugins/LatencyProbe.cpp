// Sonda de latencia del escáner (WS-048 a): ver LatencyProbe.h.

#include "plugins/LatencyProbe.h"

#include <algorithm>
#include <array>
#include <vector>

namespace backlinedsp::plugins_detail
{
namespace
{
constexpr int kProbeChannels = 2;
constexpr int kMaxLanes = 4; // 2 Main + 2 Sidechain

/// Prepara, lee la latencia (de nuevo tras un bloque de silencio) y libera. -1 si el plugin rechaza el formato.
int measureAt(PluginInstance& instance, int blockSize, int sidechainChannels)
{
    ProcessSetup setup;
    setup.sampleRate = 48000.0;
    setup.maxBlockSize = blockSize;
    setup.numChannels = kProbeChannels;
    setup.sidechainChannels = sidechainChannels;
    if (!instance.prepare(setup))
        return -1;

    int latency = std::max(0, instance.latencySamples());
    const int lanes = kProbeChannels + sidechainChannels;
    std::array<std::vector<float>, kMaxLanes> silence;
    std::array<float*, kMaxLanes> pointers{};
    for (std::size_t ch = 0; ch < static_cast<std::size_t>(lanes); ++ch)
    {
        silence[ch].assign(static_cast<std::size_t>(blockSize), 0.0f);
        pointers[ch] = silence[ch].data();
    }
    AudioBlock block{pointers.data(), lanes, blockSize};
    instance.process(block, {});
    latency = std::max(latency, std::max(0, instance.latencySamples()));
    instance.release();
    return latency;
}
} // namespace

LatencyProbeResult probeLatency(PluginInstance& instance, int sidechainChannels)
{
    sidechainChannels = std::clamp(sidechainChannels, 0, 2);
    LatencyProbeResult result;
    result.samples = measureAt(instance, kLatencyProbeBlock, sidechainChannels);
    if (result.samples < 0)
        return result;
    const int alternative = measureAt(instance, kLatencyProbeBlockAlt, sidechainChannels);
    result.varies = alternative >= 0 && alternative != result.samples;
    return result;
}

void probeLatencyInto(PluginInstance& instance, PluginDescription& description)
{
    const auto result = probeLatency(instance, description.sidechainChannels);
    description.latencySamples48k = result.samples;
    description.latencyVariesWithBuffer = result.varies;
}
} // namespace backlinedsp::plugins_detail
