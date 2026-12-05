#include "audio/EngineStateMachine.h"

namespace backlinedsp::audio_detail
{
std::string_view toString(EngineState state) noexcept
{
    switch (state)
    {
    case EngineState::Closed:
        return "closed";
    case EngineState::Starting:
        return "starting";
    case EngineState::Running:
        return "running";
    case EngineState::DeviceLost:
        return "device-lost";
    case EngineState::Error:
        return "error";
    }
    return "unknown";
}

bool EngineStateMachine::isAllowed(EngineState from, EngineState to) noexcept
{
    if (from == to)
        return false;
    if (to == EngineState::Closed)
        return true; // close() siempre es válido
    switch (from)
    {
    case EngineState::Closed:
        return to == EngineState::Starting;
    case EngineState::Starting:
        return to == EngineState::Running || to == EngineState::Error || to == EngineState::DeviceLost;
    case EngineState::Running:
        return to == EngineState::Starting || to == EngineState::DeviceLost;
    case EngineState::DeviceLost:
    case EngineState::Error:
        return to == EngineState::Starting;
    }
    return false;
}

EngineState EngineStateMachine::state() const noexcept
{
    return state_.load(std::memory_order_acquire);
}

bool EngineStateMachine::transitionTo(EngineState to) noexcept
{
    const auto from = state_.load(std::memory_order_relaxed);
    if (!isAllowed(from, to))
        return false;
    state_.store(to, std::memory_order_release);
    return true;
}
} // namespace backlinedsp::audio_detail
