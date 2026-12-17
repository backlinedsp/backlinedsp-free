#include "backlinedsp/ui/rack/CardLogic.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/PluginFamily.h"

#include <algorithm>
#include <cctype>

namespace backlinedsp::ui
{
namespace
{
bool isFailedInstance(SlotInstance instance) noexcept
{
    return instance == SlotInstance::LoadFailed || instance == SlotInstance::LayoutUnsupported ||
           instance == SlotInstance::FormatUnavailable || instance == SlotInstance::NotInCatalog;
}

std::string lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}
} // namespace

CardState cardStateOf(const SlotView& slot, bool sanitizedNow)
{
    if (!slot.active || (slot.instance == SlotInstance::None && !slot.missing))
        return CardState::Inactive;
    if (slot.missing || isFailedInstance(slot.instance))
        return CardState::Failed;
    if (slot.instance == SlotInstance::Loading)
        return CardState::Loading;
    if (sanitizedNow)
        return CardState::Sanitized;
    return slot.shownBypass() ? CardState::Bypass : CardState::Active;
}

std::string cardReasonOf(const SlotView& slot)
{
    if (slot.missing)
        return i18n::tr("app.plugin.card.reason.missing");
    switch (slot.instance)
    {
    case SlotInstance::NotInCatalog:
        return i18n::tr("app.plugin.card.reason.notInCatalog");
    case SlotInstance::LoadFailed:
        return i18n::tr("app.plugin.card.reason.loadFailed");
    case SlotInstance::LayoutUnsupported:
        return i18n::tr("app.plugin.card.reason.layoutUnsupported");
    case SlotInstance::FormatUnavailable:
        return i18n::tr("app.plugin.card.reason.formatUnavailable");
    default:
        return {};
    }
}

double cardLatencyOf(const SlotView& slot) noexcept
{
    if (!slot.active || slot.missing || slot.instance != SlotInstance::Ready)
        return -1.0;
    return std::max(0.0, static_cast<double>(slot.latencyMs));
}

PluginFamily cardFamilyOf(const SlotView& slot, std::span<const PluginDescription> catalog)
{
    for (const auto& entry : catalog)
        if (entry.ref.uid == slot.uid && !slot.uid.empty() && toString(entry.ref.format) == slot.format)
            return pluginFamily(entry.category, entry.ref.name.empty() ? slot.label : entry.ref.name);
    return pluginFamily({}, slot.label);
}

bool SanitizeTracker::update(PluginId plugin, int nonFiniteBlocks, std::int64_t nowMs)
{
    auto it = entries_.find(plugin.value);
    if (it == entries_.end())
    {
        entries_[plugin.value] = {nonFiniteBlocks, 0}; // primera vez: sin historia, no cuenta
        return false;
    }
    if (nonFiniteBlocks > it->second.lastCount)
        it->second.untilMs = nowMs + kHoldMs;
    it->second.lastCount = nonFiniteBlocks;
    return nowMs < it->second.untilMs;
}

bool SanitizeTracker::active(PluginId plugin, std::int64_t nowMs) const
{
    const auto it = entries_.find(plugin.value);
    return it != entries_.end() && nowMs < it->second.untilMs;
}

bool SanitizeTracker::anyActive(std::int64_t nowMs) const
{
    return std::any_of(entries_.begin(), entries_.end(), [&](const auto& e) { return nowMs < e.second.untilMs; });
}

void SanitizeTracker::forget(PluginId plugin)
{
    entries_.erase(plugin.value);
}

std::vector<ParamView> miniPanelParams(const PluginDetail& detail, const std::vector<ParamId>& keyIds, int k)
{
    std::vector<ParamView> out;
    k = std::clamp(k, 0, 8);
    for (const auto id : keyIds)
    {
        if (static_cast<int>(out.size()) >= k)
            break;
        const auto it =
            std::find_if(detail.params.begin(), detail.params.end(), [&](const ParamView& p) { return p.id == id; });
        if (it == detail.params.end() || it->hidden || it->readOnly)
            continue;
        out.push_back(*it);
    }
    return out;
}

std::string paramDisplayName(const std::string& name)
{
    const auto bar = name.rfind('|');
    return bar == std::string::npos ? name : name.substr(bar + 1);
}

bool paramIsBipolar(const ParamView& param)
{
    const auto name = lower(paramDisplayName(param.name));
    return name == "pan" || name == "balance" || name == "paneo" || name == "balanza";
}
} // namespace backlinedsp::ui
