// Expansión RackLayout -> GraphDescription y proyección Rack <-> Cadena (ADR-0006 §2, §6 y anexo E). Funciones puras.

#include "backlinedsp/graph/Rack.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>

namespace backlinedsp
{
namespace
{
NodeId inputNode(ChannelId channel) noexcept
{
    return makeNodeId(NodeSpace::ChannelInput, channel.value);
}

NodeId preNode(ChannelId channel) noexcept
{
    return makeNodeId(NodeSpace::ChannelPre, channel.value);
}

NodeId trimNode(ChannelId channel) noexcept
{
    return makeNodeId(NodeSpace::ChannelTrim, channel.value);
}

NodeId outputNode(ChannelId channel) noexcept
{
    return makeNodeId(NodeSpace::ChannelOutput, channel.value);
}

NodeId pluginNode(PluginId plugin) noexcept
{
    return makeNodeId(NodeSpace::Plugin, plugin.value);
}

/// Ancho del canal: el del bus, o el número de entradas físicas. Un canal de entrada sin entradas asignadas es estéreo
/// y su entrada es un Sum sin conexiones (silencio).
int channelWidth(const ChannelStrip& strip) noexcept
{
    if (strip.kind == ChannelKind::Bus)
        return strip.busWidth;
    return strip.inputs.empty() ? 2 : static_cast<int>(strip.inputs.size());
}

/// Qué existe en el rack: canales y buses activos y a qué canal pertenece cada plugin.
struct RackIndex
{
    std::set<std::uint32_t> activeBuses;
    std::map<std::uint32_t, std::uint32_t> pluginChannel; ///< plugins en `chain` de un canal activo
    std::set<std::uint32_t> inactivePlugins;              ///< plugins en `chain` de un canal inactivo
};

RackIndex indexRack(const RackLayout& rack)
{
    RackIndex index;
    for (const ChannelStrip& strip : rack.channels)
    {
        if (strip.active)
        {
            if (strip.kind == ChannelKind::Bus)
                index.activeBuses.insert(strip.id.value);
            for (PluginId plugin : strip.chain)
                index.pluginChannel.emplace(plugin.value, strip.id.value);
        }
        else
            for (PluginId plugin : strip.chain)
                index.inactivePlugins.insert(plugin.value);
    }
    return index;
}

/// Destino de un envío si existe y está activo: entrada de un bus o puerto Sidechain de un plugin de un canal activo.
std::optional<Connection> sendTarget(const SendStrip& send, const RackIndex& index)
{
    const bool toBus = send.toBus.isValid();
    const bool toKey = send.toSidechain.isValid();
    if (toBus == toKey)
        return std::nullopt; // ninguno o los dos: envío mal formado, no suena
    if (toBus)
    {
        if (index.activeBuses.count(send.toBus.value) == 0)
            return std::nullopt;
        return Connection{send.id, inputNode(send.toBus), InputPort::Main};
    }
    if (index.pluginChannel.count(send.toSidechain.value) == 0)
        return std::nullopt;
    return Connection{send.id, pluginNode(send.toSidechain), InputPort::Sidechain};
}

/// Plugins que el routing de `strip` nombra sin que estén en ningún `chain`: se describen como Sum de paso.
std::vector<NodeId> passThroughs(const ChannelStrip& strip, const RackIndex& index)
{
    std::vector<NodeId> result;
    auto consider = [&](NodeId id)
    {
        if (nodeSpace(id) != NodeSpace::Plugin)
            return;
        const std::uint32_t plugin = nodeNumber(id);
        if (index.pluginChannel.count(plugin) != 0 || index.inactivePlugins.count(plugin) != 0)
            return;
        if (std::find(result.begin(), result.end(), id) == result.end())
            result.push_back(id);
    };
    for (const Connection& c : strip.routing)
    {
        consider(c.from);
        consider(c.to);
    }
    return result;
}

/// Recorre un routing que ya pasó L1-L3: entrada -> p1 -> ... -> pk -> pre por Main, usando todas las conexiones.
std::optional<std::vector<PluginId>> walkChain(const ChannelStrip& strip)
{
    std::map<std::uint32_t, const Connection*> next;
    for (const Connection& c : strip.routing)
        next.emplace(c.from.value, &c);
    const NodeId pre = preNode(strip.id);
    std::vector<PluginId> sequence;
    NodeId current = inputNode(strip.id);
    std::size_t used = 0;
    while (true)
    {
        const auto it = next.find(current.value);
        if (it == next.end())
            return std::nullopt;
        const Connection& c = *it->second;
        ++used;
        if (c.toPort != InputPort::Main)
            return std::nullopt;
        if (c.to == pre)
            break;
        if (nodeSpace(c.to) != NodeSpace::Plugin || used > strip.routing.size())
            return std::nullopt;
        sequence.push_back(PluginId{nodeNumber(c.to)});
        current = c.to;
    }
    if (used != strip.routing.size() || sequence.size() != strip.chain.size())
        return std::nullopt;
    std::vector<PluginId> walked = sequence;
    std::vector<PluginId> declared = strip.chain;
    std::sort(walked.begin(), walked.end());
    std::sort(declared.begin(), declared.end());
    if (walked != declared || std::adjacent_find(walked.begin(), walked.end()) != walked.end())
        return std::nullopt;
    return sequence;
}

/// WS-164: origen de la conexión hacia el Send de un envío. La toma vale si es un nodo descrito del propio canal
/// anterior a su pre (entrada, plugin, Sum de paso o nodo Host; `tapOwner` = nodo -> canal); si no (sin toma, plugin
/// inactivo o faltante en forma lineal, nodo de otro canal, el pre o el trim), la toma clásica: pre o trim.
NodeId sendSource(const ChannelStrip& strip, const SendStrip& send,
                  const std::unordered_map<std::uint32_t, std::uint32_t>& tapOwner)
{
    if (send.tap.isValid())
        if (const auto it = tapOwner.find(send.tap.value); it != tapOwner.end() && it->second == strip.id.value)
            return send.tap;
    return send.preFader ? preNode(strip.id) : trimNode(strip.id);
}
} // namespace

GraphDescription describeRack(const RackLayout& rack)
{
    const RackIndex index = indexRack(rack);
    GraphDescription desc;
    std::set<std::uint32_t> described;
    std::unordered_map<std::uint32_t, std::uint32_t> tapOwner; // WS-164: nodos que pueden ser toma de un envío
    auto addNode = [&](NodeDesc node)
    {
        described.insert(node.id.value);
        desc.nodes.push_back(std::move(node));
    };
    auto addTapNode = [&](NodeDesc node)
    {
        tapOwner.emplace(node.id.value, node.channel.value);
        addNode(std::move(node));
    };

    // Primera pasada: nodos de cada canal activo (entrada, plugins, pasos, Host, pre, trim, salida y envíos).
    std::vector<std::vector<NodeId>> passThroughByChannel(rack.channels.size());
    for (std::size_t c = 0; c < rack.channels.size(); ++c)
    {
        const ChannelStrip& strip = rack.channels[c];
        if (!strip.active)
            continue;
        const int width = channelWidth(strip);
        const ChannelId ch = strip.id;
        if (strip.kind == ChannelKind::Input && !strip.inputs.empty())
            addTapNode({inputNode(ch), NodeKind::PhysicalInput, 0, strip.inputs, width, ch});
        else
            addTapNode({inputNode(ch), NodeKind::Sum, 0, {}, width, ch});
        for (PluginId plugin : strip.chain)
            addTapNode({pluginNode(plugin), NodeKind::Plugin, plugin.value, {}, width, ch});
        if (!strip.routing.empty())
        {
            passThroughByChannel[c] = passThroughs(strip, index);
            for (NodeId id : passThroughByChannel[c])
                addTapNode({id, NodeKind::Sum, 0, {}, width, ch});
            for (NodeDesc node : strip.nodes)
            {
                node.channel = ch;
                node.numChannels = width;
                addTapNode(std::move(node));
            }
        }
        // El pre y el trim no son tomas: son la toma clásica, que elige `preFader`.
        addNode({preNode(ch), NodeKind::Sum, 0, {}, width, ch});
        addNode({trimNode(ch), NodeKind::ChannelTrim, ch.value, {}, width, ch});
        addNode({outputNode(ch), NodeKind::PhysicalOutput, 0, strip.outputs, width, ch});
        for (const SendStrip& send : strip.sends)
            if (sendTarget(send, index))
                addNode({send.id, NodeKind::Send, 0, {}, width, ch});
    }

    // Segunda pasada: conexiones. Las que tocan un nodo no descrito (canal inactivo o entidad borrada) se omiten, igual
    // que las keys hacia un plugin que es Sum de paso (el puerto queda en silencio).
    for (std::size_t c = 0; c < rack.channels.size(); ++c)
    {
        const ChannelStrip& strip = rack.channels[c];
        if (!strip.active)
            continue;
        const ChannelId ch = strip.id;
        if (strip.routing.empty())
        {
            NodeId previous = inputNode(ch);
            for (PluginId plugin : strip.chain)
            {
                desc.connections.push_back({previous, pluginNode(plugin), InputPort::Main});
                previous = pluginNode(plugin);
            }
            desc.connections.push_back({previous, preNode(ch), InputPort::Main});
        }
        else
        {
            const auto& passes = passThroughByChannel[c];
            for (const Connection& connection : strip.routing)
            {
                if (described.count(connection.from.value) == 0 || described.count(connection.to.value) == 0)
                    continue;
                if (connection.toPort == InputPort::Sidechain &&
                    std::find(passes.begin(), passes.end(), connection.to) != passes.end())
                    continue;
                desc.connections.push_back(connection);
            }
        }
        desc.connections.push_back({preNode(ch), trimNode(ch), InputPort::Main});
        desc.connections.push_back({trimNode(ch), outputNode(ch), InputPort::Main});
        // WS-164: salida a bus. La entrada del bus ya es un Sum; el ancho se adapta en la conexión (ADR-0006 §3).
        if (strip.outBus.isValid() && index.activeBuses.count(strip.outBus.value) != 0)
            desc.connections.push_back({trimNode(ch), inputNode(strip.outBus), InputPort::Main});
        for (const SendStrip& send : strip.sends)
            if (const auto target = sendTarget(send, index))
            {
                desc.connections.push_back({sendSource(strip, send, tapOwner), send.id, InputPort::Main});
                desc.connections.push_back(*target);
            }
    }
    return desc;
}

bool hasCycle(const GraphDescription& graph)
{
    std::unordered_map<std::uint32_t, int> inDegree;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> next;
    for (const auto& node : graph.nodes)
        inDegree.emplace(node.id.value, 0);
    for (const auto& c : graph.connections)
    {
        if (inDegree.count(c.from.value) == 0 || inDegree.count(c.to.value) == 0)
            continue;
        next[c.from.value].push_back(c.to.value);
        ++inDegree[c.to.value];
    }
    std::vector<std::uint32_t> ready;
    for (const auto& [id, degree] : inDegree)
        if (degree == 0)
            ready.push_back(id);
    std::size_t visited = 0;
    while (!ready.empty())
    {
        const auto id = ready.back();
        ready.pop_back();
        ++visited;
        for (const auto target : next[id])
            if (--inDegree[target] == 0)
                ready.push_back(target);
    }
    return visited != inDegree.size();
}

ChannelShape classifyChannel(const ChannelStrip& strip)
{
    if (strip.routing.empty())
        return ChannelShape::Linear; // L0
    if (!strip.nodes.empty())
        return ChannelShape::HostNodes; // L1
    for (const Connection& c : strip.routing)
        if (c.toPort == InputPort::Sidechain)
            return ChannelShape::SidechainRouting; // L2
    std::map<std::uint32_t, int> fanOut;
    std::map<std::pair<std::uint32_t, InputPort>, int> fanIn;
    for (const Connection& c : strip.routing)
        if (++fanOut[c.from.value] > 1 || ++fanIn[{c.to.value, c.toPort}] > 1)
            return ChannelShape::Parallel;                                    // L3
    return walkChain(strip) ? ChannelShape::Linear : ChannelShape::NotAChain; // L4
}

ChannelStrip toLinearForm(const ChannelStrip& strip)
{
    if (strip.routing.empty() || classifyChannel(strip) != ChannelShape::Linear)
        return strip;
    ChannelStrip linear = strip;
    linear.chain = *walkChain(strip);
    linear.routing.clear();
    linear.nodes.clear();
    return linear;
}

ChannelStrip toFreeForm(const ChannelStrip& strip)
{
    if (!strip.routing.empty())
        return strip;
    ChannelStrip freeForm = strip;
    NodeId previous = inputNode(strip.id);
    for (PluginId plugin : strip.chain)
    {
        freeForm.routing.push_back({previous, pluginNode(plugin), InputPort::Main});
        previous = pluginNode(plugin);
    }
    freeForm.routing.push_back({previous, preNode(strip.id), InputPort::Main});
    return freeForm;
}
} // namespace backlinedsp
