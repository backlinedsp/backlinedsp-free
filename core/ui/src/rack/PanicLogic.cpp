#include "backlinedsp/ui/rack/PanicLogic.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <algorithm>
#include <chrono>

namespace backlinedsp::ui
{
std::int64_t steadyNowMs() noexcept
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::int64_t panicElapsedMs(const PanicInfo& panic, std::int64_t nowLocalMs) noexcept
{
    if (!panic.on || !panic.sinceMs || panic.clockMs == 0 || panic.clockLocalMs == 0)
        return -1;
    const auto base = panic.clockMs > *panic.sinceMs ? static_cast<std::int64_t>(panic.clockMs - *panic.sinceMs) : 0;
    const auto local = std::max<std::int64_t>(0, nowLocalMs - panic.clockLocalMs);
    return base + local;
}

std::string formatPanicDuration(std::int64_t elapsedMs)
{
    const std::int64_t total = std::max<std::int64_t>(0, elapsedMs) / 1000;
    const auto two = [](std::int64_t v) { return (v < 10 ? "0" : "") + std::to_string(v); };
    if (total < 60)
    {
        const auto seconds = std::to_string(total);
        return i18n::tr("app.panic.duration.seconds", {{"seconds", std::string_view(seconds)}});
    }
    if (total < 3600)
    {
        const auto minutes = std::to_string(total / 60);
        const auto seconds = two(total % 60);
        return i18n::tr("app.panic.duration.minutes",
                        {{"minutes", std::string_view(minutes)}, {"seconds", std::string_view(seconds)}});
    }
    const auto hours = std::to_string(total / 3600);
    const auto minutes = two((total % 3600) / 60);
    return i18n::tr("app.panic.duration.hours",
                    {{"hours", std::string_view(hours)}, {"minutes", std::string_view(minutes)}});
}

std::string panicStatusText(const PanicInfo& panic, std::int64_t nowLocalMs)
{
    if (!panic.on)
        return {};
    const auto elapsed = panicElapsedMs(panic, nowLocalMs);
    if (elapsed < 0)
        return i18n::tr("app.panic.status.active");
    const auto time = formatPanicDuration(elapsed);
    return i18n::tr("app.panic.status.activeFor", {{"time", std::string_view(time)}});
}

std::string panicButtonText(const PanicInfo& panic, std::int64_t nowLocalMs)
{
    if (!panic.on)
        return i18n::tr("app.panic.button");
    const auto status = panicStatusText(panic, nowLocalMs);
    return i18n::tr("app.panic.button.on", {{"status", std::string_view(status)}});
}

std::string panicAccessibleName(const PanicInfo& panic, std::int64_t nowLocalMs)
{
    if (!panic.on)
        return i18n::tr("app.panic.a11y.off");
    const auto elapsed = panicElapsedMs(panic, nowLocalMs);
    if (elapsed < 0)
        return i18n::tr("app.panic.a11y.on");
    const auto time = formatPanicDuration(elapsed);
    return i18n::tr("app.panic.a11y.onFor", {{"time", std::string_view(time)}});
}

std::string panicHoldHint()
{
    return i18n::tr("app.panic.holdHint");
}

std::vector<std::uint32_t> panicBindingIds(const ControlInfo& control)
{
    std::vector<std::uint32_t> ids;
    for (const auto& binding : control.bindings)
        if (binding.action.kind == ControlActionKind::Panic)
            ids.push_back(binding.id);
    return ids;
}

PanicBindingRow describePanicBinding(const ControlInfo& control, bool learning)
{
    PanicBindingRow row;
    row.learning = learning;
    for (const auto& binding : control.bindings)
        if (binding.action.kind == ControlActionKind::Panic)
        {
            row.assigned = true;
            row.text = describeMidiSource(binding.source);
            return row;
        }
    row.text = i18n::tr("app.panic.binding.unassigned");
    return row;
}

std::string panicLearnLockText(bool showMode)
{
    return showMode ? i18n::tr("app.panic.learnLock") : std::string{};
}
} // namespace backlinedsp::ui
