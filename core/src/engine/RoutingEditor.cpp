// Edición del routing libre de la sesión (WS-025): ver RoutingEditor.h.

#include "engine/RoutingEditor.h"

#include "backlinedsp/edition/LimitChecks.h"
#include "backlinedsp/session/ActiveSet.h"
#include "backlinedsp/session/PluginPlacement.h"
#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/session/StripBridge.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <unordered_map>
#include <unordered_set>

namespace backlinedsp
{
namespace
{
constexpr const char* kColors[] = {"#E0A030", "#30A0E0", "#60C060", "#A060E0", "#E06060", "#40C0B0"};

EditOutcome fail(ErrorCode code, std::string message)
{
    EditOutcome outcome;
    outcome.error = makeError(code, std::move(message));
    return outcome;
}

EditOutcome failWith(ErrorInfo error)
{
    EditOutcome outcome;
    outcome.error = std::move(error);
    return outcome;
}

EditOutcome okWith(std::string data = {})
{
    EditOutcome outcome;
    outcome.data = std::move(data);
    return outcome;
}

ChannelModel* findChannel(SessionModel& s, ChannelId id)
{
    const auto it =
        std::find_if(s.channels.begin(), s.channels.end(), [&](const ChannelModel& c) { return c.id == id; });
    return it == s.channels.end() ? nullptr : &*it;
}

const PluginModel* findPlugin(const SessionModel& s, PluginId id)
{
    const auto it = std::find_if(s.plugins.begin(), s.plugins.end(), [&](const PluginModel& p) { return p.id == id; });
    return it == s.plugins.end() ? nullptr : &*it;
}

EditOutcome noChannel(ChannelId id)
{
    return fail(ErrorCode::NotFoundChannel, "No existe el canal " + toString(id));
}

bool isActive(const ActiveSet& active, ChannelId id)
{
    return std::find(active.activeChannels.begin(), active.activeChannels.end(), id) != active.activeChannels.end();
}

/// Rechazo si el canal pasa del límite de la edición (no se edita lo que no procesa).
std::optional<EditOutcome> requireActive(const SessionModel& s, const EditionLimits& limits, ChannelId id)
{
    if (isActive(resolveActiveSet(s, limits), id))
        return std::nullopt;
    return fail(ErrorCode::LimitChannels,
                "El canal " + toString(id) + " está fuera de la edición y no se puede editar");
}

bool ownsPlugin(const ChannelModel& channel, std::uint32_t plugin)
{
    return std::any_of(channel.chain.begin(), channel.chain.end(), [&](PluginId id) { return id.value == plugin; });
}

bool ownsNode(const ChannelModel& channel, std::uint32_t number)
{
    return std::any_of(channel.nodes.begin(), channel.nodes.end(),
                       [&](const HostNodeModel& node) { return nodeNumber(node.id) == number; });
}

/// "chN.in" del propio canal es su entrada: se normaliza a "in".
Endpoint normalize(Endpoint endpoint, ChannelId own)
{
    if (endpoint.kind == EndpointKind::OtherIn && endpoint.number == own.value)
        return {EndpointKind::In, 0};
    return endpoint;
}

/// Comprueba que el extremo existe (NotFoundEndpoint) y pertenece al canal cuando hace falta (BadEndpoint).
std::optional<ErrorInfo> checkExists(const SessionModel& s, const ChannelModel& channel, const Endpoint& endpoint)
{
    switch (endpoint.kind)
    {
    case EndpointKind::In:
    case EndpointKind::Pre:
    case EndpointKind::Trim:
        return std::nullopt;
    case EndpointKind::OtherIn:
        if (!std::any_of(s.channels.begin(), s.channels.end(),
                         [&](const ChannelModel& c) { return c.id.value == endpoint.number; }))
            return makeError(ErrorCode::NotFoundEndpoint, "No existe el canal ch" + std::to_string(endpoint.number));
        return std::nullopt;
    case EndpointKind::Plugin:
        if (!findPlugin(s, PluginId{endpoint.number}))
            return makeError(ErrorCode::NotFoundEndpoint, "No existe el plugin pl" + std::to_string(endpoint.number));
        if (!ownsPlugin(channel, endpoint.number))
            return makeError(ErrorCode::RoutingBadEndpoint, "El plugin pl" + std::to_string(endpoint.number) +
                                                                " no está en la cadena de " + toString(channel.id));
        return std::nullopt;
    case EndpointKind::Node:
        if (!ownsNode(channel, endpoint.number))
            return makeError(ErrorCode::NotFoundEndpoint,
                             "No existe el nodo nd" + std::to_string(endpoint.number) + " en " + toString(channel.id));
        return std::nullopt;
    }
    return std::nullopt;
}

/// Validación completa de una conexión nueva (existencia, dirección y puerto).
std::optional<ErrorInfo> checkConnection(const SessionModel& s, const ChannelModel& channel, const Endpoint& from,
                                         const Endpoint& to, InputPort port)
{
    if (const auto error = checkExists(s, channel, from))
        return error;
    if (const auto error = checkExists(s, channel, to))
        return error;
    if (from.kind == EndpointKind::Pre || from.kind == EndpointKind::Trim)
        return makeError(ErrorCode::RoutingBadEndpoint,
                         "«pre» y «trim» no son orígenes: su salida va fija hacia el trim y la salida del canal");
    if (to.kind == EndpointKind::In || to.kind == EndpointKind::Trim || to.kind == EndpointKind::OtherIn)
        return makeError(ErrorCode::RoutingBadEndpoint,
                         "El destino de una conexión debe ser un plugin, un nodo propio o el pre del canal");
    if (port == InputPort::Sidechain)
    {
        if (to.kind != EndpointKind::Plugin)
            return makeError(ErrorCode::RoutingBadEndpoint, "Sólo un plugin tiene puerto de sidechain");
        const auto* plugin = findPlugin(s, PluginId{to.number});
        if (plugin && plugin->sidechainChannels && *plugin->sidechainChannels == 0)
            return makeError(ErrorCode::RoutingNoSidechain,
                             "El plugin pl" + std::to_string(to.number) + " se preparó sin bus de sidechain");
    }
    return std::nullopt;
}

/// Pasa el canal a forma libre (routing explícito) si estaba en forma lineal.
void makeFree(ChannelModel& channel, const SessionModel& s)
{
    if (!channel.routing.empty())
        return;
    channel = applyStrip(channel, toFreeForm(toStripDescription(channel, s)));
}

RackLayout layoutWith(const SessionModel& s, const ActiveSet& active, const ChannelModel* replacement)
{
    RackLayout rack;
    for (const auto& channel : s.channels)
    {
        const ChannelModel& used = replacement && replacement->id == channel.id ? *replacement : channel;
        auto strip = toStripDescription(used, s);
        strip.active = isActive(active, channel.id);
        rack.channels.push_back(std::move(strip));
    }
    return rack;
}

/// ¿El canal candidato introduce un ciclo que la sesión actual no tenía?
bool createsCycle(const SessionModel& s, const EditionLimits& limits, const ChannelModel& candidate)
{
    const auto active = resolveActiveSet(s, limits);
    if (!hasCycle(describeRack(layoutWith(s, active, &candidate))))
        return false;
    return !hasCycle(describeRack(layoutWith(s, active, nullptr)));
}

EditOutcome cycleError()
{
    return fail(ErrorCode::RoutingCycle, "La conexión crearía un ciclo en el grafo del canal");
}

SendModel* findSend(ChannelModel& channel, NodeId id)
{
    const auto it =
        std::find_if(channel.sends.begin(), channel.sends.end(), [&](const SendModel& send) { return send.id == id; });
    return it == channel.sends.end() ? nullptr : &*it;
}

EditOutcome noNode(NodeId id)
{
    return fail(ErrorCode::NotFoundNode, "No existe el nodo " + hostNodeToString(id));
}

NodeId nextHostNode(SessionModel& s)
{
    return makeNodeId(NodeSpace::Host, s.nextId.nd++);
}

/// WS-165: toma pedida en `send.add`/`send.set {from}` una vez validada.
struct ResolvedTap
{
    std::optional<Endpoint> from; ///< toma intermedia (In, Plugin o Node Sum del propio canal); sin valor = clásica
    std::optional<bool> pre;      ///< «pre»/«trim» piden esa toma clásica (true = pre)
};

/// WS-165: valida la toma `requested` de un envío del canal `channel`. Sólo vale una toma del propio canal: su entrada,
/// un plugin de su cadena o uno de sus nodos Sum («chN.in» propio = «in»; «pre» y «trim» = la toma clásica). Un nodo
/// Send no es toma (WS-164: la sesión no lo admite). `routing.badEndpoint` si es de otro canal o un nodo que no es
/// Sum; `notFound.endpoint` si no existe.
std::optional<ErrorInfo> resolveTap(const SessionModel& s, const ChannelModel& channel, Endpoint requested,
                                    ResolvedTap& tap)
{
    requested = normalize(requested, channel.id);
    switch (requested.kind)
    {
    case EndpointKind::Pre:
        tap.pre = true;
        return std::nullopt;
    case EndpointKind::Trim:
        tap.pre = false;
        return std::nullopt;
    case EndpointKind::In:
        tap.from = requested;
        return std::nullopt;
    case EndpointKind::OtherIn:
        return makeError(ErrorCode::RoutingBadEndpoint,
                         "La toma de un envío es del propio canal (in, plN, ndN, pre o trim), no la entrada de ch" +
                             std::to_string(requested.number));
    case EndpointKind::Plugin:
        if (auto error = checkExists(s, channel, requested))
            return error;
        tap.from = requested;
        return std::nullopt;
    case EndpointKind::Node:
    {
        const auto own = std::find_if(channel.nodes.begin(), channel.nodes.end(), [&](const HostNodeModel& node)
                                      { return nodeNumber(node.id) == requested.number; });
        if (own != channel.nodes.end())
        {
            if (own->kind != HostNodeKind::Sum)
                return makeError(ErrorCode::RoutingBadEndpoint,
                                 "El nodo nd" + std::to_string(requested.number) + " no es una suma");
            tap.from = requested;
            return std::nullopt;
        }
        // No es un nodo de este canal: si existe en otro (nodo o envío) es una toma ajena; si no, no existe.
        const bool elsewhere =
            std::any_of(s.channels.begin(), s.channels.end(),
                        [&](const ChannelModel& other)
                        {
                            return ownsNode(other, requested.number) ||
                                   std::any_of(other.sends.begin(), other.sends.end(), [&](const SendModel& send)
                                               { return nodeNumber(send.id) == requested.number; });
                        });
        if (elsewhere)
            return makeError(ErrorCode::RoutingBadEndpoint, "El nodo nd" + std::to_string(requested.number) +
                                                                " no es una suma de " + toString(channel.id));
        return makeError(ErrorCode::NotFoundEndpoint, "No existe el nodo nd" + std::to_string(requested.number));
    }
    }
    return std::nullopt;
}
} // namespace

const char* defaultChannelColor(std::uint32_t channelNumber) noexcept
{
    return kColors[(channelNumber + std::size(kColors) - 1) % std::size(kColors)];
}

void purgePluginRouting(SessionModel& session, PluginId plugin, bool removeSends)
{
    const Endpoint tap{EndpointKind::Plugin, plugin.value};
    for (auto& channel : session.channels)
    {
        // WS-202: se conserva el camino de la señal en serie, pero quitar una rama de una unión no suma un camino seco.
        unlinkPlugin(channel, plugin);
        if (removeSends)
            std::erase_if(channel.sends, [&](const SendModel& send) { return send.toSidechain == plugin; });
        resetSendTaps(channel, tap); // WS-164: la toma vuelve a la clásica; el envío sigue
    }
}

void resetSendTaps(ChannelModel& channel, const Endpoint& tap)
{
    for (auto& send : channel.sends)
        if (send.from == tap)
            send.from.reset();
}

bool normalizeToLinearIfChain(ChannelModel& channel, const SessionModel& session)
{
    if (channel.routing.empty())
        return false;
    const auto strip = toStripDescription(channel, session);
    if (classifyChannel(strip) != ChannelShape::Linear)
        return false;
    channel = applyStrip(channel, toLinearForm(strip));
    return true;
}

void purgeChannelRouting(SessionModel& session, ChannelId channel, const std::vector<int>& heirOut,
                         ChannelId heirOutBus)
{
    for (auto& other : session.channels)
    {
        std::erase_if(other.sends, [&](const SendModel& send) { return send.toBus == channel; });
        std::erase_if(other.routing, [&](const ConnectionModel& c)
                      { return c.from.kind == EndpointKind::OtherIn && c.from.number == channel.value; });
        // WS-164 (D8): quien salía por el bus borrado sale por donde salía el bus: su grupo y, si no tenía salida
        // física, sus salidas físicas. Ningún destino se pierde y no aparece ningún ciclo (era un camino que ya
        // existía).
        if (other.outBus == channel)
        {
            other.outBus = heirOutBus == other.id ? ChannelId{} : heirOutBus;
            if (other.out.empty())
                other.out = heirOut;
        }
    }
}

EditOutcome RoutingEditor::connect(const RoutingConnect& c)
{
    auto* channel = findChannel(s_, c.channelId);
    if (!channel)
        return noChannel(c.channelId);
    if (const auto locked = requireActive(s_, limits_, c.channelId))
        return *locked;
    const auto from = normalize(c.from, c.channelId);
    const auto to = normalize(c.to, c.channelId);
    if (const auto error = checkConnection(s_, *channel, from, to, c.port))
        return failWith(*error);

    ChannelModel candidate = *channel;
    makeFree(candidate, s_);
    const ConnectionModel connection{from, to, c.port};
    if (std::find(candidate.routing.begin(), candidate.routing.end(), connection) != candidate.routing.end())
        return okWith(); // ya existe: nada que cambiar
    candidate.routing.push_back(connection);
    if (createsCycle(s_, limits_, candidate))
        return cycleError();
    *channel = std::move(candidate);
    return okWith();
}

EditOutcome RoutingEditor::disconnect(const RoutingDisconnect& c)
{
    auto* channel = findChannel(s_, c.channelId);
    if (!channel)
        return noChannel(c.channelId);
    if (const auto locked = requireActive(s_, limits_, c.channelId))
        return *locked;
    const ConnectionModel connection{normalize(c.from, c.channelId), normalize(c.to, c.channelId), c.port};

    ChannelModel candidate = *channel;
    makeFree(candidate, s_);
    const auto it = std::find(candidate.routing.begin(), candidate.routing.end(), connection);
    if (it == candidate.routing.end())
        return fail(ErrorCode::NotFoundConnection, "No existe la conexión " + endpointToString(connection.from) +
                                                       " -> " + endpointToString(connection.to) + " en " +
                                                       toString(c.channelId));
    if (candidate.routing.size() == 1)
        return fail(ErrorCode::RoutingBadEndpoint,
                    "No se puede quitar la última conexión de un canal libre (un routing vacío significa forma "
                    "lineal); usa routing.toLinear");
    candidate.routing.erase(it);
    *channel = std::move(candidate);
    return okWith();
}

EditOutcome RoutingEditor::addNode(const RoutingAddNode& c)
{
    auto* channel = findChannel(s_, c.channelId);
    if (!channel)
        return noChannel(c.channelId);
    if (const auto locked = requireActive(s_, limits_, c.channelId))
        return *locked;
    if (c.kind != HostNodeKind::Sum)
        return fail(ErrorCode::ProtocolBadMessage, "En v1 sólo se pueden añadir nodos de suma");
    ChannelModel candidate = *channel;
    makeFree(candidate, s_);
    const auto id = nextHostNode(s_);
    candidate.nodes.push_back({id, c.kind});
    *channel = std::move(candidate);
    return okWith(nlohmann::json{{"nodeId", hostNodeToString(id)}}.dump());
}

EditOutcome RoutingEditor::removeNode(const RoutingRemoveNode& c)
{
    auto* channel = findChannel(s_, c.channelId);
    if (!channel)
        return noChannel(c.channelId);
    if (const auto locked = requireActive(s_, limits_, c.channelId))
        return *locked;
    // WS-217 (D2): quitar un nodo propio es sustituirlo por un cable (como quitar un plugin); los envíos que tomaban de
    // él vuelven a su toma clásica (WS-164). Con dos o más entradas se rechaza: antes hay que quitar las ramas.
    ChannelModel candidate = *channel;
    switch (removeHostNodeBridged(candidate, c.nodeId))
    {
    case NodeRemoval::NotFound:
        return noNode(c.nodeId);
    case NodeRemoval::HasBranches:
        return fail(ErrorCode::RoutingBadEndpoint,
                    "El nodo " + hostNodeToString(c.nodeId) + " recibe varias ramas: quita antes las ramas sobrantes");
    case NodeRemoval::Removed:
        break;
    }
    *channel = std::move(candidate);
    return okWith();
}

std::optional<EditOutcome> RoutingEditor::checkSendTarget(ChannelId toBus, PluginId toSidechain) const
{
    if (toBus.isValid() == toSidechain.isValid())
        return fail(ErrorCode::ProtocolBadMessage, "Un envío necesita exactamente un destino: un bus o una key");
    if (toBus.isValid())
    {
        const auto found = std::find_if(s_.channels.begin(), s_.channels.end(),
                                        [&](const ChannelModel& other) { return other.id == toBus; });
        if (found == s_.channels.end())
            return noChannel(toBus);
        if (found->kind != ChannelKind::Bus)
            return fail(ErrorCode::RoutingBadEndpoint, "El canal " + toString(toBus) + " no es un bus");
        return std::nullopt;
    }
    const auto* plugin = findPlugin(s_, toSidechain);
    if (!plugin)
        return fail(ErrorCode::NotFoundNode, "No existe el nodo " + toString(toSidechain));
    if (plugin->sidechainChannels && *plugin->sidechainChannels == 0)
        return fail(ErrorCode::RoutingNoSidechain,
                    "El plugin " + toString(toSidechain) + " se preparó sin bus de sidechain");
    const bool inChain = std::any_of(s_.channels.begin(), s_.channels.end(),
                                     [&](const ChannelModel& other) { return ownsPlugin(other, toSidechain.value); });
    if (!inChain)
        return fail(ErrorCode::NotFoundEndpoint,
                    "El plugin " + toString(toSidechain) + " no está en la cadena de ningún canal");
    return std::nullopt;
}

EditOutcome RoutingEditor::addSend(const SendAdd& c)
{
    auto* channel = findChannel(s_, c.channelId);
    if (!channel)
        return noChannel(c.channelId);
    if (const auto locked = requireActive(s_, limits_, c.channelId))
        return *locked;
    if (const auto bad = checkSendTarget(c.toBus, c.toSidechain))
        return *bad;
    // WS-161: nivel y mute iniciales; sin ellos, 0 dB y abierto como siempre. WS-188: finito y como mucho +6 dB.
    if (auto bad = validateGainDb(c.gainDb))
        return failWith(std::move(*bad));

    // WS-165: la toma («pre»/«trim» mandan sobre `pre`; una toma intermedia conserva `pre`: sigue o no el fader).
    ResolvedTap tap;
    if (c.from)
        if (auto bad = resolveTap(s_, *channel, *c.from, tap))
            return failWith(std::move(*bad));

    ChannelModel candidate = *channel;
    const auto id = makeNodeId(NodeSpace::Host, s_.nextId.nd);
    candidate.sends.push_back({id, c.toBus, c.toSidechain, tap.pre.value_or(c.pre), c.gainDb.value_or(0.0f),
                               c.mute.value_or(false), tap.from});
    if (createsCycle(s_, limits_, candidate))
        return cycleError();
    ++s_.nextId.nd;
    *channel = std::move(candidate);
    return okWith(nlohmann::json{{"nodeId", hostNodeToString(id)}}.dump());
}

EditOutcome RoutingEditor::removeSend(const SendRemove& c)
{
    auto* channel = findChannel(s_, c.channelId);
    if (!channel)
        return noChannel(c.channelId);
    if (const auto locked = requireActive(s_, limits_, c.channelId))
        return *locked;
    if (!findSend(*channel, c.nodeId))
        return noNode(c.nodeId);
    std::erase_if(channel->sends, [&](const SendModel& send) { return send.id == c.nodeId; });
    return okWith();
}

EditOutcome RoutingEditor::setSend(const SendSet& c)
{
    auto* channel = findChannel(s_, c.channelId);
    if (!channel)
        return noChannel(c.channelId);
    auto* send = findSend(*channel, c.nodeId);
    if (!send)
        return noNode(c.nodeId);
    if (auto bad = validateGainDb(c.gainDb)) // WS-188: no finito o por encima de +6 dB
        return failWith(std::move(*bad));
    // WS-161: el destino nuevo se valida como send.add. WS-165: lo mismo con la toma. Junto con `pre`, el ciclo se
    // comprueba una sola vez, sobre una copia del envío; la sesión sólo cambia si todo es válido.
    const bool newTarget = c.hasTarget();
    if (newTarget || c.from)
        if (const auto locked = requireActive(s_, limits_, c.channelId))
            return *locked;
    if (newTarget)
        if (const auto bad = checkSendTarget(c.toBus, c.toSidechain))
            return *bad;
    SendModel edited = *send;
    if (c.pre)
        edited.pre = *c.pre;
    if (newTarget)
    {
        edited.toBus = c.toBus;
        edited.toSidechain = c.toSidechain;
    }
    if (c.from)
    {
        ResolvedTap tap;
        if (*c.from) // "from": null vuelve a la toma clásica y conserva `pre`
            if (auto bad = resolveTap(s_, *channel, **c.from, tap))
                return failWith(std::move(*bad));
        edited.from = tap.from;
        if (tap.pre)
            edited.pre = *tap.pre;
    }
    if (edited != *send)
    {
        ChannelModel candidate = *channel;
        *findSend(candidate, c.nodeId) = edited;
        if (createsCycle(s_, limits_, candidate))
            return cycleError();
        *send = edited;
    }
    if (c.gainDb)
        send->gainDb = *c.gainDb;
    if (c.mute)
        send->mute = *c.mute;
    // WS-195 (d): una toma nueva (o `null`) sustituye al texto de `from` que se conservaba de una versión posterior.
    if (c.from)
        if (const auto kept = channel->foreign.keys.find(hostNodeToString(c.nodeId));
            kept != channel->foreign.keys.end())
        {
            eraseUnknownKey(kept->second, "from");
            if (kept->second.empty())
                channel->foreign.keys.erase(kept);
        }
    return okWith();
}

EditOutcome RoutingEditor::addBus(const ChannelAddBus& c)
{
    if (const auto limit = checkCanAddChannel(s_, limits_))
        return failWith(makeLimitError(limit->code, limit->used, limit->max, limit->message));
    if (c.width != 1 && c.width != 2)
        return fail(ErrorCode::ProtocolBadMessage, "width debe ser 1 o 2");
    if (std::any_of(c.out.begin(), c.out.end(), [](int physical) { return physical < 1; }))
        return fail(ErrorCode::ProtocolBadMessage, "Las salidas físicas se numeran desde 1");
    if (const auto overlap = checkOutAgainstListen(s_, c.out)) // WS-252 (b)
        return failWith(*overlap);
    // WS-165: `outFrom` («+ Nuevo grupo…») crea un grupo con la salida del canal y lo deja saliendo sólo por él. Se
    // valida todo antes de tocar la sesión.
    ChannelModel* origin = nullptr;
    if (c.outFrom.isValid())
    {
        if (!c.out.empty())
            return fail(ErrorCode::ProtocolBadMessage, "outFrom ya define las salidas del grupo: out debe ir vacío");
        if (c.busRole && *c.busRole != BusRole::Group)
            return fail(ErrorCode::ProtocolBadMessage, "outFrom crea un grupo: busRole debe ser \"group\"");
        if (c.sendFrom)
            return fail(ErrorCode::ProtocolBadMessage, "outFrom y sendFrom no se combinan en una orden");
        origin = findChannel(s_, c.outFrom);
        if (!origin)
            return noChannel(c.outFrom);
        if (const auto locked = requireActive(s_, limits_, c.outFrom))
            return *locked;
    }
    ChannelModel bus;
    bus.id = ChannelId{s_.nextId.ch++};
    bus.name = c.name.empty() ? "Bus " + std::to_string(bus.id.value) : c.name;
    bus.color = defaultChannelColor(bus.id.value);
    bus.kind = ChannelKind::Bus;
    bus.busWidth = c.width;
    bus.out = c.out;
    bus.busRole = c.busRole.value_or(origin ? BusRole::Group : BusRole::Fx);
    if (origin)
    {
        // El grupo recibe lo que tenía el canal: sus salidas físicas y su salida a otro grupo, si la tenía. Ningún
        // destino se pierde y no puede aparecer un ciclo (el grupo es nuevo y sólo lo alimenta este canal).
        bus.out = std::move(origin->out);
        bus.outBus = origin->outBus;
        origin->out.clear();
        origin->outBus = bus.id;
    }
    const auto channelId = toString(bus.id);
    s_.channels.push_back(std::move(bus)); // invalida `origin`: ya no se usa
    return okWith(nlohmann::json{{"channelId", channelId}}.dump());
}

std::optional<EditOutcome> RoutingEditor::validateOutBus(ChannelId channelId, ChannelId target) const
{
    const auto channel = std::find_if(s_.channels.begin(), s_.channels.end(),
                                      [&](const ChannelModel& other) { return other.id == channelId; });
    if (channel == s_.channels.end())
        return noChannel(channelId);
    if (const auto locked = requireActive(s_, limits_, channelId))
        return *locked;
    if (!target.isValid())
        return std::nullopt; // quitar la salida a bus
    const auto bus = std::find_if(s_.channels.begin(), s_.channels.end(),
                                  [&](const ChannelModel& other) { return other.id == target; });
    if (bus == s_.channels.end())
        return noChannel(target);
    if (bus->kind != ChannelKind::Bus)
        return fail(ErrorCode::RoutingBadEndpoint, "El canal " + toString(target) + " no es un bus");
    if (const auto locked = requireActive(s_, limits_, target))
        return *locked;
    if (target == channelId)
        return fail(ErrorCode::RoutingCycle, "Un bus no puede salir por sí mismo");
    ChannelModel candidate = *channel;
    candidate.outBus = target;
    if (createsCycle(s_, limits_, candidate))
        return fail(ErrorCode::RoutingCycle, "La salida a " + toString(target) + " crearía un ciclo en el grafo");
    return std::nullopt;
}

EditOutcome RoutingEditor::toLinear(const RoutingToLinear& c)
{
    auto* channel = findChannel(s_, c.channelId);
    if (!channel)
        return noChannel(c.channelId);
    if (const auto locked = requireActive(s_, limits_, c.channelId))
        return *locked;
    if (channel->routing.empty())
        return okWith(); // ya es lineal
    const auto strip = toStripDescription(*channel, s_);
    if (classifyChannel(strip) != ChannelShape::Linear)
        return fail(ErrorCode::RoutingNotLinear,
                    "El routing de " + toString(c.channelId) + " no es una cadena y no se puede volver a forma lineal");
    *channel = applyStrip(*channel, toLinearForm(strip));
    return okWith();
}
} // namespace backlinedsp
