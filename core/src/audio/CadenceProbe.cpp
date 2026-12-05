#include "audio/CadenceProbe.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::audio_detail
{
CadenceVerdict evaluateCadence(const CadenceMeasurement& measurement, double sampleRate) noexcept
{
    CadenceVerdict verdict;
    if (measurement.callbacks == 0 || measurement.elapsedNs <= 0 || sampleRate <= 0.0)
        return verdict;

    const double elapsedSeconds = static_cast<double>(measurement.elapsedNs) / 1.0e9;
    const double expected = elapsedSeconds * sampleRate;
    const double delivered = static_cast<double>(measurement.samples);
    const double meanBlock = delivered / static_cast<double>(measurement.callbacks);
    const double periodSeconds = elapsedSeconds / static_cast<double>(measurement.callbacks);

    verdict.deliveredRatio = delivered / expected;
    verdict.measuredPeriodMs = static_cast<float>(periodSeconds * 1000.0);
    verdict.effectiveBufferSize = static_cast<int>(std::lround(periodSeconds * sampleRate));
    const double tolerance = std::max(kMaxDeliveryDeficit * expected, kWindowEdgeBlocks * meanBlock);
    verdict.ok = expected - delivered <= tolerance;
    return verdict;
}

int nextLargerBufferSize(std::span<const int> available, int current) noexcept
{
    int best = 0;
    for (const int size : available)
        if (size > current && (best == 0 || size < best))
            best = size;
    return best;
}

int nextBufferSizeToTry(std::span<const int> available, int current, const CadenceVerdict& verdict,
                        int defaultSize) noexcept
{
    const int next = nextLargerBufferSize(available, current);
    if (next == 0)
        return 0;
    int largest = 0;
    for (const int size : available)
        largest = std::max(largest, size);

    int target = 0;
    if (verdict.effectiveBufferSize > current && verdict.effectiveBufferSize <= largest)
        target = static_cast<int>(std::lround(verdict.effectiveBufferSize * (1.0 - kEffectiveSizeTolerance)));
    else if (defaultSize > current)
        target = defaultSize; // cadencia inutilizable: el tamaño nativo del driver
    if (target <= current)
        return next;
    const int covering = nextLargerBufferSize(available, target - 1);
    return covering != 0 ? covering : next;
}
} // namespace backlinedsp::audio_detail
