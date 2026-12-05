#include "audio/MeterBank.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::audio_detail
{
namespace
{
const float* channelData(const DeviceBlock& block, bool isInput, int channel) noexcept
{
    if (isInput)
        return channel < block.numInputs && block.inputs != nullptr ? block.inputs[channel] : nullptr;
    return channel < block.numOutputs && block.outputs != nullptr ? block.outputs[channel] : nullptr;
}

void fetchMax(std::atomic<float>& target, float value) noexcept
{
    auto current = target.load(std::memory_order_relaxed);
    while (value > current && !target.compare_exchange_weak(current, value, std::memory_order_relaxed))
    {
    }
}
} // namespace

void MeterBank::prepare(std::span<const int> activeInputs, std::span<const int> activeOutputs, double sampleRate)
{
    count_ = activeInputs.size() + activeOutputs.size();
    meters_ = std::make_unique<Meter[]>(count_);
    std::size_t i = 0;
    for (const int ch : activeInputs)
    {
        auto& m = meters_[i++];
        m.key = MeterKey{MeterPoint::PhysicalInput, static_cast<std::uint32_t>(ch + 1), 0};
        m.isInput = true;
        m.channel = ch;
    }
    for (const int ch : activeOutputs)
    {
        auto& m = meters_[i++];
        m.key = MeterKey{MeterPoint::PhysicalOutput, static_cast<std::uint32_t>(ch + 1), 0};
        m.isInput = false;
        m.channel = ch;
    }
    const auto perPublication = sampleRate > 0.0 ? std::lround(sampleRate / kMeterRateHz) : 1L;
    samplesPerPublication_ = static_cast<int>(std::max(1L, perPublication));
    chunkFill_ = 0;
    slotPos_ = 0;
    slotsFilled_ = 0;
    publications_.store(0, std::memory_order_relaxed);
}

void MeterBank::process(const DeviceBlock& block) noexcept
{
    if (count_ == 0 || block.numSamples <= 0)
        return;

    // Pico: fetch-max una vez por bloque y canal (contrato de Meters.h).
    for (std::size_t i = 0; i < count_; ++i)
    {
        auto& m = meters_[i];
        if (const float* data = channelData(block, m.isInput, m.channel))
        {
            float blockPeak = 0.0f;
            for (int s = 0; s < block.numSamples; ++s)
                blockPeak = std::max(blockPeak, std::fabs(data[s]));
            fetchMax(m.peak, blockPeak);
        }
    }

    // RMS: el bloque se parte en la frontera de cada tramo para que todos los tramos tengan exactamente
    // samplesPerPublication_ muestras, sea cual sea el tamaño de bloque del driver.
    int pos = 0;
    while (pos < block.numSamples)
    {
        const int take = std::min(block.numSamples - pos, samplesPerPublication_ - chunkFill_);
        for (std::size_t i = 0; i < count_; ++i)
        {
            auto& m = meters_[i];
            if (const float* data = channelData(block, m.isInput, m.channel))
            {
                double sum = 0.0;
                for (int s = pos; s < pos + take; ++s)
                    sum += static_cast<double>(data[s]) * static_cast<double>(data[s]);
                m.chunkSumSquares += sum;
            }
        }
        chunkFill_ += take;
        pos += take;
        if (chunkFill_ == samplesPerPublication_)
        {
            publish();
            chunkFill_ = 0;
        }
    }
}

void MeterBank::publish() noexcept
{
    slotsFilled_ = std::min(slotsFilled_ + 1, kRmsWindowSlots);
    const double windowSamples = static_cast<double>(slotsFilled_) * samplesPerPublication_;
    for (std::size_t i = 0; i < count_; ++i)
    {
        auto& m = meters_[i];
        m.slotSumSquares[static_cast<std::size_t>(slotPos_)] = m.chunkSumSquares;
        m.chunkSumSquares = 0.0;
        double windowSum = 0.0;
        for (const double slot : m.slotSumSquares)
            windowSum += slot;
        m.rms.store(static_cast<float>(std::sqrt(windowSum / windowSamples)), std::memory_order_relaxed);
    }
    slotPos_ = (slotPos_ + 1) % kRmsWindowSlots;
    publications_.fetch_add(1, std::memory_order_release);
}

std::size_t MeterBank::meterCount() const
{
    return count_;
}

std::size_t MeterBank::readMeters(std::span<MeterReading> out)
{
    const auto n = std::min(out.size(), count_);
    for (std::size_t i = 0; i < n; ++i)
    {
        auto& m = meters_[i];
        out[i].key = m.key;
        out[i].peak = m.peak.exchange(0.0f, std::memory_order_relaxed);
        out[i].rms = m.rms.load(std::memory_order_relaxed);
    }
    return n;
}

std::uint64_t MeterBank::publications() const noexcept
{
    return publications_.load(std::memory_order_acquire);
}

int MeterBank::samplesPerPublication() const noexcept
{
    return samplesPerPublication_;
}
} // namespace backlinedsp::audio_detail
