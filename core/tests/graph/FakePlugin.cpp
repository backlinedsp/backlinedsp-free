#include "FakePlugin.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace backlinedsp::test
{
const ParamInfo& NullParameterModel::info(ParamIndex) const
{
    static const ParamInfo kNone;
    return kNone;
}

FakePlugin::FakePlugin(Config config) : config_(config), latency_(config.latency)
{
    description_.ref.name = "FakePlugin";
    description_.sidechainChannels = config.sidechainChannels;
    description_.numInputs = 2;
    description_.numOutputs = 2;
}

FakePlugin::~FakePlugin()
{
    if (config_.destroyCounter != nullptr)
        ++*config_.destroyCounter;
}

bool FakePlugin::prepare(const ProcessSetup& setup)
{
    if (setup.numChannels < 1 || setup.numChannels > 2 || setup.sidechainChannels < 0)
        return false;
    setup_ = setup;
    ++prepareCount_;
    std::uint32_t size = 1;
    const auto needed = static_cast<std::uint32_t>(std::max({config_.maxLatency, config_.latency, 0}) + 1);
    while (size < needed)
        size <<= 1;
    ringSize_ = size;
    ring_.assign(static_cast<std::size_t>(ringSize_) * static_cast<std::size_t>(setup.numChannels), 0.0f);
    writePos_ = 0;
    return true;
}

void FakePlugin::release()
{
    ++releaseCount_;
    ring_.clear();
}

void FakePlugin::process(AudioBlock& io, std::span<const ParamEvent> recallEvents) noexcept
{
    processCount_.fetch_add(1, std::memory_order_relaxed);
    if (!recallEvents.empty())
    {
        recallEvents_.fetch_add(static_cast<int>(recallEvents.size()), std::memory_order_relaxed);
        lastRecallValue_.store(recallEvents.back().value, std::memory_order_relaxed);
    }
    if (config_.zeroCost)
        return;
    lastBlockChannels_ = io.numChannels;
    if (io.numChannels != setup_.numChannels + setup_.sidechainChannels)
        ++layoutErrors_;
    const int mainLanes = std::min(setup_.numChannels, io.numChannels);
    const int n = io.numSamples;

    for (int i = 0; i < n; ++i)
    {
        float mainValue = 0.0f;
        for (int lane = 0; lane < mainLanes; ++lane)
            if (std::fabs(io.channels[lane][i]) > std::fabs(mainValue))
                mainValue = io.channels[lane][i];
        if (std::fabs(mainValue) > 1e-4f && mainHitCount_ < kMaxHits)
            mainHits_[static_cast<std::size_t>(mainHitCount_++)] = {position_ + i, mainValue};
        float scValue = 0.0f;
        for (int lane = mainLanes; lane < io.numChannels; ++lane)
            if (std::fabs(io.channels[lane][i]) > std::fabs(scValue))
                scValue = io.channels[lane][i];
        sidechainPeak_ = std::max(sidechainPeak_, std::fabs(scValue));
        if (std::fabs(scValue) > 1e-4f && sidechainHitCount_ < kMaxHits)
            sidechainHits_[static_cast<std::size_t>(sidechainHitCount_++)] = {position_ + i, scValue};
    }

    if (config_.generator)
    {
        for (int lane = 0; lane < mainLanes; ++lane)
            std::fill_n(io.channels[lane], n, 1.0f);
    }
    else if (!ring_.empty())
    {
        const auto delay = static_cast<std::uint32_t>(std::clamp(latencySamples(), 0, static_cast<int>(ringSize_) - 1));
        const std::uint32_t mask = ringSize_ - 1;
        for (int lane = 0; lane < mainLanes; ++lane)
        {
            float* ring = ring_.data() + static_cast<std::size_t>(lane) * ringSize_;
            float* x = io.channels[lane];
            for (int i = 0; i < n; ++i)
            {
                const std::uint32_t at = writePos_ + static_cast<std::uint32_t>(i);
                ring[at & mask] = x[i];
                x[i] = config_.gain * ring[(at - delay) & mask];
            }
        }
        writePos_ += static_cast<std::uint32_t>(n);
    }
    if (config_.nonFinite && n > 0 && mainLanes > 0)
    {
        // Como output=nan del plugin de tortura (WS-020), con un Inf de cada signo para el saneado (WS-011 c).
        io.channels[0][n / 2] = std::numeric_limits<float>::quiet_NaN();
        io.channels[mainLanes - 1][n - 1] = std::numeric_limits<float>::infinity();
        io.channels[0][0] = -std::numeric_limits<float>::infinity();
    }
    position_ += n;
}
} // namespace backlinedsp::test
