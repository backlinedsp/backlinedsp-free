#include "backlinedsp/ui/rack/MappingLogic.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/DesignText.h"

#include "backlinedsp/ui/rack/PanicLogic.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
std::string pct(float value)
{
    return formatPercentText(static_cast<double>(value)); // WS-140
}

bool finiteUnit(float v) noexcept
{
    return std::isfinite(v) && v >= 0.0f && v <= 1.0f;
}

struct PluginLocation
{
    const ChannelView* channel = nullptr;
    int channelIndex = -1;
    const SlotView* slot = nullptr;
};

PluginLocation findPlugin(const RackState& state, PluginId plugin)
{
    for (std::size_t c = 0; c < state.channels.size(); ++c)
        for (const auto& slot : state.channels[c].slots)
            if (slot.id == plugin)
                return {&state.channels[c], static_cast<int>(c), &slot};
    return {};
}

int channelIndex(const RackState& state, ChannelId channel)
{
    for (std::size_t c = 0; c < state.channels.size(); ++c)
        if (state.channels[c].id == channel)
            return static_cast<int>(c);
    return -1;
}

std::string paramText(const RackState&, const ParamNamer& namer, const ParamAddress& address)
{
    if (namer)
    {
        auto name = namer(address);
        if (!name.empty())
        {
            for (std::size_t pos = name.find('|'); pos != std::string::npos; pos = name.find('|', pos))
                name.replace(pos, 1, " › ");
            return name;
        }
    }
    return i18n::tr("app.mapping.param.fallback", {{"number", address.param.value}});
}

/// Cómo reacciona un bypass o un mute al mensaje: un CC es on/off por umbral y el resto alterna (ControlRouter).
std::string toggleOptions(MidiSourceKind kind)
{
    return i18n::tr(kind == MidiSourceKind::ControlChange ? "app.mapping.options.onFrom64"
                                                          : "app.mapping.options.toggle");
}

MappingRow bindingRow(const RackState& state, const Binding& b, const MappingBuildOptions& options)
{
    MappingRow row;
    row.id = bindingIdToString(b.id);
    row.assigned = true;
    row.bindingId = b.id;
    row.midi = b.source;
    row.control = b.action;
    row.source = mapSourceOf(b.source.kind);
    row.sourceText = mapSourceLabel(row.source);
    row.detail = describeMidiSource(b.source);
    row.action = mapActionOf(b.action);
    row.actionText = mapActionLabel(row.action);
    row.learning = !options.learningRow.empty() && options.learningRow == row.id;
    switch (b.action.kind)
    {
    case ControlActionKind::RecallSnapshot:
        row.snapshot = b.action.snapshot;
        row.target = snapshotTargetText(state, b.action.snapshot);
        row.broken = indexOfSnapshot(state, b.action.snapshot) < 0;
        break;
    case ControlActionKind::StepSnapshot:
        row.target = i18n::tr("app.mapping.target.cueList");
        break;
    case ControlActionKind::Panic:
        row.kind = MappingRow::Kind::Panic;
        row.target = i18n::tr("app.mapping.target.panic");
        break;
    case ControlActionKind::SetParam:
    {
        const auto loc = findPlugin(state, b.action.param.plugin);
        row.plugin = b.action.param.plugin;
        row.hasOptions = true;
        row.options = rangeText(b.action.min, b.action.max, b.action.inverted);
        if (loc.slot == nullptr)
        {
            row.broken = true;
            row.target = i18n::tr("app.mapping.target.pluginDeleted");
        }
        else
        {
            row.channel = loc.channel->id;
            const auto plugin = pluginTargetText(state, row.plugin);
            const auto param = paramText(state, options.paramName, b.action.param);
            row.target = i18n::tr("app.mapping.target.param",
                                  {{"plugin", std::string_view(plugin)}, {"param", std::string_view(param)}});
        }
        break;
    }
    case ControlActionKind::SetBypass:
    {
        const auto loc = findPlugin(state, b.action.plugin);
        row.plugin = b.action.plugin;
        row.options = toggleOptions(b.source.kind);
        row.broken = loc.slot == nullptr;
        row.target = pluginTargetText(state, row.plugin);
        if (loc.channel != nullptr)
            row.channel = loc.channel->id;
        break;
    }
    case ControlActionKind::SetMute:
        row.channel = b.action.channel;
        row.options = toggleOptions(b.source.kind);
        row.broken = channelIndex(state, b.action.channel) < 0;
        row.target = channelTargetText(state, b.action.channel);
        break;
    }
    if (options.activity != nullptr)
        row.lastValue = options.activity->textFor(b.source);
    return row;
}

MappingRow placeholder(MappingRow::Kind kind, std::string id, MapSource source, MapAction action,
                       const std::string& actionText)
{
    MappingRow row;
    row.kind = kind;
    row.id = std::move(id);
    row.source = source;
    row.sourceText = mapSourceLabel(source);
    row.action = action;
    row.actionText = actionText;
    row.detail = i18n::tr("app.mapping.row.unassigned");
    row.assigned = false;
    return row;
}

std::string lowerFold(const MappingRow& row)
{
    return foldText(row.sourceText + " " + row.detail + " " + row.actionText + " " + row.target + " " + row.options);
}
} // namespace

// ---- Textos de fuentes y acciones
// ------------------------------------------------------------------------------------

std::string mapSourceLabel(MapSource source)
{
    switch (source)
    {
    case MapSource::ProgramChange:
        return i18n::tr("app.mapping.source.pc");
    case MapSource::ControlChange:
        return i18n::tr("app.mapping.source.cc");
    case MapSource::Note:
        return i18n::tr("app.mapping.source.note");
    case MapSource::Key:
        return i18n::tr("app.mapping.source.key");
    case MapSource::Remote:
        return i18n::tr("app.mapping.source.remote");
    }
    return {};
}

std::string mapSourceChip(MapSource source)
{
    return source == MapSource::ProgramChange ? i18n::tr("app.mapping.source.pc.chip") : mapSourceLabel(source);
}

MapSource mapSourceOf(MidiSourceKind kind) noexcept
{
    switch (kind)
    {
    case MidiSourceKind::ProgramChange:
        return MapSource::ProgramChange;
    case MidiSourceKind::ControlChange:
        return MapSource::ControlChange;
    case MidiSourceKind::Note:
        return MapSource::Note;
    }
    return MapSource::ProgramChange;
}

std::string mapActionLabel(MapAction action)
{
    switch (action)
    {
    case MapAction::RecallSnapshot:
        return i18n::tr("app.mapping.action.recall");
    case MapAction::NextSnapshot:
        return i18n::tr("app.mapping.action.next");
    case MapAction::PreviousSnapshot:
        return i18n::tr("app.mapping.action.previous");
    case MapAction::Panic:
        return i18n::tr("app.mapping.action.panic");
    case MapAction::Param:
        return i18n::tr("app.mapping.action.param");
    case MapAction::Bypass:
        return i18n::tr("app.mapping.action.bypass");
    case MapAction::Mute:
        return i18n::tr("app.mapping.action.mute");
    case MapAction::Fader:
        return i18n::tr("app.mapping.action.fader");
    }
    return {};
}

MapAction mapActionOf(const ControlAction& action) noexcept
{
    switch (action.kind)
    {
    case ControlActionKind::RecallSnapshot:
        return MapAction::RecallSnapshot;
    case ControlActionKind::StepSnapshot:
        return action.step < 0 ? MapAction::PreviousSnapshot : MapAction::NextSnapshot;
    case ControlActionKind::SetParam:
        return MapAction::Param;
    case ControlActionKind::SetBypass:
        return MapAction::Bypass;
    case ControlActionKind::SetMute:
        return MapAction::Mute;
    case ControlActionKind::Panic:
        return MapAction::Panic;
    }
    return MapAction::RecallSnapshot;
}

// ---- Validación
// ------------------------------------------------------------------------------------------------------

bool isValidMidiSource(const MidiSource& source) noexcept
{
    if (source.channel < 0 || source.channel > 16 || source.number < 0 || source.number > 127)
        return false;
    if (source.bank)
        return source.kind == MidiSourceKind::ProgramChange && *source.bank >= 0 && *source.bank <= 16383;
    return true;
}

bool isValidBindingAction(const ControlAction& action) noexcept
{
    switch (action.kind)
    {
    case ControlActionKind::RecallSnapshot:
        return action.snapshot.isValid();
    case ControlActionKind::StepSnapshot:
        return action.step == 1 || action.step == -1;
    case ControlActionKind::SetParam:
        return action.param.plugin.isValid() && finiteUnit(action.min) && finiteUnit(action.max);
    case ControlActionKind::SetBypass:
        return action.plugin.isValid();
    case ControlActionKind::SetMute:
        return action.channel.isValid();
    case ControlActionKind::Panic:
        return true;
    }
    return false;
}

// ---- Textos de objetivos
// ---------------------------------------------------------------------------------------------

std::string channelTargetText(const RackState& state, ChannelId channel)
{
    const int index = channelIndex(state, channel);
    if (index < 0)
        return i18n::tr("app.mapping.target.channelDeleted");
    return i18n::tr(
        "app.mapping.target.channel",
        {{"number", index + 1}, {"name", std::string_view(state.channels[static_cast<std::size_t>(index)].name)}});
}

std::string pluginTargetText(const RackState& state, PluginId plugin)
{
    const auto loc = findPlugin(state, plugin);
    if (loc.slot == nullptr)
        return i18n::tr("app.mapping.target.pluginDeleted");
    return i18n::tr("app.mapping.target.plugin", {{"number", loc.channelIndex + 1},
                                                  {"channel", std::string_view(loc.channel->name)},
                                                  {"plugin", std::string_view(loc.slot->label)}});
}

std::string snapshotTargetText(const RackState& state, SnapshotId snapshot)
{
    const int index = indexOfSnapshot(state, snapshot);
    if (index < 0)
        return i18n::tr("app.mapping.target.cueDeleted");
    return i18n::tr(
        "app.mapping.target.cue",
        {{"number", index + 1}, {"name", std::string_view(state.snapshots[static_cast<std::size_t>(index)].name)}});
}

std::string rangeText(float min, float max, bool inverted)
{
    return i18n::tr(inverted ? "app.mapping.range.invertedShort" : "app.mapping.range",
                    {{"min", std::string_view(pct(min))}, {"max", std::string_view(pct(max))}});
}

// ---- Filas
// -----------------------------------------------------------------------------------------------------------

std::vector<MappingRow> buildMappingRows(const RackState& state, const MappingBuildOptions& options)
{
    std::vector<MappingRow> rows;
    const auto& bindings = state.control.bindings;
    const auto isLearning = [&](const std::string& id)
    { return !options.learningRow.empty() && options.learningRow == id; };

    // Pánico: un binding por fila, o el hueco.
    bool anyPanic = false;
    for (const auto& b : bindings)
        if (b.action.kind == ControlActionKind::Panic)
        {
            rows.push_back(bindingRow(state, b, options));
            anyPanic = true;
        }
    if (!anyPanic)
    {
        auto row = placeholder(MappingRow::Kind::Panic, "panic", MapSource::ProgramChange, MapAction::Panic,
                               mapActionLabel(MapAction::Panic));
        row.sourceText = "—";
        row.target = i18n::tr("app.mapping.target.panic");
        row.learning = isLearning(row.id);
        rows.push_back(std::move(row));
    }

    // Cada snapshot: sus Program Change (bindings y trigger) y su tecla.
    for (const auto& sn : state.snapshots)
    {
        bool anyMidi = false;
        for (const auto& b : bindings)
            if (b.action.kind == ControlActionKind::RecallSnapshot && b.action.snapshot == sn.id)
            {
                rows.push_back(bindingRow(state, b, options));
                anyMidi = true;
            }
        const std::string sid = "sn" + std::to_string(sn.id.value);
        if (sn.trigger)
        {
            MappingRow row;
            row.kind = MappingRow::Kind::SnapshotMidi;
            row.id = sid + ":pc";
            row.source = MapSource::ProgramChange;
            row.sourceText = mapSourceLabel(row.source);
            row.detail = describeMidiSource(
                MidiSource{MidiSourceKind::ProgramChange, sn.trigger->channel, sn.trigger->program, std::nullopt});
            row.action = MapAction::RecallSnapshot;
            row.actionText = mapActionLabel(row.action);
            row.target = snapshotTargetText(state, sn.id);
            row.assigned = true;
            row.snapshot = sn.id;
            row.learning = isLearning(row.id);
            rows.push_back(std::move(row));
            anyMidi = true;
        }
        if (!anyMidi)
        {
            auto row = placeholder(MappingRow::Kind::SnapshotMidi, sid + ":pc", MapSource::ProgramChange,
                                   MapAction::RecallSnapshot, mapActionLabel(MapAction::RecallSnapshot));
            row.target = snapshotTargetText(state, sn.id);
            row.snapshot = sn.id;
            row.learning = isLearning(row.id);
            rows.push_back(std::move(row));
        }
        MappingRow key;
        key.kind = MappingRow::Kind::SnapshotKey;
        key.id = sid + ":key";
        key.source = MapSource::Key;
        key.sourceText = mapSourceLabel(key.source);
        key.action = MapAction::RecallSnapshot;
        key.actionText = mapActionLabel(key.action);
        key.target = snapshotTargetText(state, sn.id);
        key.snapshot = sn.id;
        key.assigned = !sn.keyTrigger.empty();
        key.detail =
            key.assigned ? snapshotKeyText(sn.keyTrigger, options.mac) : i18n::tr("app.mapping.row.unassigned");
        key.capturing = !options.capturingRow.empty() && options.capturingRow == key.id;
        rows.push_back(std::move(key));
    }

    // El resto de bindings, en el orden de la sesión (también los que apuntan a un snapshot ya borrado).
    for (const auto& b : bindings)
    {
        if (b.action.kind == ControlActionKind::Panic)
            continue;
        if (b.action.kind == ControlActionKind::RecallSnapshot && indexOfSnapshot(state, b.action.snapshot) >= 0)
            continue;
        rows.push_back(bindingRow(state, b, options));
    }

    // OSC: informa de las direcciones que el motor entiende (sólo con OSC activo).
    if (state.control.oscEnabled)
    {
        const std::string where = state.control.oscPort > 0
                                      ? i18n::tr("app.mapping.osc.port", {{"port", state.control.oscPort}})
                                      : i18n::tr("app.mapping.osc.closed");
        struct Fixed
        {
            const char* id;
            const char* address;
            MapAction action;
            const char* targetKey;
        };
        const Fixed fixed[] = {
            {"osc:recall", "/ws/snapshot/recall", MapAction::RecallSnapshot, "app.mapping.osc.recallTarget"},
            {"osc:step", "/ws/snapshot/step", MapAction::NextSnapshot, "app.mapping.osc.stepTarget"},
            {"osc:param", nullptr, MapAction::Param, "app.mapping.osc.paramTarget"},
        };
        for (const auto& f : fixed)
        {
            MappingRow row;
            row.kind = MappingRow::Kind::Osc;
            row.id = f.id;
            row.source = MapSource::Remote;
            row.sourceText = mapSourceLabel(row.source);
            // WS-347: la dirección con el parámetro del plugin lleva un marcador que se traduce; las otras son
            // literales. i18n-keys: app.mapping.osc.paramAddress
            const std::string address =
                f.address != nullptr ? std::string(f.address) : i18n::tr("app.mapping.osc.paramAddress");
            row.detail = i18n::tr("app.mapping.osc.detail",
                                  {{"where", std::string_view(where)}, {"address", std::string_view(address)}});
            row.action = f.action;
            row.actionText = f.action == MapAction::NextSnapshot ? i18n::tr("app.mapping.action.nextOrPrevious")
                                                                 : mapActionLabel(f.action);
            // i18n-keys: app.mapping.osc.recallTarget, app.mapping.osc.stepTarget, app.mapping.osc.paramTarget
            row.target = i18n::tr(f.targetKey);
            row.assigned = true;
            row.readOnly = true;
            rows.push_back(std::move(row));
        }
    }

    return rows;
}

std::vector<MappingRow> filterMappingRows(const std::vector<MappingRow>& rows, const MappingFilter& filter)
{
    std::vector<MappingRow> out;
    const auto needle = foldText(filter.text);
    for (const auto& row : rows)
    {
        if (!filter.showUnassigned && !row.assigned)
            continue;
        if (filter.source && (row.source != *filter.source || (row.kind == MappingRow::Kind::Panic && !row.assigned)))
            continue; // el hueco del pánico no tiene fuente: no entra en ningún filtro por fuente
        if (filter.channel && !(row.channel.isValid() && row.channel == *filter.channel))
            continue;
        if (!needle.empty() && lowerFold(row).find(needle) == std::string::npos)
            continue;
        out.push_back(row);
    }
    return out;
}

std::string mappingCountText(const std::vector<MappingRow>& all, const std::vector<MappingRow>& shown)
{
    const auto assigned =
        std::count_if(all.begin(), all.end(), [](const MappingRow& r) { return r.assigned && !r.readOnly; });
    if (shown.size() != all.size())
    {
        if (assigned == 0)
            return i18n::tr("app.mapping.countFiltered.none", {{"shown", shown.size()}, {"total", all.size()}});
        return i18n::tr("app.mapping.countFiltered",
                        {{"count", assigned}, {"shown", shown.size()}, {"total", all.size()}});
    }
    return assigned == 0 ? i18n::tr("app.mapping.count.none") : i18n::tr("app.mapping.count", {{"count", assigned}});
}

std::string mappingEmptyText(const MappingFilter& filter)
{
    return i18n::tr(filter.active() ? "app.mapping.empty.filtered" : "app.mapping.empty.none");
}

// ---- Reparto de las columnas ----------------------------------------------------------------------------------------

MappingColumns planMappingColumns(int width, int control, int gap)
{
    MappingColumns c;
    width = std::max(width, 0);
    c.learnW = std::max(112, control * 5 / 2);
    c.removeW = std::max(88, control * 2);
    c.rangeW = c.removeW;
    const int valueW = std::max(56, control * 4 / 3);
    // Los botones, de derecha a izquierda: Aprender, Quitar y Rango (este sólo lo pinta una fila de parámetro).
    int x = width;
    x -= c.learnW;
    c.learnX = x;
    x -= gap + c.removeW;
    c.removeX = x;
    x -= gap + c.rangeW;
    c.rangeX = x;
    x -= gap + valueW;
    c.value = {x, valueW, 0};
    const int textW = std::max(0, x - gap);
    // Con el texto más grande (Táctil) las columnas necesitan más sitio: 720 px en Normal y 900 en Táctil. Por debajo,
    // dos líneas (a 1024 px de ventana las cinco columnas cortarían «Program Change» y «Recuperar snapshot»).
    c.wide = textW >= 720 + (control - 44) * 15;
    if (c.wide)
    {
        // Pesos: fuente 13, detalle 18, acción 16, objetivo 25, opciones 15 (suman 87) y cuatro separaciones.
        const int avail = std::max(0, textW - 4 * gap);
        const int w[5] = {avail * 13 / 87, avail * 18 / 87, avail * 16 / 87, avail * 25 / 87, 0};
        const int used = w[0] + w[1] + w[2] + w[3];
        int cx = 0;
        c.source = {cx, w[0], 0};
        cx += w[0] + gap;
        c.detail = {cx, w[1], 0};
        cx += w[1] + gap;
        c.action = {cx, w[2], 0};
        cx += w[2] + gap;
        c.target = {cx, w[3], 0};
        cx += w[3] + gap;
        c.options = {cx, std::max(0, avail - used), 0};
        c.textLines = 1;
    }
    else
    {
        // Dos líneas: fuente y detalle arriba (un cuarto y el resto); acción, objetivo y opciones debajo.
        const int top = std::max(0, textW - gap);
        const int a = top * 36 / 100; // «Program Change» entra entero
        c.source = {0, a, 0};
        c.detail = {a + gap, top - a, 0};
        const int bottom = std::max(0, textW - 2 * gap);
        const int b0 = bottom * 30 / 100;
        const int b1 = bottom * 45 / 100;
        c.action = {0, b0, 1};
        c.target = {b0 + gap, b1, 1};
        c.options = {b0 + b1 + 2 * gap, std::max(0, bottom - b0 - b1), 1};
        c.textLines = 2;
    }
    return c;
}

// ---- Cabecera y último mensaje -------------------------------------------------------------------------------------

std::string describeMidiActivity(const MidiActivity& activity)
{
    switch (activity.kind)
    {
    case MidiSourceKind::ProgramChange:
        return i18n::tr("app.mapping.activity.pc", {{"number", activity.number}, {"channel", activity.channel}});
    case MidiSourceKind::ControlChange:
        return i18n::tr("app.mapping.activity.cc",
                        {{"number", activity.number}, {"channel", activity.channel}, {"value", activity.value}});
    case MidiSourceKind::Note:
        return i18n::tr("app.mapping.activity.note",
                        {{"number", activity.number}, {"channel", activity.channel}, {"value", activity.value}});
    }
    return {};
}

MappingHeader describeMappingHeader(const RackState& state, const std::vector<MidiDeviceInfo>& devices, bool linked,
                                    bool learningHere)
{
    MappingHeader header;
    const auto midi = describeMidi(state, devices, linked, std::nullopt);
    header.indicator = midi.indicator;
    header.device = midi.status;
    header.error = midi.error; // WS-334 (3b): ya compuesto con la causa del motor (`describeMidi`)
    if (state.control.lastMessage)
    {
        const auto message = describeMidiActivity(*state.control.lastMessage);
        header.lastLine = i18n::tr("app.mapping.header.last", {{"message", std::string_view(message)}});
    }
    else
    {
        header.lastLine = i18n::tr("app.mapping.header.noMessage");
    }
    if (state.control.learnArmed)
        header.learnLine =
            i18n::tr(learningHere ? "app.mapping.header.learnHere" : "app.mapping.header.learnElsewhere");
    return header;
}

bool MidiActivityTracker::observe(const std::optional<MidiActivity>& last)
{
    if (!last || (last_ && *last_ == *last))
        return false;
    last_ = last;
    const auto it =
        std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e)
                     { return e.kind == last->kind && e.channel == last->channel && e.number == last->number; });
    if (it != entries_.end())
        entries_.erase(it);
    entries_.push_back({last->kind, last->channel, last->number, last->value});
    if (entries_.size() > kMaxEntries)
        entries_.erase(entries_.begin());
    return true;
}

std::optional<int> MidiActivityTracker::valueFor(const MidiSource& source) const
{
    for (auto it = entries_.rbegin(); it != entries_.rend(); ++it)
        if (it->kind == source.kind && it->number == source.number &&
            (source.channel == 0 || source.channel == it->channel))
            return it->value;
    return std::nullopt;
}

std::string MidiActivityTracker::textFor(const MidiSource& source) const
{
    if (source.kind == MidiSourceKind::ProgramChange)
        return {};
    const auto v = valueFor(source);
    return v ? std::to_string(*v) : std::string{};
}

void MidiActivityTracker::clear()
{
    entries_.clear();
    last_.reset();
}

void MappingLearnTracker::start(std::string rowId, std::uint32_t nowMs)
{
    target_ = std::move(rowId);
    seenArmed_ = false;
    startedMs_ = nowMs;
}

void MappingLearnTracker::cancel() noexcept
{
    target_.clear();
    seenArmed_ = false;
}

bool MappingLearnTracker::update(bool armed, std::uint32_t nowMs)
{
    if (target_.empty())
        return false;
    if (armed)
    {
        seenArmed_ = true;
        return false;
    }
    const bool expired = static_cast<std::int32_t>(nowMs - startedMs_) >= static_cast<std::int32_t>(kArmGraceMs);
    if (seenArmed_ || expired)
    {
        cancel();
        return true;
    }
    return false;
}

// ---- SHOW
// ------------------------------------------------------------------------------------------------------------

bool mappingEditable(bool showMode, bool linked) noexcept
{
    const ShowModePolicy policy{showMode};
    return linked && policy.isAllowed(RackCommand::MidiLearn) && policy.isAllowed(RackCommand::AddBinding) &&
           policy.isAllowed(RackCommand::UpdateBinding) && policy.isAllowed(RackCommand::RemoveBinding) &&
           policy.isAllowed(RackCommand::SetSnapshotKeyTrigger);
}

std::string mappingLockText(bool showMode, bool linked)
{
    if (showMode)
        return i18n::tr("app.mapping.lock.show");
    if (!linked)
        return i18n::tr("app.mapping.lock.noLink");
    return {};
}

// ---- Órdenes
// ---------------------------------------------------------------------------------------------------------

std::string defaultBindingLabel(const MappingRow& row)
{
    return row.target.empty() ? row.actionText
                              : i18n::tr("app.mapping.add.label", {{"action", std::string_view(row.actionText)},
                                                                   {"target", std::string_view(row.target)}});
}

std::vector<MappingOp> opsToLearn(const MappingRow& row)
{
    MappingOp op;
    switch (row.kind)
    {
    case MappingRow::Kind::SnapshotMidi:
        op.kind = MappingOp::Kind::LearnSnapshot;
        op.snapshot = row.snapshot;
        return {op};
    case MappingRow::Kind::Panic:
        op.kind = MappingOp::Kind::LearnPanic;
        return {op};
    case MappingRow::Kind::Binding:
        if (!row.assigned || row.readOnly)
            return {};
        op.kind = MappingOp::Kind::LearnBinding;
        op.action = row.control;
        op.label = defaultBindingLabel(row);
        op.replace = row.bindingId;
        return {op};
    case MappingRow::Kind::SnapshotKey:
    case MappingRow::Kind::Osc:
        break;
    }
    return {};
}

std::vector<MappingOp> opsToRemove(const MappingRow& row)
{
    if (row.readOnly || !row.assigned)
        return {};
    MappingOp op;
    switch (row.kind)
    {
    case MappingRow::Kind::SnapshotMidi:
        op.kind = MappingOp::Kind::ClearTrigger;
        op.snapshot = row.snapshot;
        return {op};
    case MappingRow::Kind::SnapshotKey:
        op.kind = MappingOp::Kind::ClearKey;
        op.snapshot = row.snapshot;
        return {op};
    case MappingRow::Kind::Panic:
    case MappingRow::Kind::Binding:
        op.kind = MappingOp::Kind::RemoveBinding;
        op.bindingId = row.bindingId;
        return {op};
    case MappingRow::Kind::Osc:
        break;
    }
    return {};
}

std::vector<MappingOp> opsToSetRange(const MappingRow& row, float min, float max, bool inverted)
{
    if (row.kind != MappingRow::Kind::Binding || row.control.kind != ControlActionKind::SetParam || !row.assigned ||
        !finiteUnit(min) || !finiteUnit(max))
        return {};
    MappingOp op;
    op.kind = MappingOp::Kind::UpdateBinding;
    op.bindingId = row.bindingId;
    op.newAction = row.control;
    op.newAction->min = min;
    op.newAction->max = max;
    op.newAction->inverted = inverted;
    return {op};
}

std::vector<MappingOp> opsToSetKey(const MappingRow& row, const std::string& keyText)
{
    if (row.kind != MappingRow::Kind::SnapshotKey || keyText.empty())
        return {};
    MappingOp op;
    op.kind = MappingOp::Kind::SetKey;
    op.snapshot = row.snapshot;
    op.text = keyText;
    return {op};
}

CommandResult applyMappingOp(IRackSource& source, const MappingOp& op)
{
    switch (op.kind)
    {
    case MappingOp::Kind::LearnSnapshot:
        return source.learnSnapshot(op.snapshot);
    case MappingOp::Kind::LearnPanic:
        return source.learnPanic();
    case MappingOp::Kind::LearnBinding:
        return source.learnBinding(op.action, op.label, op.replace);
    case MappingOp::Kind::ClearTrigger:
        return source.setSnapshotTrigger(op.snapshot, std::nullopt);
    case MappingOp::Kind::RemoveBinding:
        return source.removeBinding(op.bindingId);
    case MappingOp::Kind::SetKey:
        return source.setSnapshotKeyTrigger(op.snapshot, op.text);
    case MappingOp::Kind::ClearKey:
        return source.setSnapshotKeyTrigger(op.snapshot, "");
    case MappingOp::Kind::AddBinding:
        return source.addBinding(op.source, op.action, op.label);
    case MappingOp::Kind::UpdateBinding:
        return source.updateBinding(op.bindingId, op.newSource, op.newAction, op.newLabel);
    }
    return CommandResult::Invalid;
}

// ---- Añadir asignación
// -----------------------------------------------------------------------------------------------

std::vector<MapActionChoice> addActionChoices()
{
    std::vector<MapActionChoice> out;
    const auto add = [&](MapAction action, const char* hintKey, bool enabled = true, const char* reasonKey = nullptr)
    {
        MapActionChoice c;
        c.action = action;
        c.text = mapActionLabel(action);
        // i18n-keys: app.mapping.add.hint.*, app.mapping.add.reason.fader
        c.hint = i18n::tr(hintKey);
        c.enabled = enabled;
        // i18n-keys: app.mapping.add.reason.fader
        c.disabledReason = reasonKey != nullptr ? i18n::tr(reasonKey) : std::string();
        out.push_back(std::move(c));
    };
    add(MapAction::Param, "app.mapping.add.hint.param");
    add(MapAction::Bypass, "app.mapping.add.hint.bypass");
    add(MapAction::Mute, "app.mapping.add.hint.mute");
    add(MapAction::RecallSnapshot, "app.mapping.add.hint.recall");
    add(MapAction::NextSnapshot, "app.mapping.add.hint.next");
    add(MapAction::PreviousSnapshot, "app.mapping.add.hint.previous");
    add(MapAction::Panic, "app.mapping.add.hint.panic");
    add(MapAction::Fader, "app.mapping.add.hint.fader", false, "app.mapping.add.reason.fader");
    return out;
}

std::vector<MidiSourceKind> allowedSourceKinds(MapAction action)
{
    switch (action)
    {
    case MapAction::Param:
        return {MidiSourceKind::ControlChange, MidiSourceKind::Note};
    case MapAction::Fader:
        return {};
    default:
        return {MidiSourceKind::ProgramChange, MidiSourceKind::ControlChange, MidiSourceKind::Note};
    }
}

std::optional<ControlAction> draftAction(const MappingDraft& draft)
{
    ControlAction a;
    switch (draft.action)
    {
    case MapAction::RecallSnapshot:
        a.kind = ControlActionKind::RecallSnapshot;
        a.snapshot = draft.snapshot;
        break;
    case MapAction::NextSnapshot:
    case MapAction::PreviousSnapshot:
        a.kind = ControlActionKind::StepSnapshot;
        a.step = draft.action == MapAction::NextSnapshot ? 1 : -1;
        break;
    case MapAction::Panic:
        a.kind = ControlActionKind::Panic;
        break;
    case MapAction::Param:
        if (!draft.param)
            return std::nullopt;
        a.kind = ControlActionKind::SetParam;
        a.param = {draft.plugin, *draft.param};
        a.min = draft.min;
        a.max = draft.max;
        a.inverted = draft.inverted;
        break;
    case MapAction::Bypass:
        a.kind = ControlActionKind::SetBypass;
        a.plugin = draft.plugin;
        break;
    case MapAction::Mute:
        a.kind = ControlActionKind::SetMute;
        a.channel = draft.channel;
        break;
    case MapAction::Fader:
        return std::nullopt; // `setGain` no existe en el motor: no se envía nada
    }
    if (!isValidBindingAction(a))
        return std::nullopt;
    return a;
}

std::optional<MidiSource> draftSource(const MappingDraft& draft)
{
    if (!draft.number)
        return std::nullopt;
    MidiSource s;
    s.kind = draft.kind;
    s.channel = draft.midiChannel;
    s.number = *draft.number;
    if (!isValidMidiSource(s))
        return std::nullopt;
    return s;
}

namespace
{
std::string draftTarget(const MappingDraft& draft, const RackState& state)
{
    switch (draft.action)
    {
    case MapAction::RecallSnapshot:
        return snapshotTargetText(state, draft.snapshot);
    case MapAction::Param:
    case MapAction::Bypass:
        return pluginTargetText(state, draft.plugin);
    case MapAction::Mute:
        return channelTargetText(state, draft.channel);
    case MapAction::Panic:
        return i18n::tr("app.mapping.target.panic");
    default:
        return i18n::tr("app.mapping.target.cueList");
    }
}

/// Etiqueta por defecto del binding nuevo: «acción · objetivo» (un dato que se guarda con el binding; ADR-0019 §10).
std::string draftLabel(const MappingDraft& draft, const RackState& state)
{
    const auto action = mapActionLabel(draft.action);
    const auto target = draftTarget(draft, state);
    return i18n::tr("app.mapping.add.label",
                    {{"action", std::string_view(action)}, {"target", std::string_view(target)}});
}
} // namespace

std::string draftProblem(const MappingDraft& draft, const RackState& state, bool manual)
{
    switch (draft.action)
    {
    case MapAction::Fader:
        return i18n::tr("app.mapping.problem.fader");
    case MapAction::RecallSnapshot:
        if (indexOfSnapshot(state, draft.snapshot) < 0)
            return i18n::tr("app.mapping.problem.chooseCue");
        break;
    case MapAction::Param:
        if (findPlugin(state, draft.plugin).slot == nullptr)
            return i18n::tr("app.mapping.problem.choosePlugin");
        if (!draft.param)
            return i18n::tr("app.mapping.problem.chooseParam");
        if (!finiteUnit(draft.min) || !finiteUnit(draft.max))
            return i18n::tr("app.mapping.problem.range");
        break;
    case MapAction::Bypass:
        if (findPlugin(state, draft.plugin).slot == nullptr)
            return i18n::tr("app.mapping.problem.choosePlugin");
        break;
    case MapAction::Mute:
        if (channelIndex(state, draft.channel) < 0)
            return i18n::tr("app.mapping.problem.chooseChannel");
        break;
    default:
        break;
    }
    if (!manual)
        return {};
    const auto kinds = allowedSourceKinds(draft.action);
    if (std::find(kinds.begin(), kinds.end(), draft.kind) == kinds.end())
        return i18n::tr("app.mapping.problem.kind");
    if (draft.midiChannel < 0 || draft.midiChannel > 16)
        return i18n::tr("app.mapping.problem.midiChannel");
    if (!draft.number)
        return i18n::tr(draft.kind == MidiSourceKind::ControlChange ? "app.mapping.problem.numberCc"
                        : draft.kind == MidiSourceKind::Note        ? "app.mapping.problem.numberNote"
                                                                    : "app.mapping.problem.numberProgram");
    if (*draft.number < 0 || *draft.number > 127)
        return i18n::tr("app.mapping.problem.numberRange");
    return {};
}

std::vector<MappingOp> opsToAdd(const MappingDraft& draft, const RackState& state)
{
    if (!draftProblem(draft, state, true).empty())
        return {};
    const auto action = draftAction(draft);
    const auto source = draftSource(draft);
    if (!action || !source)
        return {};
    MappingOp op;
    op.kind = MappingOp::Kind::AddBinding;
    op.action = *action;
    op.source = *source;
    op.label = draft.label.empty() ? draftLabel(draft, state) : draft.label;
    return {op};
}

std::vector<MappingOp> opsToLearnDraft(const MappingDraft& draft, const RackState& state)
{
    if (!draftProblem(draft, state, false).empty())
        return {};
    const auto action = draftAction(draft);
    if (!action)
        return {};
    MappingOp op;
    op.kind = MappingOp::Kind::LearnBinding;
    op.action = *action;
    op.label = draft.label.empty() ? draftLabel(draft, state) : draft.label;
    return {op};
}
} // namespace backlinedsp::ui
