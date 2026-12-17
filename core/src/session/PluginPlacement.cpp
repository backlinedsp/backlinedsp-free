// Colocación y retirada de plugins en el routing de un canal (WS-202): ver PluginPlacement.h.

#include "backlinedsp/session/PluginPlacement.h"

#include "backlinedsp/session/StripBridge.h"
#include "protocol/EngineTexts.h"

#include <algorithm>
#include <string>
#include <vector>

namespace backlinedsp
{
namespace
{
using Connections = std::vector<ConnectionModel>;

/// WS-334: el error con el texto y los `args` de una forma de EngineTexts.
PlacementResult failed(ErrorCode code, const engine_texts::EngineText& text)
{
    PlacementResult result;
    result.error = ErrorInfo{code, text.message, {}};
    result.error->args = text.args;
    return result;
}

bool ownsPlugin(const ChannelModel& channel, PluginId id)
{
    return std::find(channel.chain.begin(), channel.chain.end(), id) != channel.chain.end();
}

bool existsPlugin(const SessionModel& session, PluginId id)
{
    return std::any_of(session.plugins.begin(), session.plugins.end(),
                       [&](const PluginModel& p) { return p.id == id; });
}

const HostNodeModel* findNode(const ChannelModel& channel, std::uint32_t number)
{
    const auto it = std::find_if(channel.nodes.begin(), channel.nodes.end(),
                                 [&](const HostNodeModel& n) { return nodeNumber(n.id) == number; });
    return it == channel.nodes.end() ? nullptr : &*it;
}

/// ¿El extremo suma sus entradas? El pre del canal y los nodos Sum.
bool isJoin(const ChannelModel& channel, const Endpoint& endpoint)
{
    if (endpoint.kind == EndpointKind::Pre)
        return true;
    if (endpoint.kind != EndpointKind::Node)
        return false;
    const auto* node = findNode(channel, endpoint.number);
    return node != nullptr && node->kind == HostNodeKind::Sum;
}

void addUnique(Connections& routing, const ConnectionModel& connection)
{
    if (std::find(routing.begin(), routing.end(), connection) == routing.end())
        routing.push_back(connection);
}

/// Entradas por el puerto principal de `to`.
Connections mainInputs(const Connections& routing, const Endpoint& to)
{
    Connections inputs;
    for (const auto& c : routing)
        if (c.to == to && c.port == InputPort::Main)
            inputs.push_back(c);
    return inputs;
}

/// Salidas de `from` hacia el puerto principal de otro extremo.
Connections mainOutputs(const Connections& routing, const Endpoint& from)
{
    Connections outputs;
    for (const auto& c : routing)
        if (c.from == from && c.port == InputPort::Main)
            outputs.push_back(c);
    return outputs;
}

void eraseConnections(Connections& routing, const Connections& doomed)
{
    std::erase_if(routing,
                  [&](const ConnectionModel& c) { return std::find(doomed.begin(), doomed.end(), c) != doomed.end(); });
}

/// Comprueba el ancla de `after` / `parallelWith`; nullopt = válida. `anchor` ya viene normalizado.
std::optional<PlacementResult> checkAnchor(const SessionModel& session, const ChannelModel& channel, PluginId plugin,
                                           const PluginPlace& place, const Endpoint& anchor)
{
    switch (anchor.kind)
    {
    case EndpointKind::In:
        if (place.kind == PluginPlace::Kind::ParallelWith)
            return failed(ErrorCode::RoutingBadEndpoint, engine_texts::badEndpointParallelNoInput());
        return std::nullopt;
    case EndpointKind::Pre:
    case EndpointKind::Trim:
        return failed(ErrorCode::RoutingBadEndpoint, engine_texts::badEndpointAnchorPreTrim());
    case EndpointKind::OtherIn:
        return failed(ErrorCode::RoutingBadEndpoint, engine_texts::badEndpointAnchorOtherChannel());
    case EndpointKind::Plugin:
    {
        const PluginId id{anchor.number};
        if (!existsPlugin(session, id))
            return failed(ErrorCode::NotFoundNode, engine_texts::notFoundNode(toString(id)));
        if (id == plugin || !ownsPlugin(channel, id))
            return failed(ErrorCode::RoutingBadEndpoint,
                          engine_texts::badEndpointNotInChain(toString(id), toString(channel.id)));
        return std::nullopt;
    }
    case EndpointKind::Node:
        if (place.kind == PluginPlace::Kind::ParallelWith)
            return failed(ErrorCode::RoutingBadEndpoint, engine_texts::badEndpointParallelNeedsPlugin());
        if (findNode(channel, anchor.number) == nullptr)
            return failed(ErrorCode::NotFoundNode, engine_texts::notFoundNodeInChannel(
                                                       "nd" + std::to_string(anchor.number), toString(channel.id)));
        return std::nullopt;
    }
    return std::nullopt;
}

/// Forma libre del canal sin `plugin` en su cadena de proceso (se vuelve a añadir al final de `chain`).
void makeFreeWithout(ChannelModel& channel, const SessionModel& session, PluginId plugin)
{
    if (!channel.routing.empty())
        return;
    const auto at = std::find(channel.chain.begin(), channel.chain.end(), plugin);
    const auto index = at - channel.chain.begin();
    if (at != channel.chain.end())
        channel.chain.erase(at);
    channel = applyStrip(channel, toFreeForm(toStripDescription(channel, session)));
    const auto size = static_cast<std::ptrdiff_t>(channel.chain.size());
    channel.chain.insert(channel.chain.begin() + std::min(index, size), plugin);
}

/// ¿La unión `join` recibe ya, por una entrada principal del grafo `routing`, la señal de `source` o algo derivado de
/// ella? Recorrido con conjunto de vistos (sin recursión).
bool joinAlreadyCarries(const Connections& routing, const Endpoint& join, const Endpoint& source)
{
    std::vector<Endpoint> reached{source};
    for (std::size_t i = 0; i < reached.size(); ++i)
        for (const auto& c : routing)
            if (c.from == reached[i] && std::find(reached.begin(), reached.end(), c.to) == reached.end())
                reached.push_back(c.to);
    return std::any_of(routing.begin(), routing.end(),
                       [&](const ConnectionModel& c)
                       {
                           return c.to == join && c.port == InputPort::Main &&
                                  std::find(reached.begin(), reached.end(), c.from) != reached.end();
                       });
}

/// Una unión (Sum) con una sola entrada y nada de key saliendo de ella sobra: su entrada pasa a sus destinos. WS-164:
/// tampoco se deshace si un envío del canal toma de ella (`from`): el técnico eligió ese punto.
void collapseJoin(ChannelModel& channel, const Endpoint& join)
{
    if (join.kind != EndpointKind::Node || !isJoin(channel, join))
        return;
    if (std::any_of(channel.sends.begin(), channel.sends.end(),
                    [&](const SendModel& send) { return send.from == join; }))
        return;
    const auto inputs = mainInputs(channel.routing, join);
    Connections outputs;
    for (const auto& c : channel.routing)
        if (c.from == join)
            outputs.push_back(c);
    const bool takenByKey = std::any_of(outputs.begin(), outputs.end(),
                                        [](const ConnectionModel& c) { return c.port == InputPort::Sidechain; });
    if (inputs.empty() && !takenByKey) // sin entradas sólo emite silencio: se deshace con sus cables
    {
        std::erase_if(channel.routing, [&](const ConnectionModel& c) { return c.from == join || c.to == join; });
        std::erase_if(channel.nodes, [&](const HostNodeModel& n) { return nodeNumber(n.id) == join.number; });
        return;
    }
    if (inputs.size() != 1 || outputs.empty() || takenByKey)
        return;
    const Endpoint source = inputs.front().from;
    std::erase_if(channel.routing, [&](const ConnectionModel& c) { return c.from == join || c.to == join; });
    for (const auto& out : outputs)
        addUnique(channel.routing, {source, out.to, out.port});
    std::erase_if(channel.nodes, [&](const HostNodeModel& n) { return nodeNumber(n.id) == join.number; });
}
} // namespace

PlacementResult placePlugin(SessionModel& session, ChannelModel& channel, PluginId plugin, const PluginPlace& place)
{
    const Endpoint self{EndpointKind::Plugin, plugin.value};
    Endpoint anchor = place.anchor;
    if (anchor.kind == EndpointKind::OtherIn && anchor.number == channel.id.value)
        anchor = {EndpointKind::In, 0};
    if (place.kind != PluginPlace::Kind::BeforeFader)
        if (auto bad = checkAnchor(session, channel, plugin, place, anchor))
            return *bad;

    ChannelModel work = channel;
    std::uint32_t nextNode = session.nextId.nd;
    PlacementResult result;

    if (work.routing.empty()) // forma lineal
    {
        if (place.kind == PluginPlace::Kind::BeforeFader)
            return result;
        if (place.kind == PluginPlace::Kind::After)
        {
            std::erase(work.chain, plugin);
            std::size_t position = 0;
            if (anchor.kind == EndpointKind::Plugin)
            {
                const auto at = std::find(work.chain.begin(), work.chain.end(), PluginId{anchor.number});
                position = static_cast<std::size_t>(at - work.chain.begin()) + 1;
            }
            work.chain.insert(work.chain.begin() + static_cast<std::ptrdiff_t>(position), plugin);
            channel = std::move(work);
            return result;
        }
        makeFreeWithout(work, session, plugin);
    }

    auto& routing = work.routing;
    const Endpoint pre{EndpointKind::Pre, 0};
    switch (place.kind)
    {
    case PluginPlace::Kind::BeforeFader:
    {
        const auto inputs = mainInputs(routing, pre);
        // Si nada llega al pre, el plugin queda igualmente conectado a él (sin entrada hasta que el usuario se la dé).
        eraseConnections(routing, inputs);
        for (const auto& in : inputs)
            addUnique(routing, {in.from, self, InputPort::Main});
        addUnique(routing, {self, pre, InputPort::Main});
        break;
    }
    case PluginPlace::Kind::After:
    {
        const auto outputs = mainOutputs(routing, anchor);
        eraseConnections(routing, outputs);
        addUnique(routing, {anchor, self, InputPort::Main});
        for (const auto& out : outputs)
            addUnique(routing, {self, out.to, InputPort::Main});
        if (outputs.empty()) // el ancla no salía a ninguna parte: el plugin nuevo va al pre, nunca queda suelto
            addUnique(routing, {self, pre, InputPort::Main});
        break;
    }
    case PluginPlace::Kind::ParallelWith:
    {
        const auto inputs = mainInputs(routing, anchor);
        const auto outputs = mainOutputs(routing, anchor);
        if (inputs.empty() || outputs.empty())
            return failed(ErrorCode::RoutingBadEndpoint,
                          engine_texts::badEndpointParallelNoPorts(toString(PluginId{anchor.number})));
        for (const auto& in : inputs)
            addUnique(routing, {in.from, self, InputPort::Main});
        if (outputs.size() == 1 && isJoin(work, outputs.front().to))
        {
            addUnique(routing, {self, outputs.front().to, InputPort::Main});
            result.join = outputs.front().to;
        }
        else
        {
            const auto id = makeNodeId(NodeSpace::Host, nextNode++);
            work.nodes.push_back({id, HostNodeKind::Sum});
            const Endpoint join{EndpointKind::Node, nodeNumber(id)};
            eraseConnections(routing, outputs);
            addUnique(routing, {anchor, join, InputPort::Main});
            addUnique(routing, {self, join, InputPort::Main});
            for (const auto& out : outputs)
                addUnique(routing, {join, out.to, InputPort::Main});
            result.join = join;
        }
        break;
    }
    }

    session.nextId.nd = nextNode;
    channel = std::move(work);
    return result;
}

void unlinkPlugin(ChannelModel& channel, PluginId plugin)
{
    if (channel.routing.empty())
        return;
    const Endpoint self{EndpointKind::Plugin, plugin.value};
    auto& routing = channel.routing;

    std::vector<Endpoint> sources;
    for (const auto& c : routing)
        if (c.to == self && c.port == InputPort::Main && c.from != self)
            sources.push_back(c.from);
    Connections outputs;
    for (const auto& c : routing)
        if (c.from == self && c.to != self)
            outputs.push_back(c);
    std::erase_if(routing, [&](const ConnectionModel& c) { return c.from == self || c.to == self; });

    const Connections remaining = routing; // grafo sin el plugin: los caminos no pasan por él

    std::vector<Endpoint> touchedJoins;
    for (const auto& out : outputs)
    {
        // Quitar el plugin es sustituirlo por un cable, salvo que eso sume la misma señal dos veces: si el destino es
        // una unión que ya recibe por otra entrada algo derivado de la fuente (una rama hermana), el puente sobra.
        const bool isMerge = out.port == InputPort::Main && isJoin(channel, out.to);
        for (const auto& source : sources)
        {
            if (source == out.to)
                continue;
            if (isMerge && joinAlreadyCarries(remaining, out.to, source))
                continue;
            addUnique(routing, {source, out.to, out.port});
        }
        touchedJoins.push_back(out.to);
    }
    for (const auto& join : touchedJoins)
        collapseJoin(channel, join);
}

NodeRemoval removeHostNodeBridged(ChannelModel& channel, NodeId node)
{
    const auto at =
        std::find_if(channel.nodes.begin(), channel.nodes.end(), [&](const HostNodeModel& n) { return n.id == node; });
    if (at == channel.nodes.end())
        return NodeRemoval::NotFound;
    const Endpoint self{EndpointKind::Node, nodeNumber(node)};
    auto& routing = channel.routing;

    std::vector<Endpoint> sources;
    for (const auto& c : routing)
        if (c.to == self)
            sources.push_back(c.from);
    if (sources.size() > 1)
        return NodeRemoval::HasBranches; // quitarla cortaría o sumaría ramas: antes hay que quitar las ramas
    Connections outputs;
    for (const auto& c : routing)
        if (c.from == self && c.to != self)
            outputs.push_back(c);

    channel.nodes.erase(at);
    std::erase_if(routing, [&](const ConnectionModel& c) { return c.from == self || c.to == self; });
    // WS-164: un envío que tomaba de este nodo vuelve a su toma clásica; el envío sigue.
    for (auto& send : channel.sends)
        if (send.from == self)
            send.from.reset();

    const Connections remaining = routing;
    std::vector<Endpoint> touchedJoins;
    for (const auto& out : outputs)
    {
        const bool isMerge = out.port == InputPort::Main && isJoin(channel, out.to);
        for (const auto& source : sources)
        {
            if (source == out.to)
                continue;
            if (isMerge && joinAlreadyCarries(remaining, out.to, source))
                continue;
            addUnique(routing, {source, out.to, out.port});
        }
        touchedJoins.push_back(out.to);
    }
    for (const auto& join : touchedJoins)
        collapseJoin(channel, join);
    return NodeRemoval::Removed;
}
} // namespace backlinedsp
