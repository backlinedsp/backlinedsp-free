#include "backlinedsp/ui/rack/FaderGestureLogic.h"

#include <cmath>

namespace backlinedsp::ui::fader
{
float gripExtent(float thumbExtent, float ctl) noexcept
{
    return thumbExtent > ctl ? thumbExtent : ctl;
}

Grip gripAt(float pos, float thumbCentre, float thumbExtent, float ctl) noexcept
{
    const float half = gripExtent(thumbExtent, ctl) * 0.5f;
    const float offset = pos - thumbCentre;
    return {offset >= -half && offset <= half, offset};
}

float wheelStepDb(const WheelInput& in, float& accumulatorDb, float notchDb, float fineDb,
                  float smoothQuantumDb) noexcept
{
    if (in.isInertial || !(in.deltaY == in.deltaY) || in.deltaY == 0.0f)
        return 0.0f;
    const float dir = (in.deltaY > 0.0f ? 1.0f : -1.0f) * (in.isReversed ? -1.0f : 1.0f);
    if (!in.isSmooth)
        return dir * (in.shift ? fineDb : notchDb);

    // Suave: acumulado en dB, aplicado en décimas completas.
    const float scale = in.shift ? 0.1f : 1.0f;
    accumulatorDb += (in.isReversed ? -in.deltaY : in.deltaY) * kWheelSmoothDbPerUnit * scale;
    const float units = std::trunc(accumulatorDb / smoothQuantumDb + (accumulatorDb < 0.0f ? -1e-3f : 1e-3f));
    const float step = units * smoothQuantumDb;
    accumulatorDb -= step;
    return step;
}

bool wheelGoesToControl(const WheelGate& g, std::int64_t hoverMs, std::int64_t quietMs) noexcept
{
    if (g.nowMs - g.hoverSinceMs < hoverMs)
        return false;
    if (!g.hasPrevious || g.previousWasOwn)
        return true;
    return g.nowMs - g.previousMs >= quietMs;
}

bool wheelGestureEnded(std::int64_t nowMs, std::int64_t lastWheelMs, std::int64_t endMs) noexcept
{
    return nowMs - lastWheelMs >= endMs;
}
} // namespace backlinedsp::ui::fader
