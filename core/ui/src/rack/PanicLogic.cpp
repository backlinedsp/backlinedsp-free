#include "backlinedsp/ui/rack/PanicLogic.h"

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
        return std::to_string(total) + " s";
    if (total < 3600)
        return std::to_string(total / 60) + " min " + two(total % 60) + " s";
    return std::to_string(total / 3600) + " h " + two((total % 3600) / 60) + " min";
}

std::string panicStatusText(const PanicInfo& panic, std::int64_t nowLocalMs)
{
    if (!panic.on)
        return {};
    const auto elapsed = panicElapsedMs(panic, nowLocalMs);
    return elapsed < 0 ? "activo" : "activo \xc2\xb7 " + formatPanicDuration(elapsed);
}

std::string panicButtonText(const PanicInfo& panic, std::int64_t nowLocalMs)
{
    const std::string base = "P\xc3\x81NICO";
    return panic.on ? base + '\n' + panicStatusText(panic, nowLocalMs) : base;
}

std::string panicAccessibleName(const PanicInfo& panic, std::int64_t nowLocalMs)
{
    if (!panic.on)
        return "Bot\xc3\xb3n de p\xc3\xa1nico, desactivado";
    const auto elapsed = panicElapsedMs(panic, nowLocalMs);
    return elapsed < 0 ? "Bot\xc3\xb3n de p\xc3\xa1nico, activo"
                       : "Bot\xc3\xb3n de p\xc3\xa1nico, activo desde hace " + formatPanicDuration(elapsed);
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
    row.text = "Sin asignar";
    return row;
}

std::string panicLearnLockText(bool showMode)
{
    return showMode ? "Aprender el MIDI del p\xc3\xa1nico no est\xc3\xa1 disponible con el modo SHOW activo. "
                      "Un pedal ya asignado sigue funcionando."
                    : std::string{};
}
} // namespace backlinedsp::ui
