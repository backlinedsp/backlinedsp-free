#include "GraphHost.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace backlinedsp::test
{
GraphHost::GraphHost(int maxBlockSamples, int inputs, int outputs, double rate, std::size_t retireCapacity,
                     bool shareSendLines, std::shared_ptr<const UrgentPanic> urgentPanic, bool stageGains)
    : graph(graph_detail::AudioGraphOptions{retireCapacity, [this] { return now; }, kLatencySettleMs, shareSendLines,
                                            std::move(urgentPanic), stageGains}), // WS-179 (c), WS-211
      maxBlock(maxBlockSamples), numInputs(inputs), numOutputs(outputs), sampleRate(rate),
      outHistory_(static_cast<std::size_t>(outputs)), inHistory_(static_cast<std::size_t>(inputs))
{
}

FakePlugin& GraphHost::addPlugin(std::uint32_t id, int numChannels, FakePlugin::Config config)
{
    auto fake = std::make_unique<FakePlugin>(config);
    ProcessSetup setup;
    setup.sampleRate = sampleRate;
    setup.maxBlockSize = maxBlock;
    setup.numChannels = numChannels;
    setup.sidechainChannels = fake->description().sidechainChannels; // con bus siempre (ADR-0006 §3)
    if (!fake->prepare(setup))
        throw std::runtime_error("FakePlugin::prepare falló");
    FakePlugin* raw = fake.get();
    if (!graph.adoptPlugin(PluginId{id}, std::move(fake), setup))
        throw std::runtime_error("adoptPlugin falló");
    plugins_[id] = raw;
    return *raw;
}

FakePlugin& GraphHost::plugin(std::uint32_t id)
{
    return *plugins_.at(id);
}

void GraphHost::start(int newMaxBlock)
{
    if (newMaxBlock > 0)
        maxBlock = newMaxBlock;
    graph.prepareToRender({sampleRate, maxBlock, numInputs, numOutputs});
}

CommitResult GraphHost::commitRack(const RackLayout& rack)
{
    return graph.commit(describeRack(rack));
}

Capture GraphHost::render(int blocks, const InputFn& input, bool maintain, int blockSize)
{
    const int n = blockSize > 0 ? blockSize : maxBlock;
    const auto samples = static_cast<std::size_t>(n);
    std::vector<std::vector<float>> ins(static_cast<std::size_t>(numInputs), std::vector<float>(samples));
    std::vector<std::vector<float>> outs(static_cast<std::size_t>(numOutputs), std::vector<float>(samples));
    std::vector<const float*> inPtrs;
    std::vector<float*> outPtrs;
    for (auto& v : ins)
        inPtrs.push_back(v.data());
    for (auto& v : outs)
        outPtrs.push_back(v.data());
    Capture capture(static_cast<std::size_t>(numOutputs));
    for (int b = 0; b < blocks; ++b)
    {
        for (int c = 0; c < numInputs; ++c)
        {
            auto& lane = ins[static_cast<std::size_t>(c)];
            for (std::size_t i = 0; i < samples; ++i)
                lane[i] = input ? input(c + 1, position_ + static_cast<std::int64_t>(i)) : 0.0f;
            auto& history = inHistory_[static_cast<std::size_t>(c)];
            history.insert(history.end(), lane.begin(), lane.end());
        }
        for (auto& v : outs)
            std::fill(v.begin(), v.end(), 0.0f);
        const DeviceBlock block{inPtrs.data(),
                                numInputs,
                                outPtrs.data(),
                                numOutputs,
                                n,
                                static_cast<std::uint64_t>(position_ / std::max(n, 1)),
                                0};
        graph.render(block);
        for (int c = 0; c < numOutputs; ++c)
        {
            const auto& lane = outs[static_cast<std::size_t>(c)];
            auto& cap = capture[static_cast<std::size_t>(c)];
            cap.insert(cap.end(), lane.begin(), lane.end());
            auto& history = outHistory_[static_cast<std::size_t>(c)];
            history.insert(history.end(), lane.begin(), lane.end());
        }
        position_ += n;
        if (maintain)
            graph.runMaintenance();
    }
    return capture;
}

FakePlugin::Config lat(int samples, float gain, int maxLatency)
{
    FakePlugin::Config config;
    config.latency = samples;
    config.gain = gain;
    config.maxLatency = maxLatency;
    return config;
}

int rampSamples()
{
    return graph_detail::hostRampSamples(48000.0);
}

ChannelStrip parallelChannel(std::uint32_t id, int input, int output, std::vector<std::uint32_t> branches,
                             std::uint32_t sum, bool dryBranch)
{
    ChannelStrip strip = linearChannel(id, {input}, {output}, branches);
    strip.nodes = {{ndNode(sum), NodeKind::Sum, 0, {}, 1, ChannelId{id}}};
    for (std::uint32_t plugin : branches)
    {
        strip.routing.push_back({inNode(id), plNode(plugin), InputPort::Main});
        strip.routing.push_back({plNode(plugin), ndNode(sum), InputPort::Main});
    }
    if (dryBranch)
        strip.routing.push_back({inNode(id), ndNode(sum), InputPort::Main});
    strip.routing.push_back({ndNode(sum), preNode(id), InputPort::Main});
    return strip;
}

float fadeOutGain(int p, int length)
{
    return static_cast<float>(length - 1 - p) / static_cast<float>(length);
}

float fadeInGain(int p, int length)
{
    return static_cast<float>(p) / static_cast<float>(length);
}

InputFn impulseAtSample(std::int64_t at)
{
    return [at](int, std::int64_t sample) { return sample == at ? 1.0f : 0.0f; };
}

std::map<std::int64_t, float> nonZeroFrom(const std::vector<float>& signal, std::size_t from)
{
    std::map<std::int64_t, float> result;
    for (std::size_t i = from; i < signal.size(); ++i)
        if (std::fabs(signal[i]) > 1e-6f)
            result[static_cast<std::int64_t>(i)] = signal[i];
    return result;
}

InputFn sine(double hz, float amplitude, double sampleRate)
{
    return [hz, amplitude, sampleRate](int, std::int64_t sample)
    {
        return amplitude *
               static_cast<float>(std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(sample) / sampleRate));
    };
}

InputFn dcWithSlowSine(double sampleRate)
{
    return [sampleRate](int, std::int64_t sample)
    {
        return 0.4f + 0.1f * static_cast<float>(
                                 std::sin(2.0 * std::numbers::pi * 50.0 * static_cast<double>(sample) / sampleRate));
    };
}

float maxStep(const std::vector<float>& signal, std::size_t begin, std::size_t end)
{
    end = std::min(end, signal.size());
    float result = 0.0f;
    for (std::size_t i = std::max<std::size_t>(begin, 1); i < end; ++i)
        result = std::max(result, std::fabs(signal[i] - signal[i - 1]));
    return result;
}
} // namespace backlinedsp::test
