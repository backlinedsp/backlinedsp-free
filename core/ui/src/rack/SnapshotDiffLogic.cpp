#include "backlinedsp/ui/rack/SnapshotDiffLogic.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/DesignText.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace backlinedsp::ui
{
namespace
{
std::string signedDb(float db)
{
    return formatDbUnitText(static_cast<double>(db)); // WS-140: formateador único (DesignText.h)
}

std::string percent(float normalized)
{
    return formatPercentText(static_cast<double>(normalized));
}

template <typename T, typename Id> const T* findById(const std::vector<T>& list, Id id)
{
    for (const auto& item : list)
        if (item.id == id)
            return &item;
    return nullptr;
}

const ChannelView* channelOfPlugin(const RackState& state, PluginId plugin)
{
    for (const auto& c : state.channels)
        for (const auto& s : c.slots)
            if (s.id == plugin)
                return &c;
    return nullptr;
}

std::string paramName(const ValueParam& live)
{
    return live.name.empty() ? i18n::tr("app.cues.diff.paramFallback", {{"id", std::string_view(toString(live.id))}})
                             : live.name;
}

/// Cambios de parámetros de un plugin: solo los que el snapshot guarda y el plugin sigue teniendo.
std::vector<std::string> paramChanges(const ValuePlugin& live, const ValuePlugin& saved)
{
    std::vector<std::string> out;
    for (const auto& want : saved.params)
    {
        const ValueParam* now = nullptr;
        for (const auto& p : live.params)
            if (p.id == want.id)
                now = &p;
        if (now == nullptr)
            continue; // el plugin ya no publica ese parámetro: no hay nada que comparar
        if (std::fabs(now->value - want.value) < paramTolerance(now->steps))
            continue;
        const double delta = (static_cast<double>(want.value) - static_cast<double>(now->value)) * 100.0;
        out.emplace_back(
            i18n::tr("app.cues.diff.paramChange", {{"name", std::string_view(paramName(*now))},
                                                   {"from", std::string_view(percent(now->value))},
                                                   {"to", std::string_view(percent(want.value))},
                                                   {"delta", std::string_view(formatNumberText(delta, 0, true))}}));
    }
    return out;
}

void add(SnapshotDiff& diff, ChannelDiff& channel, DiffItem item)
{
    diff.total += item.changes;
    switch (item.kind)
    {
    case DiffKind::Mute:
        diff.mutes += item.changes;
        break;
    case DiffKind::Trim:
        diff.trims += item.changes;
        break;
    case DiffKind::Bypass:
        diff.bypasses += item.changes;
        break;
    case DiffKind::Params:
        diff.params += item.changes;
        break;
    case DiffKind::Send:
        diff.sends += item.changes;
        break;
    case DiffKind::Missing:
        diff.absent += item.changes;
        break;
    }
    channel.items.push_back(std::move(item));
}

template <typename Id> void addUnique(std::vector<Id>& list, Id id)
{
    if (std::find(list.begin(), list.end(), id) == list.end())
        list.push_back(id);
}
} // namespace

float paramTolerance(int steps) noexcept
{
    return steps > 0 ? 0.5f / static_cast<float>(std::max(1, steps - 1)) : kDiffParamToleranceFraction;
}

SnapshotDiff diffSnapshot(const RackState& state, const SnapshotValues& target)
{
    SnapshotDiff diff;
    const auto& live = state.live;
    int position = 0;
    for (const auto& channel : state.channels)
    {
        ++position;
        ChannelDiff cd;
        cd.channel = channel.id;
        cd.position = position;
        cd.name = channel.name;

        const auto* wantChannel = findById(target.channels, channel.id);
        const auto* nowChannel = findById(live.channels, channel.id);
        if (wantChannel != nullptr && nowChannel != nullptr)
        {
            if (wantChannel->mute != nowChannel->mute)
            {
                DiffItem item;
                item.kind = DiffKind::Mute;
                item.channel = channel.id;
                item.chip = i18n::tr(wantChannel->mute ? "app.cues.diff.chip.mute" : "app.cues.diff.chip.unmute");
                add(diff, cd, std::move(item));
            }
            if (std::fabs(wantChannel->gainDb - nowChannel->gainDb) >= kDiffGainToleranceDb)
            {
                DiffItem item;
                item.kind = DiffKind::Trim;
                item.channel = channel.id;
                item.chip = i18n::tr("app.cues.diff.chip.fader",
                                     {{"db", std::string_view(signedDb(wantChannel->gainDb - nowChannel->gainDb))}});
                item.details.push_back(
                    i18n::tr("app.cues.diff.detail.fader", {{"from", std::string_view(signedDb(nowChannel->gainDb))},
                                                            {"to", std::string_view(signedDb(wantChannel->gainDb))}}));
                add(diff, cd, std::move(item));
            }
        }
        for (const auto& slot : channel.slots)
        {
            const auto* wantPlugin = findById(target.plugins, slot.id);
            const auto* nowPlugin = findById(live.plugins, slot.id);
            if (wantPlugin == nullptr || nowPlugin == nullptr)
                continue;
            if (wantPlugin->bypass != nowPlugin->bypass)
            {
                DiffItem item;
                item.kind = DiffKind::Bypass;
                item.plugin = slot.id;
                item.subject = slot.label;
                item.chip = i18n::tr(wantPlugin->bypass ? "app.cues.diff.chip.bypass" : "app.cues.diff.chip.active",
                                     {{"name", std::string_view(slot.label)}});
                add(diff, cd, std::move(item));
            }
            auto changed = paramChanges(*nowPlugin, *wantPlugin);
            if (!changed.empty())
            {
                DiffItem item;
                item.kind = DiffKind::Params;
                item.plugin = slot.id;
                item.subject = slot.label;
                item.changes = static_cast<int>(changed.size());
                item.chip = i18n::tr("app.cues.diff.chip.params", {{"count", changed.size()}});
                item.details = std::move(changed);
                add(diff, cd, std::move(item));
            }
        }
        for (const auto& line : channel.sends)
        {
            const auto* wantSend = findById(target.sends, line.id);
            const auto* nowSend = findById(live.sends, line.id);
            if (wantSend == nullptr || nowSend == nullptr)
                continue;
            if (wantSend->mute != nowSend->mute ||
                std::fabs(wantSend->gainDb - nowSend->gainDb) >= kDiffGainToleranceDb)
            {
                DiffItem item;
                item.kind = DiffKind::Send;
                item.send = line.id;
                item.subject = line.text;
                item.chip = i18n::tr("app.cues.diff.chip.send");
                // i18n-keys: app.cues.diff.detail.send, app.cues.diff.detail.sendMuteFrom,
                // app.cues.diff.detail.sendMuteTo, app.cues.diff.detail.sendMuteBoth
                const char* detailKey =
                    nowSend->mute
                        ? (wantSend->mute ? "app.cues.diff.detail.sendMuteBoth" : "app.cues.diff.detail.sendMuteFrom")
                        : (wantSend->mute ? "app.cues.diff.detail.sendMuteTo" : "app.cues.diff.detail.send");
                item.details.push_back(i18n::tr(detailKey, {{"name", std::string_view(line.text)},
                                                            {"from", std::string_view(signedDb(nowSend->gainDb))},
                                                            {"to", std::string_view(signedDb(wantSend->gainDb))}}));
                add(diff, cd, std::move(item));
            }
        }
        if (!cd.items.empty())
            diff.channels.push_back(std::move(cd));
    }

    // Lo que el snapshot referencia y la sesión ya no tiene (el motor suele podarlo; esto cubre el hueco entre medias).
    ChannelDiff none;
    for (const auto& want : target.channels)
        if (findById(state.channels, want.id) == nullptr)
        {
            DiffItem item;
            item.kind = DiffKind::Missing;
            item.channel = want.id;
            item.subject = toString(want.id);
            item.chip = i18n::tr("app.cues.diff.missing.channel", {{"id", std::string_view(toString(want.id))}});
            add(diff, none, std::move(item));
        }
    for (const auto& want : target.plugins)
        if (channelOfPlugin(state, want.id) == nullptr)
        {
            DiffItem item;
            item.kind = DiffKind::Missing;
            item.plugin = want.id;
            item.subject = toString(want.id);
            item.chip = i18n::tr("app.cues.diff.missing.plugin", {{"id", std::string_view(toString(want.id))}});
            add(diff, none, std::move(item));
        }
    diff.missing = std::move(none.items);
    return diff;
}

SnapshotDiff diffAgainstSnapshot(const RackState& state, int index)
{
    if (index < 0 || index >= static_cast<int>(state.snapshots.size()))
        return {};
    return diffSnapshot(state, state.snapshots[static_cast<std::size_t>(index)].values);
}

std::string changesText(int changes)
{
    return i18n::tr("app.cues.changes", {{"count", changes}});
}

std::string recallButtonText(int changes)
{
    return changes <= 0 ? i18n::tr("app.cues.recall.plain") : i18n::tr("app.cues.recall.changes", {{"count", changes}});
}

int neighbourSnapshotIndex(const RackState& state, int delta) noexcept
{
    if (state.activeSnapshotIndex < 0)
        return -1;
    const int target = state.activeSnapshotIndex + delta;
    return target >= 0 && target < static_cast<int>(state.snapshots.size()) ? target : -1;
}

PreviewMarks previewMarks(const SnapshotDiff& diff)
{
    PreviewMarks marks;
    for (const auto& channel : diff.channels)
    {
        addUnique(marks.header, channel.channel);
        for (const auto& item : channel.items)
            switch (item.kind)
            {
            case DiffKind::Mute:
                addUnique(marks.mute, channel.channel);
                break;
            case DiffKind::Trim:
                addUnique(marks.trim, channel.channel);
                break;
            case DiffKind::Bypass:
            case DiffKind::Params:
                addUnique(marks.slots, item.plugin);
                break;
            case DiffKind::Send:
                addUnique(marks.sends, channel.channel);
                break;
            case DiffKind::Missing:
                break;
            }
    }
    marks.any = !marks.header.empty();
    return marks;
}

std::vector<DiffChip> chipsOf(const ChannelDiff& channel)
{
    // Los envíos se juntan en una sola chip con el número; el resto, una chip por cambio.
    std::vector<DiffChip> out;
    int sends = 0;
    for (const auto& item : channel.items)
    {
        if (item.kind == DiffKind::Send)
        {
            ++sends;
            continue;
        }
        out.push_back({item.kind, item.chip});
    }
    if (sends > 0)
        out.push_back({DiffKind::Send, i18n::tr("app.cues.diff.chip.sends", {{"count", sends}})});
    return out;
}

std::vector<std::string> chipTexts(const ChannelDiff& channel)
{
    std::vector<std::string> out;
    for (auto& chip : chipsOf(channel))
        out.push_back(std::move(chip.text));
    return out;
}
} // namespace backlinedsp::ui
