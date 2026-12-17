#include "backlinedsp/ui/rack/EditPanelLogic.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/DesignText.h"

#include "backlinedsp/ui/PluginFamily.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace backlinedsp::ui
{
// ---- PanelNav ----------------------------------------------------------------------------------------------------
void PanelNav::enter(PanelOrigin origin, PluginId plugin, ChannelId channel)
{
    if (!open_)
    {
        origin_ = origin;
        switches_ = 0;
    }
    open_ = true;
    plugin_ = plugin;
    channel_ = channel;
}

void PanelNav::switchTo(PluginId plugin, ChannelId channel)
{
    if (!open_)
        return;
    if (!(plugin == plugin_))
        ++switches_;
    plugin_ = plugin;
    channel_ = channel;
}

PanelOrigin PanelNav::close()
{
    const auto back = origin_;
    open_ = false;
    plugin_ = PluginId{};
    channel_ = ChannelId{};
    switches_ = 0;
    origin_ = PanelOrigin::Rack;
    return back;
}

// ---- Pestañas ----------------------------------------------------------------------------------------------------
std::vector<PanelTab> buildPanelTabs(const RackState& state, PluginId plugin, const std::vector<PluginId>& floating)
{
    std::vector<PanelTab> tabs;
    for (const auto& channel : state.channels)
    {
        const bool owns =
            std::any_of(channel.slots.begin(), channel.slots.end(), [&](const SlotView& s) { return s.id == plugin; });
        if (!owns)
            continue;
        for (const auto& slot : channel.slots)
        {
            PanelTab tab;
            tab.plugin = slot.id;
            tab.label = slot.label;
            tab.format = slot.format;
            tab.family = pluginFamily({}, slot.label);
            tab.bypass = slot.bypass;
            tab.listenBypass = slot.listenBypassKnown && slot.listenBypass; // WS-220 (b)
            tab.missing = slot.missing;
            tab.inactive = !slot.active;
            tab.current = slot.id == plugin;
            tab.floating = std::find(floating.begin(), floating.end(), slot.id) != floating.end();
            tabs.push_back(std::move(tab));
        }
        break;
    }
    return tabs;
}

std::vector<PanelChannelChoice> buildChannelChoices(const RackState& state, ChannelId current)
{
    std::vector<PanelChannelChoice> out;
    int number = 0;
    for (const auto& channel : state.channels)
    {
        ++number;
        PanelChannelChoice c;
        c.id = channel.id;
        c.number = number;
        c.name = channel.name;
        c.colourArgb = channel.colourArgb;
        c.current = channel.id == current;
        c.empty = channel.slots.empty();
        out.push_back(std::move(c));
    }
    return out;
}

std::optional<PluginId> pluginForChannelChoice(const RackState& state, ChannelId channel, int preferredSlot)
{
    for (const auto& c : state.channels)
        if (c.id == channel)
        {
            if (c.slots.empty())
                return std::nullopt;
            const int index = std::clamp(preferredSlot, 0, static_cast<int>(c.slots.size()) - 1);
            return c.slots[static_cast<std::size_t>(index)].id;
        }
    return std::nullopt;
}

int channelWindowStart(int count, int current, int maxButtons) noexcept
{
    if (maxButtons <= 0 || count <= maxButtons)
        return 0;
    const int start = current - maxButtons / 2;
    return std::clamp(start, 0, count - maxButtons);
}

// ---- Reparto del ancho -------------------------------------------------------------------------------------------
TabStripPlan planTabStrip(const std::vector<int>& ideal, int available, int minTab, int maxTab, int gap, int current)
{
    TabStripPlan plan;
    const int n = static_cast<int>(ideal.size());
    if (n == 0)
        return plan;
    available = std::max(available, 0);
    minTab = std::max(minTab, 1);
    maxTab = std::max(maxTab, minTab);
    gap = std::max(gap, 0);
    std::vector<int> want(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i)
        want[static_cast<std::size_t>(i)] = std::clamp(ideal[static_cast<std::size_t>(i)], minTab, maxTab);
    const int gaps = gap * (n - 1);
    const auto sumCapped = [&](int cap)
    {
        int s = 0;
        for (const int w : want)
            s += std::min(w, cap);
        return s;
    };
    std::vector<int> width(static_cast<std::size_t>(n));
    if (sumCapped(maxTab) + gaps <= available)
        width = want;
    else if (sumCapped(minTab) + gaps <= available)
    {
        // Mayor tope común que cabe (búsqueda binaria entre minTab y maxTab).
        int lo = minTab;
        int hi = maxTab;
        while (lo < hi)
        {
            const int mid = (lo + hi + 1) / 2;
            if (sumCapped(mid) + gaps <= available)
                lo = mid;
            else
                hi = mid - 1;
        }
        for (int i = 0; i < n; ++i)
            width[static_cast<std::size_t>(i)] = std::min(want[static_cast<std::size_t>(i)], lo);
    }
    else
        std::fill(width.begin(), width.end(), minTab);

    plan.tabs.resize(static_cast<std::size_t>(n));
    int x = 0;
    for (int i = 0; i < n; ++i)
    {
        plan.tabs[static_cast<std::size_t>(i)].x = x;
        plan.tabs[static_cast<std::size_t>(i)].width = width[static_cast<std::size_t>(i)];
        x += width[static_cast<std::size_t>(i)] + gap;
    }
    plan.contentWidth = x - gap;
    if (plan.contentWidth > available)
    {
        plan.scrolls = true;
        const int cur = std::clamp(current, 0, n - 1);
        const auto& c = plan.tabs[static_cast<std::size_t>(cur)];
        int offset = 0;
        if (c.x + c.width > available)
            offset = c.x + c.width - available;
        // Que asome algo de la siguiente (no al final) para que se vea que hay más
        offset = std::clamp(offset, 0, plan.contentWidth - available);
        plan.offset = offset;
        for (auto& t : plan.tabs)
            t.x -= offset;
    }
    for (auto& t : plan.tabs)
        t.visible = t.x >= 0 && t.x + t.width <= available;
    return plan;
}

// ---- Flotantes ---------------------------------------------------------------------------------------------------
std::optional<std::string> floatingKey(const RackState& state, PluginId plugin)
{
    int channelNumber = 0;
    for (const auto& channel : state.channels)
    {
        ++channelNumber;
        for (std::size_t i = 0; i < channel.slots.size(); ++i)
            if (channel.slots[i].id == plugin)
            {
                const auto& slot = channel.slots[i];
                const auto& identity = slot.uid.empty() ? slot.label : slot.uid;
                if (identity.empty())
                    return std::nullopt;
                std::string format = slot.format;
                std::transform(format.begin(), format.end(), format.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                return format + "|" + identity + "|c" + std::to_string(channelNumber) + "|s" + std::to_string(i);
            }
    }
    return std::nullopt;
}

FloatingSet::Result FloatingSet::open(PluginId plugin)
{
    if (contains(plugin))
        return Result::AlreadyOpen;
    if (ids_.size() >= limit_)
        return Result::LimitReached;
    ids_.push_back(plugin);
    return Result::Opened;
}

bool FloatingSet::close(PluginId plugin)
{
    const auto it = std::find(ids_.begin(), ids_.end(), plugin);
    if (it == ids_.end())
        return false;
    ids_.erase(it);
    setPanicHidden(plugin, false);
    setPanicOver(plugin, false);
    return true;
}

std::vector<PluginId> FloatingSet::closeAll()
{
    auto all = std::move(ids_);
    ids_.clear();
    panicHidden_.clear();
    panicOver_.clear();
    return all;
}

void FloatingSet::setPanicHidden(PluginId plugin, bool hidden)
{
    const auto it = std::find(panicHidden_.begin(), panicHidden_.end(), plugin);
    if (hidden && it == panicHidden_.end() && contains(plugin))
        panicHidden_.push_back(plugin);
    else if (!hidden && it != panicHidden_.end())
        panicHidden_.erase(it);
}

void FloatingSet::setPanicOver(PluginId plugin, bool over)
{
    const auto it = std::find(panicOver_.begin(), panicOver_.end(), plugin);
    if (over && it == panicOver_.end() && contains(plugin))
        panicOver_.push_back(plugin);
    else if (!over && it != panicOver_.end())
        panicOver_.erase(it);
}

bool FloatingSet::panicOver(PluginId plugin) const
{
    return std::find(panicOver_.begin(), panicOver_.end(), plugin) != panicOver_.end();
}

bool FloatingSet::panicHidden(PluginId plugin) const
{
    return std::find(panicHidden_.begin(), panicHidden_.end(), plugin) != panicHidden_.end();
}

bool FloatingSet::contains(PluginId plugin) const
{
    return std::find(ids_.begin(), ids_.end(), plugin) != ids_.end();
}

std::vector<PluginId> FloatingSet::prune(const RackState& state)
{
    std::vector<PluginId> gone;
    for (auto it = ids_.begin(); it != ids_.end();)
    {
        bool exists = false;
        for (const auto& channel : state.channels)
            for (const auto& slot : channel.slots)
                exists = exists || slot.id == *it;
        if (exists)
            ++it;
        else
        {
            gone.push_back(*it);
            setPanicHidden(*it, false);
            setPanicOver(*it, false);
            it = ids_.erase(it);
        }
    }
    return gone;
}

std::string floatingLimitText(std::size_t limit)
{
    return i18n::tr("app.plugin.floating.limit", {{"count", limit}});
}

namespace
{
int overlap(const FloatRect& a, const FloatRect& b, int& w, int& h)
{
    const int x0 = std::max(a.x, b.x);
    const int y0 = std::max(a.y, b.y);
    const int x1 = std::min(a.x + a.width, b.x + b.width);
    const int y1 = std::min(a.y + a.height, b.y + b.height);
    w = std::max(0, x1 - x0);
    h = std::max(0, y1 - y0);
    return w * h;
}
} // namespace

FloatRect planFloatingWindow(const std::optional<FloatRect>& saved, int naturalWidth, int naturalHeight,
                             const std::vector<FloatRect>& areas, int cascadeIndex)
{
    constexpr int kMinVisibleW = 120;
    constexpr int kMinVisibleH = 60;
    FloatRect out;
    out.width = std::max(naturalWidth, 0);
    out.height = std::max(naturalHeight, 0);
    if (areas.empty())
    {
        if (saved)
        {
            out.x = saved->x;
            out.y = saved->y;
        }
        return out;
    }
    const FloatRect* home = nullptr;
    if (saved)
    {
        const FloatRect probe{saved->x, saved->y, std::max(saved->width, kMinVisibleW),
                              std::max(saved->height, kMinVisibleH)};
        int bestArea = 0;
        for (const auto& a : areas)
        {
            int w = 0;
            int h = 0;
            const int o = overlap(probe, a, w, h);
            if (o > bestArea && w >= kMinVisibleW && h >= kMinVisibleH)
            {
                bestArea = o;
                home = &a;
            }
        }
        if (home != nullptr)
        {
            out.x = saved->x;
            out.y = saved->y;
        }
    }
    if (home == nullptr)
    {
        home = &areas.front();
        const int step = 32 * (std::max(cascadeIndex, 0) % 8);
        out.x = home->x + 40 + step;
        out.y = home->y + 40 + step;
    }
    // Con tamaño conocido, la ventana entera dentro del área útil (el motor también la acota, WS-115)
    if (out.width > 0 && out.x + out.width > home->x + home->width)
        out.x = std::max(home->x, home->x + home->width - out.width);
    if (out.height > 0 && out.y + out.height > home->y + home->height)
        out.y = std::max(home->y, home->y + home->height - out.height);
    out.x = std::max(out.x, home->x);
    out.y = std::max(out.y, home->y);
    return out;
}

// ---- Ajuste ------------------------------------------------------------------------------------------------------
FitState fitStateOf(double scale, bool clipped) noexcept
{
    if (clipped)
        return FitState::Scrollable;
    if (scale > 0.0 && scale < 0.995)
        return FitState::Scaled;
    return FitState::Natural;
}

TabStripPlan planWholeTabs(const std::vector<int>& ideal, int available, int minTab, int maxTab, int gap, int current,
                           int chipW)
{
    auto full = planTabStrip(ideal, available, minTab, maxTab, gap, current);
    if (!full.scrolls)
        return full;
    const int n = static_cast<int>(ideal.size());
    minTab = std::max(minTab, 1);
    gap = std::max(gap, 0);
    const int avail2 = std::max(0, available - std::max(chipW, 0) - gap);
    if (avail2 < minTab / 2)
    {
        // Ni una pestaña estrecha cabe junto al chip: sólo el chip «+N» (el menú las lista todas)
        TabStripPlan none;
        none.tabs.assign(static_cast<std::size_t>(n), TabSlot{});
        none.hidden = n;
        none.scrolls = true;
        return none;
    }
    const int k = std::clamp((avail2 + gap) / (minTab + gap), 1, n);
    const int cur = std::clamp(current, 0, n - 1);
    const int start = std::clamp(cur - (k - 1) / 2, 0, n - k);
    const std::vector<int> subset(ideal.begin() + start, ideal.begin() + start + k);
    auto sub = planTabStrip(subset, avail2, minTab, maxTab, gap, cur - start);
    TabStripPlan plan;
    plan.tabs.assign(static_cast<std::size_t>(n), TabSlot{});
    for (int i = 0; i < k; ++i)
    {
        auto& slot = plan.tabs[static_cast<std::size_t>(start + i)];
        slot = sub.tabs[static_cast<std::size_t>(i)];
        if (sub.scrolls) // una sola pestaña más ancha que el área: se estrecha, nunca se corta
        {
            slot.x = 0;
            slot.width = std::max(1, avail2);
        }
        slot.visible = true;
    }
    plan.contentWidth = sub.scrolls ? std::max(1, avail2) : sub.contentWidth;
    plan.hidden = n - k;
    plan.scrolls = plan.hidden > 0;
    return plan;
}

std::string fitCaption(double scale, bool clipped)
{
    switch (fitStateOf(scale, clipped))
    {
    case FitState::Scrollable:
        return i18n::tr("app.plugin.fit.scrollable");
    case FitState::Scaled:
        return i18n::tr("app.plugin.fit.scaled", {{"percent", formatPercentText(scale)}});
    default:
        return {};
    }
}

std::string activeTabTitle(const std::string& label, const std::string& format, double scale, bool clipped)
{
    std::string title = label;
    if (!format.empty())
        title = i18n::tr("app.plugin.tab.withFormat", {{"title", title}, {"format", format}});
    const auto caption = fitCaption(scale, clipped);
    if (!caption.empty())
        title = i18n::tr("app.plugin.tab.withCaption", {{"title", title}, {"caption", caption}});
    return title;
}
} // namespace backlinedsp::ui
