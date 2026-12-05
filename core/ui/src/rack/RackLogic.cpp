#include "backlinedsp/ui/rack/RackLogic.h"

#include "backlinedsp/edition/LimitChecks.h"
#include "backlinedsp/session/ActiveSet.h"
#include "backlinedsp/session/PluginPlacement.h"
#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/rack/ChainState.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include <algorithm>
#include <cstdio>

namespace backlinedsp::ui
{
namespace
{
constexpr const char* kArrow = "\xE2\x86\x92"; // flecha derecha (UTF-8)

// WS-166 (b): la toma publicada del envío (`sends[].from`). El motor la publica SIEMPRE (también la clásica: «trim» o
// «pre»), así que la interfaz la lee y no la deduce. Sólo como RESPALDO para un motor antiguo que no la publique (y
// para `MockEngine`, que guarda la clásica como «sin from») se toma la clásica que diga `pre`. Una toma que no es del
// propio canal (no debería publicarse) vale como la clásica.
SendTap tapOfSend(const SendModel& send)
{
    SendTap tap;
    tap.kind = send.pre ? SendTap::Kind::Pre : SendTap::Kind::Trim;
    if (!send.from)
        return tap;
    switch (send.from->kind)
    {
    case EndpointKind::In:
        tap.kind = SendTap::Kind::Input;
        break;
    case EndpointKind::Pre:
        tap.kind = SendTap::Kind::Pre;
        break;
    case EndpointKind::Trim:
        tap.kind = SendTap::Kind::Trim;
        break;
    case EndpointKind::Plugin:
        tap.kind = SendTap::Kind::Plugin;
        tap.plugin = PluginId{send.from->number};
        break;
    case EndpointKind::Node:
        tap.kind = SendTap::Kind::Node;
        tap.node = makeNodeId(NodeSpace::Host, send.from->number);
        break;
    case EndpointKind::OtherIn:
        break;
    }
    return tap;
}

template <typename T, typename Id> bool containsId(const std::vector<T>& v, Id id)
{
    return std::find(v.begin(), v.end(), id) != v.end();
}

std::uint32_t parseColour(const std::string& hex)
{
    // "#RRGGBB" -> 0xFFRRGGBB; cualquier otra cosa -> gris neutro de respaldo.
    constexpr std::uint32_t fallback = 0; // 0 = sin color: la vista usa el borde del tema
    if (hex.size() != 7 || hex[0] != '#')
        return fallback;
    std::uint32_t v = 0;
    for (std::size_t i = 1; i < 7; ++i)
    {
        const char c = hex[i];
        std::uint32_t d = 0;
        if (c >= '0' && c <= '9')
            d = static_cast<std::uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f')
            d = static_cast<std::uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            d = static_cast<std::uint32_t>(c - 'A' + 10);
        else
            return fallback;
        v = (v << 4) | d;
    }
    return 0xFF000000u | v;
}

std::string signedDb(float db)
{
    return formatDbUnitText(static_cast<double>(db)); // WS-140
}

SnapshotView makeSnapshotView(const SessionModel& session, const Snapshot& sn);

const PluginModel* lookupPlugin(const SessionModel& session, PluginId id)
{
    const auto it =
        std::find_if(session.plugins.begin(), session.plugins.end(), [id](const PluginModel& p) { return p.id == id; });
    return it == session.plugins.end() ? nullptr : &*it;
}
} // namespace

namespace
{
SnapshotView makeSnapshotView(const SessionModel& session, const Snapshot& sn)
{
    SnapshotView v;
    v.id = sn.id;
    v.name = sn.name;
    v.trigger = sn.trigger;
    v.keyTrigger = sn.keyTrigger;
    for (const auto& c : sn.channels)
    {
        const auto* ch = findChannel(session, c.channel);
        if (ch == nullptr)
            continue;
        const auto position = static_cast<int>(ch - session.channels.data()) + 1;
        v.channelLines.push_back(std::to_string(position) + "  " + ch->name + "  " + signedDb(c.gainDb) +
                                 (c.mute ? "  MUTE" : ""));
    }
    for (const auto& p : sn.plugins)
        if (const auto* pm = lookupPlugin(session, p.plugin))
            v.pluginLines.push_back((pm->label.empty() ? pm->ref.name : pm->label) +
                                    (p.bypass ? "  BYPASS" : "  activo"));
    // WS-081: los valores tal cual, para comparar con el estado vivo.
    for (const auto& c : sn.channels)
        v.values.channels.push_back({c.channel, c.gainDb, c.mute});
    for (const auto& p : sn.plugins)
    {
        ValuePlugin vp;
        vp.id = p.plugin;
        vp.bypass = p.bypass;
        for (const auto& prm : p.params)
            vp.params.push_back({prm.id, prm.value, 0, {}});
        v.values.plugins.push_back(std::move(vp));
    }
    for (const auto& snd : sn.sends)
        v.values.sends.push_back({snd.node, snd.gainDb, snd.mute});
    return v;
}
} // namespace

float estimatedLatencyMs(const PluginModel& plugin) noexcept
{
    static constexpr float table[] = {0.0f, 0.4f, 0.8f, 1.3f, 2.7f};
    return table[plugin.id.value % 5u];
}

RackState buildRackState(const SessionModel& session, const EditionLimits& limits, const std::vector<ChannelId>& soloed,
                         bool showMode)
{
    RackState s;
    s.showName = session.name;
    s.sessionId = session.id; // WS-073
    s.sampleRate = session.audio.sampleRate;
    s.bufferSize = session.audio.bufferSize;
    s.latencyBudgetMs = session.latencyBudgetMs; // WS-048 (b)
    s.showMode = showMode;
    s.limits = limits;
    s.isFreeEdition = limits == kFreeEditionLimits || limits == kReferenceLimits;

    const ActiveSet active = resolveActiveSet(session, limits); // WS-016
    for (const auto& ch : session.channels)
    {
        ChannelView cv;
        cv.id = ch.id;
        cv.name = ch.name;
        cv.colourArgb = parseColour(ch.color);
        cv.gainDb = ch.gainDb;
        cv.mute = ch.mute;
        cv.in = ch.in;
        cv.out = ch.out;
        cv.solo = containsId(soloed, ch.id);
        cv.active = containsId(active.activeChannels, ch.id);
        cv.bus = ch.kind == ChannelKind::Bus;
        cv.outBus = ch.outBus; // WS-166 (a)
        // WS-211 (c); `stageGainsKnown` lo decide quien conoce al motor (la proyección del documento de estado o el
        // motor simulado), no el modelo de sesión
        cv.inputGainDb = ch.inputGainDb;
        cv.busRole = cv.bus ? ch.busRole : BusRole::Fx;
        for (const auto& other : session.channels) // WS-090: lo que se poda al quitar este canal
        {
            if (other.id == ch.id)
                continue;
            if (other.outBus == ch.id) // QA de WS-166 (a)
                cv.outSources.push_back(other.id);
            for (const auto& send : other.sends)
                if (send.toBus == ch.id)
                    cv.sendSources.push_back(other.id);
            for (const auto& c : other.routing)
                if (c.from.kind == EndpointKind::OtherIn && c.from.number == ch.id.value)
                    cv.keySources.push_back(other.id);
        }
        // Cadena en orden de proceso. Un canal con routing se proyecta desde su grafo (WS-044): el Rack lo muestra en
        // el orden topológico y, si no es lineal, sólo lectura y con el motivo.
        std::vector<PluginId> order = ch.chain;
        float graphLatency = -1.0f;
        if (!ch.routing.empty())
        {
            const ChainState graph = buildChainState(session, ch.id);
            cv.shape = graph.shape;
            cv.shapeReason = graph.shapeReason;
            std::vector<const ChainNodeView*> plugins;
            for (const auto& node : graph.nodes)
                if (node.kind == ChainNodeKind::Plugin)
                    plugins.push_back(&node);
            std::stable_sort(plugins.begin(), plugins.end(), [](const ChainNodeView* a, const ChainNodeView* b)
                             { return a->column != b->column ? a->column < b->column : a->row < b->row; });
            order.clear();
            for (const auto* node : plugins)
                order.push_back(node->plugin);
            if (graph.shape != ChannelShape::Linear)
                graphLatency = graph.totalLatencyMs;
        }
        for (const auto& send : ch.sends)
        {
            SendLine line;
            line.id = send.id;
            line.pre = send.pre;
            line.toBus = send.toBus; // WS-162
            line.toSidechain = send.toSidechain;
            line.gainDb = send.gainDb;
            line.mute = send.mute;
            line.tap = tapOfSend(send); // WS-166 (b)
            if (send.toSidechain.isValid())
                line.text = std::string(kArrow) + " " + sidechainTargetName(session, send.toSidechain);
            else if (const auto* bus = findChannel(session, send.toBus))
                line.text = std::string(kArrow) + " " + bus->name;
            else
                line.text = std::string(kArrow) + " ?";
            cv.sends.push_back(std::move(line));
        }
        float chainLatency = 0.0f;
        for (const auto pid : order)
        {
            SlotView sv;
            sv.id = pid;
            if (const auto* p = lookupPlugin(session, pid))
            {
                sv.label = p->label.empty() ? p->ref.name : p->label;
                sv.format = std::string(toString(p->ref.format));
                sv.uid = p->ref.uid;
                sv.vendor = p->ref.vendor; // WS-073
                sv.bypass = p->bypass;
                sv.missing = p->missing;
                sv.active = cv.active && containsId(active.activePlugins, pid);
                sv.latencyMs = estimatedLatencyMs(*p);
                sv.scBadge = sidechainBadge(session, pid);
                sv.noSidechain = p->sidechainChannels.has_value() && *p->sidechainChannels == 0;
                sv.keyKnown = p->sidechainChannels.has_value() && *p->sidechainChannels > 0; // WS-204
                if (sv.active && !sv.bypass)
                    chainLatency += sv.latencyMs;
            }
            else
            {
                sv.label = "?";
                sv.missing = true;
                sv.active = false;
            }
            cv.slots.push_back(std::move(sv));
        }
        if (cv.active)
            s.latencyMs = std::max(s.latencyMs, graphLatency >= 0.0f ? graphLatency : chainLatency);
        s.channels.push_back(std::move(cv));
    }

    s.usage = computeUsage(active, limits, 0);

    for (const auto& sn : session.snapshots)
        s.snapshots.push_back(makeSnapshotView(session, sn));
    // WS-081: valores vivos (mismos campos que guarda un snapshot). Los parámetros salen de la proyección de la sesión;
    // la fuente del protocolo los sustituye por los del documento de estado.
    for (const auto& c : session.channels)
    {
        s.live.channels.push_back({c.id, c.gainDb, c.mute});
        for (const auto& send : c.sends)
            s.live.sends.push_back({send.id, send.gainDb, send.mute});
    }
    for (const auto& p : session.plugins)
    {
        ValuePlugin vp;
        vp.id = p.id;
        vp.bypass = p.bypass;
        for (const auto& prm : p.params)
            vp.params.push_back({prm.id, prm.value, prm.numSteps, prm.name});
        s.live.plugins.push_back(std::move(vp));
    }
    if (session.activeSnapshot)
        for (std::size_t i = 0; i < session.snapshots.size(); ++i)
            if (session.snapshots[i].id == *session.activeSnapshot)
                s.activeSnapshotIndex = static_cast<int>(i);
    return s;
}

ChannelModel* findChannel(SessionModel& session, ChannelId id)
{
    for (auto& c : session.channels)
        if (c.id == id)
            return &c;
    return nullptr;
}

const ChannelModel* findChannel(const SessionModel& session, ChannelId id)
{
    for (const auto& c : session.channels)
        if (c.id == id)
            return &c;
    return nullptr;
}

PluginModel* findPlugin(SessionModel& session, PluginId id)
{
    for (auto& p : session.plugins)
        if (p.id == id)
            return &p;
    return nullptr;
}

ChannelModel* findChannelOfPlugin(SessionModel& session, PluginId id)
{
    for (auto& c : session.channels)
        if (containsId(c.chain, id))
            return &c;
    return nullptr;
}

CommandResult movePluginInSession(SessionModel& session, PluginId plugin, ChannelId destination, int gapIndex)
{
    auto* src = findChannelOfPlugin(session, plugin);
    auto* dst = findChannel(session, destination);
    if (src == nullptr || dst == nullptr)
        return CommandResult::NotFound;
    if (gapIndex < 0 || gapIndex > static_cast<int>(dst->chain.size()))
        return CommandResult::Invalid;

    const auto srcIt = std::find(src->chain.begin(), src->chain.end(), plugin);
    const int srcIndex = static_cast<int>(srcIt - src->chain.begin());
    int finalIndex = gapIndex;
    if (src == dst && srcIndex < gapIndex)
        --finalIndex;
    if (src == dst && finalIndex == srcIndex)
        return CommandResult::NoChange;

    src->chain.erase(srcIt);
    dst->chain.insert(dst->chain.begin() + finalIndex, plugin);
    return CommandResult::Ok;
}

CommandResult copyPluginInSession(SessionModel& session, const EditionLimits& limits, PluginId plugin,
                                  ChannelId destination, int gapIndex)
{
    const auto* original = findPlugin(session, plugin);
    const auto* dstCheck = findChannel(session, destination);
    if (original == nullptr || dstCheck == nullptr)
        return CommandResult::NotFound;
    if (gapIndex < 0 || gapIndex > static_cast<int>(dstCheck->chain.size()))
        return CommandResult::Invalid;
    if (checkCanAddPlugin(session, limits))
        return CommandResult::LimitReached;

    PluginModel copy = *original; // mismo estado y parámetros
    copy.id = PluginId{session.nextId.pl++};
    const auto newId = copy.id;
    session.plugins.push_back(std::move(copy)); // invalida `original`; ya no se usa
    auto* dst = findChannel(session, destination);
    dst->chain.insert(dst->chain.begin() + gapIndex, newId);
    return CommandResult::Ok;
}

namespace
{
/// Alta atómica de un plugin en un canal y conexión según `place` (WS-203; la misma lógica que `plugin.load` del motor,
/// WS-202). Un canal con ramas deja el plugin antes del fader si no hay `place`: nunca queda suelto. Si algo falla no
/// cambia nada.
CommandResult adoptPlugin(SessionModel& session, const EditionLimits& limits, ChannelId channel, PluginModel plugin,
                          int gapIndex, const std::optional<PluginPlace>& place)
{
    auto* ch = findChannel(session, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (gapIndex < 0 || gapIndex > static_cast<int>(ch->chain.size()))
        return CommandResult::Invalid;
    if (checkCanAddPlugin(session, limits))
        return CommandResult::LimitReached;
    plugin.id = PluginId{session.nextId.pl};
    const auto id = plugin.id;
    ChannelModel candidate = *ch;
    candidate.chain.insert(candidate.chain.begin() + gapIndex, id);
    session.plugins.push_back(std::move(plugin)); // provisional: placePlugin() lo busca en la sesión
    if (place || !candidate.routing.empty())
    {
        const auto nextNd = session.nextId.nd;
        const auto placed = placePlugin(session, candidate, id, place.value_or(PluginPlace{}));
        if (placed.error)
        {
            session.plugins.pop_back();
            session.nextId.nd = nextNd;
            return placed.error->code == ErrorCode::NotFoundNode || placed.error->code == ErrorCode::NotFoundChannel
                       ? CommandResult::NotFound
                       : CommandResult::Invalid;
        }
    }
    ++session.nextId.pl;
    *findChannel(session, channel) = std::move(candidate);
    return CommandResult::Ok;
}
} // namespace

CommandResult addPluginToSession(SessionModel& session, const EditionLimits& limits, ChannelId channel,
                                 const std::string& label)
{
    const auto* ch = findChannel(session, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    PluginModel p;
    p.label = label;
    p.ref.name = label;
    return adoptPlugin(session, limits, channel, std::move(p), static_cast<int>(ch->chain.size()), std::nullopt);
}

CommandResult addPluginToSession(SessionModel& session, const EditionLimits& limits, ChannelId channel,
                                 const PluginRef& plugin, int gapIndex, std::optional<int> sidechainChannels)
{
    return addPluginPlacedToSession(session, limits, channel, plugin, gapIndex, std::nullopt, sidechainChannels);
}

CommandResult addPluginPlacedToSession(SessionModel& session, const EditionLimits& limits, ChannelId channel,
                                       const PluginRef& plugin, int gapIndex, const std::optional<PluginPlace>& place,
                                       std::optional<int> sidechainChannels)
{
    PluginModel p;
    p.label = plugin.name;
    p.ref = plugin;
    p.sidechainChannels = sidechainChannels;
    return adoptPlugin(session, limits, channel, std::move(p), gapIndex, place);
}

CommandResult removePluginFromSession(SessionModel& session, PluginId plugin)
{
    auto* ch = findChannelOfPlugin(session, plugin);
    if (ch == nullptr)
        return CommandResult::NotFound;
    ch->chain.erase(std::find(ch->chain.begin(), ch->chain.end(), plugin));
    // WS-044: ningún cable ni envío puede quedar apuntando a un plugin que ya no existe. WS-203: la misma regla que el
    // motor (ADR-0013 decisión 5): quitar un plugin es sustituirlo por un cable, salvo que una rama hermana ya lleve
    // esa señal a la unión; `unlinkPlugin` (WS-202) es la única copia de esa lógica.
    for (auto& c : session.channels)
    {
        unlinkPlugin(c, plugin);
        std::erase_if(c.sends, [plugin](const SendModel& k) { return k.toSidechain == plugin; });
    }
    session.plugins.erase(std::remove_if(session.plugins.begin(), session.plugins.end(),
                                         [plugin](const PluginModel& p) { return p.id == plugin; }),
                          session.plugins.end());
    return CommandResult::Ok;
}

int gapIndexForY(int y, int rowPitch, int slotCount) noexcept
{
    if (rowPitch <= 0 || slotCount <= 0)
        return 0;
    return std::clamp((y + rowPitch / 2) / rowPitch, 0, slotCount);
}

int chainHeight(int slotCount, int rowHeight, int gap, int sendCount) noexcept
{
    return (std::max(slotCount, 0) + 1 + std::max(sendCount, 0)) * (rowHeight + gap);
}

CommandResult applySlotChoice(IRackSource& source, PluginId plugin, SlotChoice choice)
{
    const auto& st = source.state();
    const ChannelView* owner = nullptr;
    int index = -1;
    for (const auto& ch : st.channels)
        for (std::size_t i = 0; i < ch.slots.size(); ++i)
            if (ch.slots[i].id == plugin)
            {
                owner = &ch;
                index = static_cast<int>(i);
            }
    if (owner == nullptr)
        return CommandResult::NotFound;

    const auto findTarget = [&]() -> const ChannelView*
    {
        for (const auto& c : st.channels)
            if (c.id == choice.target)
                return &c;
        return nullptr;
    };

    switch (choice.action)
    {
    case SlotAction::Open:
        return CommandResult::NoChange; // la vista abre la pantalla del plugin (WS-032); no hay comando que enviar
    case SlotAction::ToggleBypass:
        return source.setBypass(plugin, !owner->slots[static_cast<std::size_t>(index)].bypass);
    case SlotAction::MoveUp:
        return index == 0 ? CommandResult::NoChange : source.movePlugin(plugin, owner->id, index - 1);
    case SlotAction::MoveDown:
        return index + 1 >= static_cast<int>(owner->slots.size()) ? CommandResult::NoChange
                                                                  : source.movePlugin(plugin, owner->id, index + 2);
    case SlotAction::MoveToChannel:
    {
        const auto* dst = findTarget();
        return dst == nullptr ? CommandResult::NotFound
                              : source.movePlugin(plugin, dst->id, static_cast<int>(dst->slots.size()));
    }
    case SlotAction::CopyToChannel:
    {
        const auto* dst = findTarget();
        return dst == nullptr ? CommandResult::NotFound
                              : source.copyPlugin(plugin, dst->id, static_cast<int>(dst->slots.size()));
    }
    case SlotAction::Replace:
        // Cargar otro plugin es una carga: el modo SHOW la bloquea. Si no, la vista abre la biblioteca en modo
        // "sustituir slot" y es ella quien envía replacePlugin() al elegir (WS-032 a); aquí no hay nada que enviar.
        return ShowModePolicy{st.showMode}.isAllowed(RackCommand::AddPlugin) ? CommandResult::NoChange
                                                                             : CommandResult::Locked;
    case SlotAction::Remove:
        return source.removePlugin(plugin);
    case SlotAction::KeyFrom:
        return CommandResult::NoChange; // la vista abre «Key desde…»; elegir envía `applyKeySource` (ChainLogic)
    }
    return CommandResult::Invalid;
}

std::string freeIndicatorText(const RackState& state)
{
    if (!state.isFreeEdition)
        return {};
    // Con tope: «4/4 canales · 5/5 plugins (Free)»; sin tope (la Free actual, WS-187): «N canales · M plugins», sin
    // «/».
    const auto part = [](const LimitUsage& usage, const char* one, const char* many)
    {
        if (isUnlimited(usage.max))
            return std::to_string(usage.used) + " " + (usage.used == 1 ? one : many);
        return std::to_string(usage.used) + "/" + std::to_string(usage.max) + " " + many;
    };
    const bool capped = !isUnlimited(state.usage.channels.max) || !isUnlimited(state.usage.pluginInstances.max);
    return part(state.usage.channels, "canal", "canales") + " \xC2\xB7 " +
           part(state.usage.pluginInstances, "plugin", "plugins") + (capped ? " (Free)" : "");
}

std::string snapshotText(const RackState& state)
{
    if (state.activeSnapshotIndex < 0 || state.activeSnapshotIndex >= static_cast<int>(state.snapshots.size()))
        return "Sin cue";
    const auto& sn = state.snapshots[static_cast<std::size_t>(state.activeSnapshotIndex)];
    return cueLabel(state.activeSnapshotIndex + 1, sn.name);
}

std::string rateText(const RackState& state)
{
    return formatSampleRateText(state.sampleRate) + " \xC2\xB7 " + std::to_string(state.bufferSize); // WS-140
}

std::string latencyText(const RackState& state)
{
    return "Latencia: " + formatMsValueText(static_cast<double>(state.latencyMs)); // WS-140
}

std::string describeResult(CommandResult result)
{
    switch (result)
    {
    case CommandResult::Ok:
    case CommandResult::NoChange:
        return {};
    case CommandResult::NotFound:
        return "Elemento no encontrado";
    case CommandResult::Locked:
        return "Bloqueado por modo show";
    case CommandResult::LimitReached:
        return "L\xC3\xADmite de la edici\xC3\xB3n alcanzado";
    case CommandResult::Invalid:
        return "Operaci\xC3\xB3n no v\xC3\xA1lida";
    case CommandResult::Unsupported:
        return "A\xC3\xBAn no disponible";
    }
    return {};
}
} // namespace backlinedsp::ui
