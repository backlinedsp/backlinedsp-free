#include "audio/XrunDetector.h"

#include <algorithm>

namespace backlinedsp::audio_detail
{
void XrunDetector::prepare(double sampleRate) noexcept
{
    nsPerSample_ = sampleRate > 0.0 ? 1.0e9 / sampleRate : 1.0e9 / 48000.0;
    hasPrevious_.store(false, std::memory_order_relaxed);
    previousStartNs_ = 0;
    cpuLoadState_ = 0.0;
    callbacks_.store(0, std::memory_order_relaxed);
    samples_.store(0, std::memory_order_relaxed);
    cpuLoad_.store(0.0f, std::memory_order_relaxed);
    // WS-112: ventana de 1 s desde cero (con el callback parado nadie más la toca)
    windowStarted_.store(false, std::memory_order_relaxed);
    windowStartNs_ = 0;
    windowGapNs_ = 0;
    windowCallbackNs_ = 0;
    lastWindowGapNs_.store(0, std::memory_order_relaxed);
    lastWindowCallbackNs_.store(0, std::memory_order_relaxed);
    // WS-153: la gracia se arma en el primer callback (hasPrevious_ = false)
    streamStartNs_ = 0;
    graceUntilNs_ = 0;
    previousOverran_ = false;
    previousCallbackNs_ = 0;
    resetCounters();
}

void XrunDetector::restart() noexcept
{
    hasPrevious_.store(false, std::memory_order_relaxed); // WS-153: y el próximo callback rearma la gracia
}

XrunFlags XrunDetector::record(std::int64_t startNs, std::int64_t endNs, int numSamples) noexcept
{
    XrunFlags flags;
    callbacks_.fetch_add(1, std::memory_order_relaxed);
    if (numSamples <= 0)
        return flags;
    samples_.fetch_add(static_cast<std::uint64_t>(numSamples), std::memory_order_relaxed);

    const auto periodNs = static_cast<std::int64_t>(numSamples * nsPerSample_);
    const auto callbackNs = endNs - startNs;
    const bool hasPrevious = hasPrevious_.load(std::memory_order_relaxed);

    // WS-153: primer callback de un arranque del stream (tras prepare() o restart()): arma la ventana de gracia.
    if (!hasPrevious)
    {
        streamStartNs_ = startNs;
        graceUntilNs_ = startNs + kXrunStartupGraceNs;
        previousOverran_ = false;
    }
    const bool inGrace = startNs < graceUntilNs_;
    flags.periodNs = periodNs;
    flags.sinceStreamStartNs = startNs - streamStartNs_;

    // WS-112: ventana de 1 s. Si ya se cumplió, se publican sus máximos y este callback abre la siguiente.
    if (!windowStarted_.load(std::memory_order_relaxed))
    {
        windowStarted_.store(true, std::memory_order_relaxed);
        windowStartNs_ = startNs;
    }
    else if (startNs - windowStartNs_ >= kXrunWindowNs)
    {
        lastWindowGapNs_.store(windowGapNs_, std::memory_order_relaxed);
        lastWindowCallbackNs_.store(windowCallbackNs_, std::memory_order_relaxed);
        windowGapNs_ = 0;
        windowCallbackNs_ = 0;
        windowStartNs_ = startNs;
    }

    if (hasPrevious)
    {
        flags.gapNs = startNs - previousStartNs_;
        storeMax(maxGapNs_, flags.gapNs);
        windowGapNs_ = std::max(windowGapNs_, flags.gapNs);
        if (flags.gapNs > 2 * periodNs)
        {
            flags.gap = true;
            gaps_.fetch_add(1, std::memory_order_relaxed);
            // WS-153: el hueco tras una sobrecarga es su consecuencia (ya contada) si, quitando lo que duró ese
            // callback, la espera no pasa de 2 periodos: no se cuenta dos veces. Si además el sistema tardó, cuenta.
            if (previousOverran_ && flags.gapNs - previousCallbackNs_ <= 2 * periodNs)
                flags.gapClass = XrunClass::None;
            else if (flags.gapNs > kXrunInterruptionNs)
            {
                flags.gapClass = XrunClass::Interruption;
                interruptions_.fetch_add(1, std::memory_order_relaxed);
            }
            else if (inGrace)
            {
                flags.gapClass = XrunClass::Startup;
                startupXruns_.fetch_add(1, std::memory_order_relaxed);
            }
            else
            {
                flags.gapClass = XrunClass::Late;
                lateCallbacks_.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
    previousStartNs_ = startNs;
    hasPrevious_.store(true, std::memory_order_relaxed);

    storeMax(maxCallbackNs_, callbackNs);
    windowCallbackNs_ = std::max(windowCallbackNs_, callbackNs);
    if (callbackNs > periodNs)
    {
        flags.overrun = true;
        overruns_.fetch_add(1, std::memory_order_relaxed);
        flags.overrunClass = inGrace ? XrunClass::Startup : XrunClass::Overload; // WS-153
        (inGrace ? startupXruns_ : overloads_).fetch_add(1, std::memory_order_relaxed);
    }
    previousOverran_ = flags.overrun; // WS-153
    previousCallbackNs_ = callbackNs;

    // Suavizado exponencial con constante de tiempo fija, independiente del tamaño de bloque.
    if (periodNs > 0)
    {
        const double period = static_cast<double>(periodNs);
        const double alpha = period / (kCpuLoadSmoothingMs * 1.0e6 + period);
        cpuLoadState_ += alpha * (static_cast<double>(callbackNs) / period - cpuLoadState_);
        cpuLoad_.store(static_cast<float>(cpuLoadState_), std::memory_order_relaxed);
    }
    return flags;
}

XrunSnapshot XrunDetector::snapshot() const noexcept
{
    XrunSnapshot s;
    s.callbacks = callbacks_.load(std::memory_order_relaxed);
    s.samples = samples_.load(std::memory_order_relaxed);
    s.overruns = overruns_.load(std::memory_order_relaxed);
    s.gaps = gaps_.load(std::memory_order_relaxed);
    s.maxGapNs = maxGapNs_.load(std::memory_order_relaxed);
    s.maxCallbackNs = maxCallbackNs_.load(std::memory_order_relaxed);
    s.cpuLoad = cpuLoad_.load(std::memory_order_relaxed);
    s.windowMaxGapNs = lastWindowGapNs_.load(std::memory_order_relaxed);           // WS-112
    s.windowMaxCallbackNs = lastWindowCallbackNs_.load(std::memory_order_relaxed); // WS-112
    s.overloads = overloads_.load(std::memory_order_relaxed);                      // WS-153
    s.lateCallbacks = lateCallbacks_.load(std::memory_order_relaxed);
    s.startupXruns = startupXruns_.load(std::memory_order_relaxed);
    s.interruptions = interruptions_.load(std::memory_order_relaxed);
    return s;
}

void XrunDetector::resetCounters() noexcept
{
    overruns_.store(0, std::memory_order_relaxed);
    gaps_.store(0, std::memory_order_relaxed);
    maxGapNs_.store(0, std::memory_order_relaxed);
    maxCallbackNs_.store(0, std::memory_order_relaxed);
    overloads_.store(0, std::memory_order_relaxed); // WS-153
    lateCallbacks_.store(0, std::memory_order_relaxed);
    startupXruns_.store(0, std::memory_order_relaxed);
    interruptions_.store(0, std::memory_order_relaxed);
}

void XrunDetector::storeMax(std::atomic<std::int64_t>& target, std::int64_t value) noexcept
{
    auto current = target.load(std::memory_order_relaxed);
    while (value > current && !target.compare_exchange_weak(current, value, std::memory_order_relaxed))
    {
    }
}
} // namespace backlinedsp::audio_detail
