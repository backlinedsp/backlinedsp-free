#include "backlinedsp/ui/rack/PanelSideLogic.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace backlinedsp::ui
{
namespace
{
const ChannelView* findChannel(const RackState& rack, ChannelId channel)
{
    for (const auto& c : rack.channels)
        if (c.id == channel)
            return &c;
    return nullptr;
}

bool hasPlugin(const ChannelView& channel, PluginId plugin)
{
    return std::any_of(channel.slots.begin(), channel.slots.end(), [&](const SlotView& s) { return s.id == plugin; });
}
} // namespace

namespace
{
constexpr int kExtraNormal[kPanelFaderSizes] = {0, 28, 60}; // 68 / 96 / 128 con la franja
constexpr int kExtraTouch[kPanelFaderSizes] = {0, 28, 58};  // 82 / 110 / 140 con la franja
} // namespace

int panelFaderSizeClamp(int size) noexcept
{
    return size >= 0 && size < kPanelFaderSizes ? size : kPanelFaderSizeDefault;
}

int panelFaderExtra(bool touch, int size) noexcept
{
    const int i = panelFaderSizeClamp(size);
    return touch ? kExtraTouch[i] : kExtraNormal[i];
}

int panelFaderSizeNearest(bool touch, int extraPx) noexcept
{
    int best = 0;
    int bestDist = std::abs(extraPx - panelFaderExtra(touch, 0));
    for (int i = 1; i < kPanelFaderSizes; ++i)
    {
        const int d = std::abs(extraPx - panelFaderExtra(touch, i));
        if (d < bestDist)
        {
            best = i;
            bestDist = d;
        }
    }
    return best;
}

int panelMeterGrowth(int extra) noexcept
{
    return std::max(0, extra) / 6;
}

int panelFaderGrowth(int extra) noexcept
{
    return std::max(0, extra) / 2;
}

PanelSideWidths panelSideWidths(int ctl, int gap, bool stage, int meterWidth, int extra, int edge) noexcept
{
    PanelSideWidths w;
    w.expanded = 5 * ctl;
    w.rail = ctl + 8;
    w.right = 2 * ctl + gap + std::max(0, extra);
    w.gap = gap;
    w.edge = edge > 0 ? edge : gap;
    if (stage)
    {
        // WS-214: franja y columna derecha de un mismo ancho: margen, medidor, hueco y un fader de `ctl` de ancho
        w.strip = 2 * kPanelColumnInset + std::max(1, meterWidth / 2) + kPanelColumnMeterGap + ctl + std::max(0, extra);
        w.right = w.strip;
    }
    return w;
}

PanelChannelPlan planPanelChannelRail(int width, int height, int ctl, int gap, int meterWidth) noexcept
{
    PanelChannelPlan p;
    const int inset = kPanelColumnInset;
    const int inner = std::max(0, width - 2 * inset);
    p.fold = {inset, inset, inner, ctl};
    const int muteY = std::max(inset + ctl + gap, height - inset - ctl);
    p.mute = {inset, muteY, inner, ctl};
    const int y0 = inset + ctl + gap;
    const int zoneH = std::max(0, muteY - gap - y0);
    p.zone = {inset, y0, inner, zoneH};
    const int mw = std::min(inner, std::max(1, meterWidth / 2));
    if (zoneH >= 2 * ctl)
    {
        p.meterOut = {inset + (inner - mw) / 2, y0, mw, zoneH};
        p.fits = true;
    }
    return p;
}

PanelChannelPlan planPanelChannelColumn(int width, int height, int ctl, int gap, int meterWidth, int faderMin,
                                        int valueLine, bool fold, bool inputMeter, int labelH, int extra) noexcept
{
    PanelChannelPlan p;
    const int inset = kPanelColumnInset;
    const int inner = std::max(0, width - 2 * inset);
    int y = inset;
    if (fold)
    {
        p.fold = {inset, y, inner, ctl};
        y += ctl;
        if (labelH > 0)
        {
            p.label = {inset, y, inner, labelH};
            y += labelH;
        }
        y += gap;
    }
    const int muteY = std::max(y, height - inset - ctl);
    p.mute = {inset, muteY, inner, ctl};
    const int zoneH = std::max(0, muteY - gap - y);
    p.zone = {inset, y, inner, zoneH};
    // WS-219 (a): con `extra` px más de columna el medidor y el fader crecen y la zona de nivel va centrada
    const int e = std::max(0, extra);
    const int mw0 = std::max(1, meterWidth / 2);
    const int mw = mw0 + panelMeterGrowth(e);
    const int meters = inputMeter ? 2 : 1;
    const int faderW = std::max(0, inner - e - meters * mw0 - meters * kPanelColumnMeterGap) + panelFaderGrowth(e);
    const int content = meters * mw + faderW + meters * kPanelColumnMeterGap;
    const int x0 = inset + std::max(0, (inner - content) / 2);
    if (inputMeter)
    {
        p.meterIn = {x0, y, mw, zoneH};
        p.fader = {x0 + mw + kPanelColumnMeterGap, y, faderW, zoneH};
        p.meterOut = {p.fader.right() + kPanelColumnMeterGap, y, mw, zoneH};
    }
    else
    {
        p.fader = {x0, y, faderW, zoneH};
        p.meterOut = {p.fader.right() + kPanelColumnMeterGap, y, mw, zoneH};
    }
    p.fits = zoneH >= faderMin + valueLine;
    return p;
}

PanelStripPlan planPanelInputStrip(int width, int height, int ctl, int gap, int meterWidth, int faderMin, int valueLine,
                                   int labelH, int extra) noexcept
{
    PanelStripPlan p;
    const int inset = kPanelColumnInset;
    const int inner = std::max(0, width - 2 * inset);
    int y = inset;
    if (labelH > 0)
    {
        p.label = {inset, y, inner, labelH}; // «ENTRADA» encima de la cifra (maqueta v1)
        y += labelH;
    }
    p.value = {inset, y, inner, ctl};
    y += ctl;
    y += gap;
    const int endY =
        std::max(y, height - inset - ctl); // el hueco de la «M» de la columna derecha: los faders acaban a la par
    const int zoneH = std::max(0, endY - gap - y);
    p.zone = {inset, y, inner, zoneH};
    p.listen = {inset, endY, inner, std::max(0, std::min(ctl, height - inset - endY))}; // WS-219 (b3)
    const int e = std::max(0, extra);
    const int mw0 = std::max(1, meterWidth / 2);
    const int mw = mw0 + panelMeterGrowth(e);
    const int faderW = std::max(0, inner - e - mw0 - kPanelColumnMeterGap) + panelFaderGrowth(e);
    const int x0 = inset + std::max(0, (inner - (mw + kPanelColumnMeterGap + faderW)) / 2);
    p.meter = {x0, y, mw, zoneH};
    p.fader = {x0 + mw + kPanelColumnMeterGap, y, faderW, zoneH};
    p.fits = zoneH >= faderMin + valueLine;
    return p;
}

std::optional<PluginId> pluginForQuickOpen(const RackState& rack, ChannelId channel,
                                           std::optional<PluginId> lastTouched)
{
    const auto* c = findChannel(rack, channel);
    if (c == nullptr || c->slots.empty())
        return std::nullopt;
    if (lastTouched && lastTouched->isValid() && hasPlugin(*c, *lastTouched))
        return lastTouched;
    return c->slots.front().id;
}

void LastTouchedPlugins::touch(ChannelId channel, PluginId plugin)
{
    if (!channel.isValid() || !plugin.isValid())
        return;
    last_[channel.value] = plugin.value;
}

std::optional<PluginId> LastTouchedPlugins::lastFor(ChannelId channel) const
{
    const auto it = last_.find(channel.value);
    if (it == last_.end())
        return std::nullopt;
    return PluginId{it->second};
}

void LastTouchedPlugins::syncSession(const std::string& sessionId)
{
    if (sessionId == session_)
        return;
    session_ = sessionId;
    last_.clear();
}

void LastTouchedPlugins::prune(const RackState& rack)
{
    for (auto it = last_.begin(); it != last_.end();)
    {
        const auto* c = findChannel(rack, ChannelId{it->first});
        if (c == nullptr || !hasPlugin(*c, PluginId{it->second}))
            it = last_.erase(it);
        else
            ++it;
    }
}

EditorNeed editorNeed(const EditorSizeInfo& size) noexcept
{
    EditorNeed n;
    if (!size.known || size.width <= 0 || size.height <= 0)
        return n;
    n.known = true;
    n.width = size.resizable && size.minWidth > 0 ? size.minWidth : size.width;
    n.height = size.resizable && size.minHeight > 0 ? size.minHeight : size.height;
    return n;
}

SideFoldDecision decideSideFold(const SideFoldInput& in) noexcept
{
    SideFoldDecision d;
    const auto& w = in.widths;
    // Las columnas que decide el usuario no se tocan por la regla automática.
    const auto manual = [](std::optional<SideFold> over, bool userCollapsed, SideFold& fold, SideFoldReason& why)
    {
        if (over)
        {
            fold = *over;
            why = SideFoldReason::User;
            return true;
        }
        if (userCollapsed)
        {
            fold = SideFold::Collapsed;
            why = SideFoldReason::User;
            return true;
        }
        return false;
    };
    const bool leftManual = manual(in.overrideLeft, in.userCollapsedLeft, d.left, d.leftReason);
    const bool rightManual = manual(in.overrideRight, in.userCollapsedRight, d.right, d.rightReason);
    const auto widthOf = [&](SideFold f, int expanded) { return f == SideFold::Collapsed ? w.rail : expanded; };
    // WS-214: la franja de entrada (con su `edge` hacia la cadena) sólo ocupa sitio con la columna izquierda
    // desplegada. WS-219 (c): la columna derecha desplegada deja `edge` hacia el editor (plegada, el `gap` de siempre).
    const auto stripOf = [&](SideFold f) { return f == SideFold::Expanded && w.strip > 0 ? w.strip + w.edge : 0; };
    const auto rightGap = [&](SideFold f) { return f == SideFold::Expanded ? w.edge : w.gap; };
    const auto hole = [&]
    {
        return in.bodyWidth - widthOf(d.left, w.expanded) - stripOf(d.left) - widthOf(d.right, w.right) - w.gap -
               rightGap(d.right);
    };

    if (in.editorInHole)
    {
        if (in.need.known)
        {
            const double s =
                in.need.height > 0 ? std::min(1.0, static_cast<double>(in.bodyHeight) / in.need.height) : 1.0;
            const int needW = static_cast<int>(std::ceil(static_cast<double>(in.need.width) * s));
            const auto limit = [](bool before, int holeX) { return before ? holeX - kSideFoldHysteresisPx : holeX; };
            if (!leftManual)
            {
                d.left = SideFold::Expanded;
                if (needW > limit(in.autoBeforeLeft, hole()))
                {
                    d.left = SideFold::Collapsed;
                    d.leftReason = SideFoldReason::Auto;
                }
            }
            if (!rightManual && d.left == SideFold::Collapsed)
            {
                d.right = SideFold::Expanded;
                if (needW > limit(in.autoBeforeRight, hole()))
                {
                    d.right = SideFold::Collapsed;
                    d.rightReason = SideFoldReason::Auto;
                }
            }
        }
        else if (in.reducedWhileExpanded && !leftManual)
        {
            d.left = SideFold::Collapsed;
            d.leftReason = SideFoldReason::AutoFallback;
        }
    }
    d.leftWidth = widthOf(d.left, w.expanded);
    d.rightWidth = widthOf(d.right, w.right);
    d.stripWidth = d.left == SideFold::Expanded ? w.strip : 0;
    d.holeWidth = in.bodyWidth - d.leftWidth - stripOf(d.left) - d.rightWidth - w.gap - rightGap(d.right);
    return d;
}

std::vector<SideCard> buildSideCards(const RackState& rack, PluginId current, const std::vector<PluginId>& floating)
{
    std::vector<SideCard> cards;
    for (const auto& channel : rack.channels)
    {
        const bool owns =
            std::any_of(channel.slots.begin(), channel.slots.end(), [&](const SlotView& s) { return s.id == current; });
        if (!owns)
            continue;
        for (const auto& slot : channel.slots)
        {
            SideCard c;
            c.plugin = slot.id;
            c.label = slot.label;
            c.format = slot.format;
            c.glyph = glyphText(slot.label, slot.vendor);
            c.family = pluginFamily({}, slot.label);
            c.current = slot.id == current;
            c.bypass = slot.bypass;
            c.listenBypass = slot.listenBypassKnown && slot.listenBypass; // WS-220 (b)
            c.missing = slot.missing;
            c.inactive = !slot.active;
            c.floating = std::find(floating.begin(), floating.end(), slot.id) != floating.end();
            c.thumbnail = slot.thumbnail;
            c.latencyMs = slot.latencyMs > 0.0f ? static_cast<double>(slot.latencyMs) : -1.0;
            cards.push_back(std::move(c));
        }
        break;
    }
    return cards;
}
} // namespace backlinedsp::ui
