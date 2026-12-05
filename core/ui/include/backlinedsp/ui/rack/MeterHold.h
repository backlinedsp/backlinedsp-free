#pragma once

// WS-075: retención del pico y del clip de un medidor grande: el pico se sostiene 1,5 s
// y el indicador de clip 2 s desde la última vez que se tocó 0 dBFS. Lógica pura, sin JUCE: la alimenta la tira a 30
// Hz.

#include "backlinedsp/ui/MeterScale.h"

#include <cstdint>

namespace backlinedsp::ui
{
class MeterHold
{
public:
    static constexpr std::int64_t kPeakHoldMs = 1500;
    static constexpr std::int64_t kClipHoldMs = 2000;

    /// Alimenta con el pico actual (dB) y el instante (ms de un reloj monótono). Devuelve true si cambió algo visible
    /// (la línea de pico o el indicador de clip).
    bool update(float peakDb, std::int64_t nowMs) noexcept
    {
        const float before = holdDb_;
        const bool clipBefore = clip_;
        const float peak = clampDb(peakDb);
        if (peak >= holdDb_ || nowMs - holdAtMs_ >= kPeakHoldMs)
        {
            holdDb_ = peak;
            holdAtMs_ = nowMs;
        }
        if (peak >= kRedFromDb)
            clipUntilMs_ = nowMs + kClipHoldMs;
        clip_ = nowMs < clipUntilMs_;
        return before != holdDb_ || clipBefore != clip_;
    }

    /// Apaga el indicador de clip (un toque en la caja de clip).
    void clearClip() noexcept
    {
        clipUntilMs_ = 0;
        clip_ = false;
    }
    void reset() noexcept
    {
        *this = MeterHold{};
    }

    [[nodiscard]] float holdDb() const noexcept
    {
        return holdDb_;
    }
    [[nodiscard]] bool clip() const noexcept
    {
        return clip_;
    }

private:
    float holdDb_ = kMinDb;
    std::int64_t holdAtMs_ = 0;
    std::int64_t clipUntilMs_ = 0;
    bool clip_ = false;
};
} // namespace backlinedsp::ui
