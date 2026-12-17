#include "backlinedsp/ui/rack/DragLogic.h"
#include "backlinedsp/i18n/I18n.h"

#include <algorithm>

namespace backlinedsp::ui
{
DropTarget dropTargetForY(int y, std::span<const CardSpan> cards, int slotCount) noexcept
{
    for (const auto& c : cards)
    {
        if (y < c.top)
            return {DropKind::Gap, c.slotIndex};
        if (y < c.bottom)
        {
            const int h = std::max(1, c.bottom - c.top);
            const int rel = (y - c.top) * 4;
            if (rel < h)
                return {DropKind::Gap, c.slotIndex};
            if (rel >= 3 * h)
                return {DropKind::Gap, c.slotIndex + 1};
            return {DropKind::Card, c.slotIndex};
        }
    }
    return {DropKind::Gap, std::max(0, slotCount)};
}

std::string pluginLimitReason(int used, int max)
{
    return i18n::tr("app.rack.drag.limit", {{"used", used}, {"max", max}});
}

namespace
{
DropDecision invalid(DropAction action, std::string reason)
{
    DropDecision d;
    d.action = action;
    d.valid = false;
    d.reason = std::move(reason);
    return d;
}
} // namespace

namespace
{
// WS-078: soltar una tarjeta de la biblioteca. Añadir (hueco) y reemplazar (encima de una tarjeta); el cupo de la
// edición, SHOW, el routing libre y el presupuesto de latencia lo impiden con su motivo.
DropDecision decideLibraryDrop(const DropInput& in)
{
    const bool replace = in.target.kind == DropKind::Card;
    const DropAction action = replace ? DropAction::Replace : DropAction::Add;
    if (in.showMode)
        return invalid(action, i18n::tr("app.rack.drag.showLockedAdd"));
    if (!in.toEditable)
        return invalid(action, i18n::tr("app.rack.drag.graphChannel"));
    DropDecision d;
    d.action = action;
    d.gap = in.target.index;
    if (replace)
    {
        if (in.sameRef)
            return invalid(action, i18n::tr("app.rack.drag.samePlugin"));
    }
    else
    {
        if (!in.toActive)
            return invalid(action, i18n::tr("app.rack.drag.inactive"));
        if (in.pluginsMax != EditionLimits::kUnlimited && in.pluginsUsed >= in.pluginsMax)
            return invalid(action, pluginLimitReason(in.pluginsUsed, in.pluginsMax));
    }
    if (in.budgetExceeded)
        return invalid(action, in.budgetReason.empty() ? i18n::tr("app.rack.drag.budget") : in.budgetReason);
    d.valid = true;
    if (replace)
    {
        d.confirm = true;
        d.hint = i18n::tr("app.rack.drag.replace");
        d.confirmText =
            i18n::tr("app.rack.drag.confirmReplace", {{"target", in.targetName}, {"dragged", in.draggedName}});
    }
    else
        d.hint = i18n::tr("app.rack.drag.addHere");
    return d;
}
} // namespace

DropDecision decideDrop(const DropInput& in)
{
    if (in.target.kind == DropKind::None)
        return invalid(DropAction::None, {});
    if (in.fromLibrary)
        return decideLibraryDrop(in);
    const bool replace = in.target.kind == DropKind::Card;
    const DropAction action = replace ? DropAction::Replace : (in.copyModifier ? DropAction::Copy : DropAction::Move);
    if (in.showMode)
        return invalid(action, i18n::tr("app.rack.drag.showLockedDrop"));
    if (!in.toEditable || (action == DropAction::Move && !in.fromEditable))
        return invalid(action, i18n::tr("app.rack.drag.graphChannel"));

    DropDecision d;
    d.action = action;
    d.gap = in.target.index;
    switch (action)
    {
    case DropAction::Replace:
        if (in.targetPlugin == in.plugin)
        {
            d.noop = true;
            return d;
        }
        if (in.sameRef)
            return invalid(action, i18n::tr("app.rack.drag.samePlugin"));
        d.valid = true;
        d.confirm = true;
        d.hint = i18n::tr("app.rack.drag.replace");
        d.confirmText =
            i18n::tr("app.rack.drag.confirmReplace", {{"target", in.targetName}, {"dragged", in.draggedName}});
        return d;
    case DropAction::Copy:
        if (!in.toActive)
            return invalid(action, i18n::tr("app.rack.drag.inactive"));
        if (in.pluginsMax != EditionLimits::kUnlimited && in.pluginsUsed >= in.pluginsMax)
            return invalid(action, pluginLimitReason(in.pluginsUsed, in.pluginsMax));
        d.valid = true;
        d.hint = i18n::tr("app.rack.drag.copyHere");
        return d;
    case DropAction::Move:
        d.valid = true;
        d.hint = i18n::tr("app.rack.drag.moveHere");
        if (in.from == in.to && (in.target.index == in.fromIndex || in.target.index == in.fromIndex + 1))
        {
            d.noop = true; // el hueco anterior o posterior al propio slot: se queda donde está
            d.valid = false;
            d.hint.clear();
        }
        return d;
    case DropAction::None:
        break;
    }
    return d;
}

std::vector<PluginId> allPluginIds(const RackState& state)
{
    std::vector<PluginId> out;
    for (const auto& c : state.channels)
        for (const auto& s : c.slots)
            out.push_back(s.id);
    return out;
}

namespace
{
const ChannelView* channelOf(const RackState& state, ChannelId id)
{
    for (const auto& c : state.channels)
        if (c.id == id)
            return &c;
    return nullptr;
}

const ChannelView* channelHolding(const RackState& state, PluginId plugin, int* index = nullptr)
{
    for (const auto& c : state.channels)
        for (std::size_t i = 0; i < c.slots.size(); ++i)
            if (c.slots[i].id == plugin)
            {
                if (index != nullptr)
                    *index = static_cast<int>(i);
                return &c;
            }
    return nullptr;
}
} // namespace

int gapToRestore(const RackState& state, PluginId plugin, ChannelId channel, int finalIndex)
{
    int current = -1;
    const auto* holder = channelHolding(state, plugin, &current);
    const auto* dst = channelOf(state, channel);
    const int count = dst != nullptr ? static_cast<int>(dst->slots.size()) : 0;
    if (holder != nullptr && holder->id == channel)
    {
        const int clamped = std::clamp(finalIndex, 0, std::max(0, count - 1));
        return clamped <= current ? clamped : clamped + 1;
    }
    return std::clamp(finalIndex, 0, count);
}

std::string undoLabel(const RackUndo& undo)
{
    switch (undo.kind)
    {
    case UndoKind::Move:
        return i18n::tr("app.rack.drag.undoMove", {{"label", undo.label}});
    case UndoKind::Copy:
        return i18n::tr("app.rack.drag.undoCopy", {{"label", undo.label}});
    case UndoKind::CopyChain:
        return i18n::tr("app.rack.drag.undoCopyChain", {{"count", undo.count}});
    case UndoKind::None:
        break;
    }
    return {};
}

UndoPlan planUndo(const RackState& state, const RackUndo& undo)
{
    UndoPlan plan;
    plan.kind = undo.kind;
    const std::string stale = i18n::tr("app.rack.drag.stale");
    if (undo.empty())
    {
        plan.reason = i18n::tr("app.rack.drag.nothingToUndo");
        return plan;
    }
    if (state.showMode)
    {
        plan.reason = i18n::tr("app.rack.drag.showLockedUndo");
        return plan;
    }
    if (undo.kind == UndoKind::Move)
    {
        if (channelHolding(state, undo.plugin) == nullptr || channelOf(state, undo.channel) == nullptr)
        {
            plan.reason = stale;
            return plan;
        }
        plan.possible = true;
        plan.plugin = undo.plugin;
        plan.channel = undo.channel;
        plan.gap = gapToRestore(state, undo.plugin, undo.channel, undo.index);
        return plan;
    }
    // Copy: la copia es el único plugin nuevo del canal.
    const auto* ch = channelOf(state, undo.channel);
    if (ch == nullptr)
    {
        plan.reason = stale;
        return plan;
    }
    if (undo.kind == UndoKind::CopyChain)
    {
        // WS-083: valen sólo si los nuevos son exactamente los que se copiaron (nadie más tocó el canal).
        for (const auto& s : ch->slots)
            if (std::find(undo.before.begin(), undo.before.end(), s.id) == undo.before.end())
                plan.plugins.push_back(s.id);
        if (plan.plugins.empty() || static_cast<int>(plan.plugins.size()) != undo.count)
        {
            plan.plugins.clear();
            plan.reason = stale;
            return plan;
        }
        plan.possible = true;
        plan.channel = undo.channel;
        return plan;
    }
    int found = 0;
    for (const auto& s : ch->slots)
        if (std::find(undo.before.begin(), undo.before.end(), s.id) == undo.before.end())
        {
            plan.plugin = s.id;
            ++found;
        }
    if (found != 1)
    {
        plan.plugin = {};
        plan.reason = stale;
        return plan;
    }
    plan.possible = true;
    plan.channel = undo.channel;
    return plan;
}

KeyMovePlan planKeyboardMove(const RackState& state, PluginId plugin, MoveDir dir)
{
    KeyMovePlan plan;
    int index = -1;
    const auto* owner = channelHolding(state, plugin, &index);
    if (owner == nullptr)
    {
        plan.reason = i18n::tr("app.rack.result.notFound");
        return plan;
    }
    if (state.showMode)
    {
        plan.reason = i18n::tr("app.rack.drag.showLockedMove");
        return plan;
    }
    const std::string graph = i18n::tr("app.rack.drag.graphChannel");
    if (owner->shape != ChannelShape::Linear)
    {
        plan.reason = graph;
        return plan;
    }
    const int count = static_cast<int>(owner->slots.size());
    plan.to = owner->id;
    switch (dir)
    {
    case MoveDir::Up:
        if (index == 0)
        {
            plan.reason = i18n::tr("app.rack.drag.alreadyFirst");
            return plan;
        }
        plan.gap = index - 1;
        plan.valid = true;
        return plan;
    case MoveDir::Down:
        if (index + 1 >= count)
        {
            plan.reason = i18n::tr("app.rack.drag.alreadyLast");
            return plan;
        }
        plan.gap = index + 2;
        plan.valid = true;
        return plan;
    case MoveDir::PrevStrip:
    case MoveDir::NextStrip:
    {
        const auto pos = static_cast<int>(owner - state.channels.data());
        const int next = dir == MoveDir::PrevStrip ? pos - 1 : pos + 1;
        if (next < 0 || next >= static_cast<int>(state.channels.size()))
        {
            plan.reason =
                dir == MoveDir::PrevStrip ? i18n::tr("app.rack.drag.stripLeft") : i18n::tr("app.rack.drag.stripRight");
            return plan;
        }
        const auto& dst = state.channels[static_cast<std::size_t>(next)];
        if (dst.shape != ChannelShape::Linear)
        {
            plan.reason = graph;
            return plan;
        }
        plan.to = dst.id;
        plan.gap = std::min(index, static_cast<int>(dst.slots.size()));
        plan.valid = true;
        return plan;
    }
    }
    return plan;
}
} // namespace backlinedsp::ui
