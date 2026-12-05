#include "backlinedsp/ui/WheelLatch.h"

namespace backlinedsp::ui
{
namespace
{
std::function<std::int64_t()>& clockHook()
{
    static std::function<std::int64_t()> hook;
    return hook;
}
} // namespace

JUCE_IMPLEMENT_SINGLETON(WheelLatch)

WheelLatch::WheelLatch()
{
    juce::Desktop::getInstance().addGlobalMouseListener(this);
    installed_ = true;
}

WheelLatch::~WheelLatch()
{
    if (installed_ && juce::MessageManager::getInstanceWithoutCreating() != nullptr)
        juce::Desktop::getInstance().removeGlobalMouseListener(this);
    clearSingletonInstance();
}

void WheelLatch::ensureInstalled()
{
    (void)getInstance();
}

std::int64_t WheelLatch::nowMs()
{
    if (const auto& hook = clockHook())
        return hook();
    return static_cast<std::int64_t>(juce::Time::getMillisecondCounterHiRes());
}

void WheelLatch::setClockForTesting(std::function<std::int64_t()> clock)
{
    clockHook() = std::move(clock);
}

void WheelLatch::noteWheel() noexcept
{
    last_.has = true;
    last_.ms = nowMs();
    ++last_.seq;
}

void WheelLatch::resetForTesting() noexcept
{
    last_ = {};
}
} // namespace backlinedsp::ui
