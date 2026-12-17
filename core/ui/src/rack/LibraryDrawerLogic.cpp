#include "backlinedsp/ui/rack/LibraryDrawerLogic.h"

#include "backlinedsp/i18n/I18n.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
int libraryDrawerWidth(int hostWidth, bool touch) noexcept
{
    const int lo = touch ? 400 : 360;
    const int hi = touch ? 560 : 480;
    const double share = touch ? 0.45 : 0.40;
    const int wanted = static_cast<int>(std::floor(share * static_cast<double>(hostWidth) + 0.5));
    return std::min(std::max(hostWidth, 0), std::clamp(wanted, lo, hi));
}

int activeFilterCount(const LibraryFilter& filter) noexcept
{
    int n = 0;
    n += filter.format ? 1 : 0;
    n += filter.vendor.empty() ? 0 : 1;
    n += filter.category.empty() ? 0 : 1;
    n += filter.favoritesOnly ? 1 : 0;
    n += filter.recentOnly ? 1 : 0;
    n += filter.maxLatencyMs ? 1 : 0;
    return n;
}

std::string filtersButtonText(int activeFilters)
{
    return activeFilters > 0 ? i18n::tr("app.library.filters.labelCount", {{"active", activeFilters}})
                             : i18n::tr("app.library.filters.label");
}

int filterChipsThatFit(std::span<const int> widths, int available, int gap, int moreWidth) noexcept
{
    int used = moreWidth;
    int fit = 0;
    for (const int w : widths)
    {
        if (used + gap + w > available)
            break;
        used += gap + w;
        ++fit;
    }
    return fit;
}

std::vector<AddTarget> addTargets(const RackState& state)
{
    std::vector<AddTarget> out;
    int n = 0;
    for (const auto& c : state.channels)
    {
        ++n;
        AddTarget t;
        t.channel = c.id;
        t.label = std::to_string(n);
        if (!c.name.empty())
            t.label += " \xC2\xB7 " + c.name;
        t.editable = c.shape == ChannelShape::Linear;
        out.push_back(std::move(t));
    }
    return out;
}

bool latencyExceedsBudget(const PluginDescription& plugin, float budgetMs) noexcept
{
    const auto ms = pluginLatencyMs(plugin);
    return ms && budgetMs > 0.0f && *ms > static_cast<double>(budgetMs) + 0.05;
}

KeyChips previewKeyChips(const LibraryPrefs& prefs, const PluginKey& key, const std::vector<ParamView>* loaded)
{
    KeyChips out;
    if (loaded != nullptr && !loaded->empty())
    {
        const auto ids = KeyParamsProfile::resolve(prefs, key, *loaded);
        for (const auto id : ids)
            for (const auto& p : *loaded)
                if (p.id == id)
                {
                    const auto bar = p.name.find('|'); // «Grupo|Nombre»: el chip lleva sólo el nombre
                    out.labels.push_back(bar == std::string::npos ? p.name : p.name.substr(bar + 1));
                    break;
                }
        if (!out.labels.empty())
            out.source =
                KeyParamsProfile::isCustom(prefs, key) ? KeyChips::Source::Profile : KeyChips::Source::Heuristic;
        return out;
    }
    if (const auto* profile = prefs.keyParamsOf(key); profile != nullptr && !profile->empty())
    {
        out.source = KeyChips::Source::Profile;
        for (const auto id : *profile)
        {
            if (static_cast<int>(out.labels.size()) >= kMaxKeyParams)
                break;
            out.labels.push_back(i18n::tr("app.library.preview.param", {{"id", std::string_view(toString(id))}}));
        }
    }
    return out;
}

std::string libraryCardMeta(const PluginDescription& plugin)
{
    const auto family = categoryLabel(plugin);
    if (plugin.ref.vendor.empty())
        return family;
    return plugin.ref.vendor + " \xC2\xB7 " + family;
}
} // namespace backlinedsp::ui
