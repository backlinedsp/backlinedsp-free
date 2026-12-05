#include "graph/GraphCompiler.h"

#include "graph/HostControls.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <queue>
#include <span>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace backlinedsp
{
CompiledGraph::~CompiledGraph()
{
    if (destroyCounter != nullptr)
        ++*destroyCounter;
}

namespace graph_detail
{
namespace
{
/// Índice "ninguno" (nodo inexistente, paso fuera del plan).
constexpr std::uint32_t kNone = 0xFFFF'FFFFu;

/// Adyacencia compacta (CSR): las conexiones de cada nodo en un único vector, en el orden de la descripción. Evita una
/// asignación por nodo: el compilador corre en cada cambio de routing (anexo F: < 2 ms con 1320 nodos).
class Adjacency
{
public:
    Adjacency(std::uint32_t nodeCount, const std::vector<std::uint32_t>& endpointOf) : begin_(nodeCount + 1, 0)
    {
        for (std::uint32_t node : endpointOf)
            ++begin_[node + 1];
        for (std::uint32_t i = 0; i < nodeCount; ++i)
            begin_[i + 1] += begin_[i];
        items_.resize(endpointOf.size());
        std::vector<std::uint32_t> cursor(begin_.begin(), begin_.end() - 1);
        for (std::uint32_t k = 0; k < endpointOf.size(); ++k)
            items_[cursor[endpointOf[k]]++] = k;
    }

    [[nodiscard]] std::span<const std::uint32_t> operator[](std::uint32_t node) const noexcept
    {
        return {items_.data() + begin_[node], begin_[node + 1] - begin_[node]};
    }

private:
    std::vector<std::uint32_t> begin_;
    std::vector<std::uint32_t> items_;
};

/// Mezcla de 64 bits (splitmix64): huellas deterministas, sin depender de punteros ni del orden de los hash maps.
constexpr std::uint64_t mix64(std::uint64_t x) noexcept
{
    x += 0x9E37'79B9'7F4A'7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58'476D'1CE4'E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D0'49BB'1331'11EBull;
    return x ^ (x >> 31);
}

class Hasher
{
public:
    Hasher& add(std::uint64_t value) noexcept
    {
        state_ = mix64(state_ ^ value);
        return *this;
    }

    [[nodiscard]] std::uint64_t value() const noexcept
    {
        return state_;
    }

private:
    std::uint64_t state_ = 0x6A09'E667'F3BC'C909ull;
};

bool isValidSpace(NodeId id) noexcept
{
    const auto space = static_cast<std::uint8_t>(nodeSpace(id));
    return space >= static_cast<std::uint8_t>(NodeSpace::Host) &&
           space <= static_cast<std::uint8_t>(NodeSpace::Listen); // WS-252: tomas hacia la escucha
}

// --- WS-252 (bus de escucha) ---
/// ¿El nodo es del bus de escucha (entrada, pre, trim o salida del canal kListenChannelId) o una toma hacia él? El
/// compilador lo trata aparte para que la PA no cambie: R1 (fuera de la alineación de salidas y del informe por canal),
/// R2 (sus Send no suben su retardo a una línea de toma) y R3 (el recorrido del pánico no empieza en su salida).
bool isListenNode(const NodeDesc& node) noexcept
{
    return nodeSpace(node.id) == NodeSpace::Listen || node.channel == kListenChannelId;
}
// --- fin WS-252 ---

bool isValidKind(NodeKind kind) noexcept
{
    return static_cast<std::uint8_t>(kind) <= static_cast<std::uint8_t>(NodeKind::Send);
}

CompileOutcome failure(CommitError error, std::string detail)
{
    CompileOutcome outcome;
    outcome.error = error;
    outcome.detail = std::move(detail);
    return outcome;
}

std::string describeConnection(const Connection& c)
{
    return formatNodeId(c.from) + " -> " + formatNodeId(c.to) +
           (c.toPort == InputPort::Sidechain ? " (sidechain)" : "");
}

int clampToInt(std::int64_t value) noexcept
{
    return static_cast<int>(std::clamp<std::int64_t>(value, 0, std::int64_t{1} << 30));
}

/// Unión-búsqueda mínima para los grupos de salidas que comparten canal físico.
class DisjointSets
{
public:
    explicit DisjointSets(std::size_t count) : parent_(count)
    {
        for (std::size_t i = 0; i < count; ++i)
            parent_[i] = i;
    }

    std::size_t find(std::size_t x)
    {
        while (parent_[x] != x)
        {
            parent_[x] = parent_[parent_[x]];
            x = parent_[x];
        }
        return x;
    }

    void unite(std::size_t a, std::size_t b)
    {
        a = find(a);
        b = find(b);
        if (a != b)
            parent_[std::max(a, b)] = std::min(a, b); // el representante es el de menor índice: grupos estables
    }

private:
    std::vector<std::size_t> parent_;
};

struct Interval
{
    std::uint32_t start = 0;
    std::uint32_t end = 0;
    std::uint32_t step = 0;
    bool sidechain = false;
};
} // namespace

std::string formatNodeId(NodeId id)
{
    const std::string number = std::to_string(nodeNumber(id));
    switch (nodeSpace(id))
    {
    case NodeSpace::Host:
        return "nd" + number;
    case NodeSpace::Plugin:
        return "pl" + number;
    case NodeSpace::ChannelInput:
        return "ch" + number + ".in";
    case NodeSpace::ChannelPre:
        return "ch" + number + ".pre";
    case NodeSpace::ChannelTrim:
        return "ch" + number + ".trim";
    case NodeSpace::ChannelOutput:
        return "ch" + number + ".out";
    case NodeSpace::Listen: // WS-252
        return "ls" + number;
    case NodeSpace::Invalid:
        break;
    }
    return "node:" + std::to_string(id.value);
}

CompileOutcome compileGraph(const CompileRequest& request, DelayLineProvider& lines)
{
    static const GraphDescription kEmpty;
    const GraphDescription& desc = request.description != nullptr ? *request.description : kEmpty;
    const auto nodeCount = static_cast<std::uint32_t>(desc.nodes.size());
    const auto connectionCount = static_cast<std::uint32_t>(desc.connections.size());
    const int maxBlock = std::max(request.maxBlockSize, 1);

    CompileOutcome outcome;

    // --- 1. Nodos ---------------------------------------------------------------------------------------------------
    // Búsquedas por id en vectores ordenados (sin una asignación por elemento).
    std::vector<std::pair<std::uint32_t, const PluginSlot*>> slotById;
    slotById.reserve(request.plugins.size());
    for (const auto& slot : request.plugins)
        slotById.emplace_back(slot.id.value, &slot);
    std::stable_sort(slotById.begin(), slotById.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<char> slotUsed(slotById.size(), 0);

    std::vector<std::pair<std::uint32_t, std::uint32_t>> idIndex; // (NodeId, índice en la descripción)
    idIndex.reserve(nodeCount);
    for (std::uint32_t i = 0; i < nodeCount; ++i)
    {
        const NodeDesc& node = desc.nodes[i];
        if (!isValidSpace(node.id))
            return failure(CommitError::InvalidNode, "nodo con NodeSpace inválido: " + formatNodeId(node.id));
        if (!isValidKind(node.kind))
            return failure(CommitError::InvalidNode, "tipo de nodo desconocido en " + formatNodeId(node.id));
        if (node.numChannels < 1 || node.numChannels > kLanesPerBuffer)
            return failure(CommitError::InvalidNode, "ancho fuera de 1..2 en " + formatNodeId(node.id));
        idIndex.emplace_back(node.id.value, i);
    }
    std::sort(idIndex.begin(), idIndex.end());
    for (std::size_t j = 1; j < idIndex.size(); ++j)
        if (idIndex[j].first == idIndex[j - 1].first)
            return failure(CommitError::InvalidNode, "id repetido: " + formatNodeId(NodeId{idIndex[j].first}));
    auto indexOf = [&idIndex](NodeId id) noexcept
    {
        const auto it =
            std::lower_bound(idIndex.begin(), idIndex.end(), std::pair<std::uint32_t, std::uint32_t>{id.value, 0u});
        return (it != idIndex.end() && it->first == id.value) ? it->second : kNone;
    };

    std::vector<const PluginSlot*> nodeSlot(nodeCount, nullptr);
    for (std::uint32_t i = 0; i < nodeCount; ++i)
    {
        const NodeDesc& node = desc.nodes[i];
        switch (node.kind)
        {
        case NodeKind::PhysicalInput:
        case NodeKind::PhysicalOutput:
        {
            const bool isInput = node.kind == NodeKind::PhysicalInput;
            if (isInput && !node.physicalChannels.empty() &&
                static_cast<int>(node.physicalChannels.size()) != node.numChannels)
                return failure(CommitError::InvalidNode,
                               "PhysicalInput con canales físicos distintos de su ancho: " + formatNodeId(node.id));
            const int available = isInput ? request.numPhysicalInputs : request.numPhysicalOutputs;
            for (int channel : node.physicalChannels)
            {
                if (channel < 1)
                    return failure(CommitError::InvalidChannel,
                                   "canal físico " + std::to_string(channel) + " en " + formatNodeId(node.id));
                if (available >= 0 && channel > available)
                    outcome.warnings.push_back({GraphWarningKind::MissingPhysicalChannel, node.id, channel});
            }
            break;
        }
        case NodeKind::ChannelTrim:
            if (node.owner == 0)
                return failure(CommitError::InvalidNode, "ChannelTrim sin canal: " + formatNodeId(node.id));
            break;
        case NodeKind::Plugin:
        {
            if (node.owner == 0)
                return failure(CommitError::InvalidNode, "nodo Plugin sin instancia: " + formatNodeId(node.id));
            const auto found = std::lower_bound(slotById.begin(), slotById.end(), node.owner,
                                                [](const auto& entry, std::uint32_t id) { return entry.first < id; });
            if (found == slotById.end() || found->first != node.owner || found->second->instance == nullptr)
                return failure(CommitError::UnknownPlugin,
                               "plugin no adoptado: pl" + std::to_string(node.owner) + " en " + formatNodeId(node.id));
            char& used = slotUsed[static_cast<std::size_t>(found - slotById.begin())];
            if (used != 0)
                return failure(CommitError::PluginReused, "pl" + std::to_string(node.owner) +
                                                              " aparece en dos nodos (" + formatNodeId(node.id) + ")");
            used = 1;
            const PluginSlot& slot = *found->second;
            if (node.numChannels != slot.numChannels)
                return failure(CommitError::LayoutMismatch,
                               formatNodeId(node.id) + " tiene ancho " + std::to_string(node.numChannels) +
                                   " y su plugin se preparó con " + std::to_string(slot.numChannels));
            if (slot.sidechainChannels < 0 || slot.sidechainChannels > kLanesPerBuffer)
                return failure(CommitError::LayoutMismatch, formatNodeId(node.id) + ": sidechain de " +
                                                                std::to_string(slot.sidechainChannels) +
                                                                " canales no soportado en v1");
            nodeSlot[i] = &slot;
            break;
        }
        case NodeKind::Sum:
        case NodeKind::Send:
            break;
        }
    }

    // --- 1b. Conexiones ---------------------------------------------------------------------------------------------
    std::vector<std::uint32_t> edgeFrom(connectionCount);
    std::vector<std::uint32_t> edgeTo(connectionCount);
    std::vector<std::pair<std::uint64_t, std::uint32_t>> edgeKeys; // (origen, destino, puerto) -> conexión
    edgeKeys.reserve(connectionCount);
    for (std::uint32_t k = 0; k < connectionCount; ++k)
    {
        const Connection& c = desc.connections[k];
        const std::uint32_t from = indexOf(c.from);
        const std::uint32_t to = indexOf(c.to);
        if (from == kNone || to == kNone)
            return failure(CommitError::InvalidConnection, "extremo inexistente: " + describeConnection(c));
        const NodeDesc& src = desc.nodes[from];
        const NodeDesc& dst = desc.nodes[to];
        if (src.kind == NodeKind::PhysicalOutput)
            return failure(CommitError::InvalidConnection,
                           "una PhysicalOutput no tiene salida: " + describeConnection(c));
        if (dst.kind == NodeKind::PhysicalInput)
            return failure(CommitError::InvalidConnection,
                           "una PhysicalInput no tiene entradas: " + describeConnection(c));
        if (c.toPort != InputPort::Main && c.toPort != InputPort::Sidechain)
            return failure(CommitError::InvalidConnection, "puerto desconocido: " + describeConnection(c));
        if (c.toPort == InputPort::Sidechain && (dst.kind != NodeKind::Plugin || nodeSlot[to]->sidechainChannels == 0))
            return failure(CommitError::InvalidConnection,
                           "el destino no tiene puerto Sidechain: " + describeConnection(c));
        // Anchos: los nodos y los buses de sidechain ya están en 1..2, y 1 -> 2 / 2 -> 1 siempre se adaptan.
        edgeFrom[k] = from;
        edgeTo[k] = to;
        const std::uint64_t key =
            (std::uint64_t{from} << 33) | (std::uint64_t{to} << 1) | (c.toPort == InputPort::Sidechain ? 1u : 0u);
        edgeKeys.emplace_back(key, k);
    }
    std::sort(edgeKeys.begin(), edgeKeys.end());
    for (std::size_t j = 1; j < edgeKeys.size(); ++j)
        if (edgeKeys[j].first == edgeKeys[j - 1].first)
            return failure(CommitError::InvalidConnection,
                           "conexión repetida: " + describeConnection(desc.connections[edgeKeys[j].second]));

    // --- 2. Orden topológico: Kahn con desempate (índice del canal en la descripción, NodeId) ----------------------
    std::vector<std::uint32_t> channelRank(nodeCount);
    {
        std::unordered_map<std::uint32_t, std::uint32_t> rankOf;
        for (std::uint32_t i = 0; i < nodeCount; ++i)
        {
            const auto [it, inserted] =
                rankOf.emplace(desc.nodes[i].channel.value, static_cast<std::uint32_t>(rankOf.size()));
            (void)inserted;
            channelRank[i] = it->second;
        }
    }
    const Adjacency successors(nodeCount, edgeFrom);
    const Adjacency predecessors(nodeCount, edgeTo);
    std::vector<std::uint32_t> inDegree(nodeCount, 0);
    for (std::uint32_t i = 0; i < nodeCount; ++i)
        inDegree[i] = static_cast<std::uint32_t>(predecessors[i].size());
    using ReadyKey = std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>; // rango de canal, NodeId, índice
    std::priority_queue<ReadyKey, std::vector<ReadyKey>, std::greater<ReadyKey>> ready;
    for (std::uint32_t i = 0; i < nodeCount; ++i)
        if (inDegree[i] == 0)
            ready.emplace(channelRank[i], desc.nodes[i].id.value, i);
    std::vector<std::uint32_t> order;
    order.reserve(nodeCount);
    while (!ready.empty())
    {
        const std::uint32_t i = std::get<2>(ready.top());
        ready.pop();
        order.push_back(i);
        for (std::uint32_t k : successors[i])
            if (--inDegree[edgeTo[k]] == 0)
                ready.emplace(channelRank[edgeTo[k]], desc.nodes[edgeTo[k]].id.value, edgeTo[k]);
    }
    if (order.size() != nodeCount)
    {
        // Nodos implicados: los no ordenados menos los que sólo cuelgan aguas abajo de un ciclo (se pelan los que no
        // tienen sucesores sin ordenar). Quedan los ciclos y lo que va de un ciclo a otro.
        std::vector<char> remaining(nodeCount, 0);
        for (std::uint32_t i = 0; i < nodeCount; ++i)
            remaining[i] = inDegree[i] > 0 ? 1 : 0;
        std::vector<std::uint32_t> outDegree(nodeCount, 0);
        for (std::uint32_t k = 0; k < connectionCount; ++k)
            if (remaining[edgeFrom[k]] != 0 && remaining[edgeTo[k]] != 0)
                ++outDegree[edgeFrom[k]];
        std::vector<std::uint32_t> peel;
        for (std::uint32_t i = 0; i < nodeCount; ++i)
            if (remaining[i] != 0 && outDegree[i] == 0)
                peel.push_back(i);
        while (!peel.empty())
        {
            const std::uint32_t i = peel.back();
            peel.pop_back();
            remaining[i] = 0;
            for (std::uint32_t k : predecessors[i])
                if (remaining[edgeFrom[k]] != 0 && --outDegree[edgeFrom[k]] == 0)
                    peel.push_back(edgeFrom[k]);
        }
        std::string detail = "ciclo entre:";
        for (std::uint32_t i = 0; i < nodeCount; ++i)
            if (remaining[i] != 0)
                detail += " " + formatNodeId(desc.nodes[i].id);
        return failure(CommitError::Cycle, detail);
    }

    // --- 3. Poda: sin camino a una PhysicalOutput -> fuera del plan ---------------------------------------------
    std::vector<char> reaches(nodeCount, 0);
    {
        std::vector<std::uint32_t> stack;
        for (std::uint32_t i = 0; i < nodeCount; ++i)
            if (desc.nodes[i].kind == NodeKind::PhysicalOutput)
            {
                reaches[i] = 1;
                stack.push_back(i);
            }
        while (!stack.empty())
        {
            const std::uint32_t i = stack.back();
            stack.pop_back();
            for (std::uint32_t k : predecessors[i])
                if (reaches[edgeFrom[k]] == 0)
                {
                    reaches[edgeFrom[k]] = 1;
                    stack.push_back(edgeFrom[k]);
                }
        }
    }
    for (std::uint32_t i = 0; i < nodeCount; ++i)
        if (reaches[i] == 0)
            outcome.warnings.push_back({GraphWarningKind::OrphanNode, desc.nodes[i].id, 0});

    std::vector<std::uint32_t> plan; // índices de nodo en orden de proceso
    plan.reserve(nodeCount);
    for (std::uint32_t i : order)
        if (reaches[i] != 0)
            plan.push_back(i);
    std::vector<std::uint32_t> stepOf(nodeCount, kNone);
    for (std::uint32_t s = 0; s < plan.size(); ++s)
        stepOf[plan[s]] = s;
    // Una conexión está en el plan si su destino llega a una salida (entonces su origen también).
    auto inPlan = [&](std::uint32_t k) { return reaches[edgeTo[k]] != 0; };

    // --- 4. PDC por puntos de unión --------------------------------------------------------------------------------
    std::vector<int> latency(nodeCount, 0);
    std::vector<std::int64_t> arrival(nodeCount, 0); // in(v)
    std::vector<std::int64_t> leave(nodeCount, 0);   // out(v)
    std::vector<std::int64_t> natural(nodeCount, 0); // in(v) antes de alinear salidas
    for (std::uint32_t i : plan)
    {
        const NodeDesc& node = desc.nodes[i];
        if (node.kind == NodeKind::Plugin)
        {
            const int reported = nodeSlot[i]->instance->latencySamples();
            const int clamped = std::clamp(reported, 0, kMaxCompensationSamples);
            if (clamped != reported)
                outcome.warnings.push_back({GraphWarningKind::LatencyClamped, node.id, reported});
            latency[i] = clamped;
            outcome.latencies.push_back({PluginId{node.owner}, reported});
        }
        std::int64_t in = 0;
        bool hasMain = false;
        for (std::uint32_t k : predecessors[i])
        {
            in = std::max(in, leave[edgeFrom[k]]);
            hasMain = hasMain || desc.connections[k].toPort == InputPort::Main;
        }
        arrival[i] = in;
        natural[i] = in;
        leave[i] = in + latency[i];
        if (node.kind == NodeKind::Plugin && !hasMain)
            outcome.warnings.push_back({GraphWarningKind::SilentInput, node.id, 0});
    }
    std::sort(outcome.latencies.begin(), outcome.latencies.end(),
              [](const PluginLatency& a, const PluginLatency& b) { return a.plugin < b.plugin; });

    // --- 4b. Alineación de salidas (anexo C) ----------------------------------------------------------------------
    // Sólo las salidas con algún canal físico: una sin canales (canal sin salidas asignadas) no suena en ningún
    // sitio, así que alinearla (Global o latencia fija) sólo gastaría una línea de retardo. Sigue en el plan para los
    // medidores y los envíos del canal.
    // WS-252 (R1): la salida del bus de escucha tampoco: nunca entra en un grupo (ni en `Global` ni en la latencia fija
    // de la Pro), así que no cambia la latencia de la PA ni cuenta en maxOutputSamples. Sale con su llegada natural.
    std::vector<std::uint32_t> outputs;
    for (std::uint32_t i : plan)
        if (desc.nodes[i].kind == NodeKind::PhysicalOutput && !desc.nodes[i].physicalChannels.empty() &&
            !isListenNode(desc.nodes[i]))
            outputs.push_back(i);
    std::vector<std::vector<std::uint32_t>> groups;
    if (!outputs.empty())
    {
        if (request.options.outputAlignment == OutputAlignment::Global)
            groups.push_back(outputs);
        else
        {
            DisjointSets sets(outputs.size());
            std::map<int, std::size_t> firstWithChannel;
            for (std::size_t o = 0; o < outputs.size(); ++o)
                for (int channel : desc.nodes[outputs[o]].physicalChannels)
                {
                    const auto [it, inserted] = firstWithChannel.emplace(channel, o);
                    if (!inserted)
                        sets.unite(o, it->second);
                }
            std::map<std::size_t, std::size_t> groupOfRoot; // raíz -> índice de grupo, en orden de proceso
            for (std::size_t o = 0; o < outputs.size(); ++o)
            {
                const auto [it, inserted] = groupOfRoot.emplace(sets.find(o), groups.size());
                if (inserted)
                    groups.emplace_back();
                groups[it->second].push_back(outputs[o]);
            }
        }
    }
    const int fixedLatency = std::clamp(request.options.fixedLatencySamples, 0, kMaxCompensationSamples);
    for (const auto& group : groups)
    {
        std::int64_t peak = 0;
        for (std::uint32_t o : group)
            peak = std::max(peak, arrival[o]);
        std::int64_t target = peak;
        if (fixedLatency > 0)
        {
            if (peak > fixedLatency)
                outcome.warnings.push_back(
                    {GraphWarningKind::FixedLatencyExceeded, desc.nodes[group.front()].id, clampToInt(peak)});
            else
                target = fixedLatency;
        }
        for (std::uint32_t o : group)
        {
            arrival[o] = target;
            leave[o] = target;
        }
    }

    // --- 4c. Retardos por conexión ---------------------------------------------------------------------------------
    std::vector<int> delay(connectionCount, 0);
    for (std::uint32_t k = 0; k < connectionCount; ++k)
    {
        if (!inPlan(k))
            continue;
        const std::int64_t wanted = arrival[edgeTo[k]] - leave[edgeFrom[k]];
        if (wanted > kMaxCompensationSamples)
        {
            outcome.warnings.push_back(
                {GraphWarningKind::LatencyClamped, desc.nodes[edgeTo[k]].id, clampToInt(wanted)});
            delay[k] = kMaxCompensationSamples;
        }
        else
            delay[k] = static_cast<int>(std::max<std::int64_t>(wanted, 0));
    }

    // --- 4d. Informe de latencia ------------------------------------------------------------------------------------
    LatencyReport& report = outcome.report;
    report.nodes.reserve(plan.size());
    for (std::uint32_t i : plan)
        report.nodes.push_back({desc.nodes[i].id, clampToInt(arrival[i]), clampToInt(leave[i])});
    for (std::uint32_t k = 0; k < connectionCount; ++k)
        if (inPlan(k) && delay[k] > 0)
            report.delays.push_back({desc.connections[k], delay[k]});
    {
        struct ChannelAccumulator
        {
            ChannelId channel;
            bool hasOutput = false;
            std::int64_t outputSamples = 0;
            std::int64_t outputNatural = 0;
            bool hasTrim = false;
            std::int64_t trimSamples = 0;
        };
        std::map<std::uint32_t, ChannelAccumulator> byRank;
        for (std::uint32_t i : plan)
        {
            const NodeDesc& node = desc.nodes[i];
            if (!node.channel.isValid() || node.channel == kListenChannelId) // WS-252 (R1): la escucha no es un canal
                continue;
            auto& acc = byRank[channelRank[i]];
            acc.channel = node.channel;
            if (node.kind == NodeKind::PhysicalOutput && !node.physicalChannels.empty())
            {
                acc.outputSamples = acc.hasOutput ? std::max(acc.outputSamples, arrival[i]) : arrival[i];
                acc.outputNatural = acc.hasOutput ? std::max(acc.outputNatural, natural[i]) : natural[i];
                acc.hasOutput = true;
            }
            else if (node.kind == NodeKind::ChannelTrim)
            {
                acc.trimSamples = acc.hasTrim ? std::max(acc.trimSamples, leave[i]) : leave[i];
                acc.hasTrim = true;
            }
        }
        for (const auto& [rank, acc] : byRank)
        {
            if (acc.hasOutput)
                report.channels.push_back(
                    {acc.channel, clampToInt(acc.outputSamples), clampToInt(acc.outputSamples - acc.outputNatural)});
            else if (acc.hasTrim)
                report.channels.push_back({acc.channel, clampToInt(acc.trimSamples), 0});
        }
    }
    for (std::uint32_t o : outputs)
        report.maxOutputSamples = std::max(report.maxOutputSamples, clampToInt(arrival[o]));

    // --- 4e. Retardos sobre los Send (anexo F: "subir los retardos aguas arriba de nodos sin latencia") ------------
    // Un Send con una sola entrada Main y todas sus salidas con retardo pasa el menor de esos retardos a su entrada,
    // que se vuelve una toma (`tap`): lee la línea de toma de su origen, que se escribe una vez por bloque para todas
    // sus tomas. En el escenario del anexo F queda una línea por trim en vez de una por envío. Es la misma alineación:
    // el informe de latencia conserva los retardos del PDC (`delay`) y el plan usa `planDelay`. Lo único que cambia es
    // que la rampa de ganancia del Send actúa `d` muestras antes respecto al audio que lo atraviesa.
    std::vector<int> planDelay = delay;
    std::vector<char> tapConnection(connectionCount, 0);
    if (request.shareSendLines)
    {
        for (auto it = plan.rbegin(); it != plan.rend(); ++it) // de abajo arriba: un Send tras otro sube del todo
        {
            const std::uint32_t i = *it;
            // WS-252 (R2): una toma hacia la escucha no sube su retardo: si lo hiciera, su origen (pre o trim de un
            // canal de la PA) pasaría a «origen con tomas» y sus otras salidas con retardo cambiarían de línea
            // (Transition: la nueva empieza vacía, hueco en la PA). Su retardo queda en `ls -> escucha`, con línea
            // propia.
            if (desc.nodes[i].kind != NodeKind::Send || nodeSpace(desc.nodes[i].id) == NodeSpace::Listen)
                continue;
            const auto inputs = predecessors[i];
            if (inputs.size() != 1 || desc.connections[inputs[0]].toPort != InputPort::Main)
                continue;
            const std::uint32_t input = inputs[0];
            int lowest = kMaxCompensationSamples + 1;
            int outputCount = 0;
            for (std::uint32_t k : successors[i])
                if (inPlan(k))
                {
                    lowest = std::min(lowest, planDelay[k]);
                    ++outputCount;
                }
            if (outputCount == 0 || lowest <= 0 || planDelay[input] + lowest > kMaxCompensationSamples)
                continue;
            planDelay[input] += lowest;
            for (std::uint32_t k : successors[i])
                if (inPlan(k))
                    planDelay[k] -= lowest;
            tapConnection[input] = 1;
        }
        for (std::uint32_t k = 0; k < connectionCount; ++k)
            if (planDelay[k] == 0)
                tapConnection[k] = 0; // un Send encadenado que volvió a subir su retardo
        // Un origen con tomas lleva por la misma línea sus otras salidas con retardo (trim -> salida con la alineación
        // de salidas, Pro Global o canales que comparten salida física): una sola línea por origen.
        std::vector<char> hasTap(nodeCount, 0);
        for (std::uint32_t k = 0; k < connectionCount; ++k)
            if (tapConnection[k] != 0)
                hasTap[edgeFrom[k]] = 1;
        for (std::uint32_t k = 0; k < connectionCount; ++k)
            if (inPlan(k) && planDelay[k] > 0 && hasTap[edgeFrom[k]] != 0)
                tapConnection[k] = 1;
    }

    // --- 4f. Pánico en la entrada del canal (WS-050 c) -------------------------------------------------------------
    // Un pre de canal (NodeSpace::ChannelPre) cuya suma no es sólo la conexión directa desde la entrada de su canal
    // cruza con el pánico hacia el seco de esa entrada: la entrada del canal una sola vez en su salida, por muchas
    // ramas que tenga. El seco va retrasado la ruta más larga hasta el pre (llegada al pre menos salida de la entrada),
    // así que con y sin pánico la señal llega a la misma muestra. Si la entrada no llega al pre por puertos Main
    // (generador sin entrada, entrada usada sólo como key), el seco es silencio: el pánico no hace sonar lo que no se
    // oía. Después se marca lo que se oye con el pánico: recorrido hacia atrás desde las salidas que en un pre con
    // cruce salta a su entrada, en un Plugin sólo sigue su puerto Main (pasa a seco) y en un Send se para (WS-164).
    // Los Plugin que se oyen pasan a su seco propio (grafos sin canal, como en (a)); los Send que se oyen se silencian
    // (envíos a bus: la entrada de un bus es su seco). Lo que queda detrás de un cruce sigue igual: una sola rampa, la
    // del cruce. Una salida a bus (trim -> entrada del bus, WS-164) no es un Send: el seco del canal entra en el bus.
    std::vector<char> panicCross(nodeCount, 0);
    std::vector<std::uint32_t> panicSource(nodeCount, kNone);
    std::vector<int> panicDelay(nodeCount, 0);
    {
        std::vector<std::uint32_t> visitedBy(nodeCount, kNone); // pre cuyo recorrido ya pasó por el nodo
        std::vector<std::uint32_t> stack;
        for (std::uint32_t p : plan)
        {
            const NodeDesc& node = desc.nodes[p];
            if (node.kind != NodeKind::Sum || nodeSpace(node.id) != NodeSpace::ChannelPre)
                continue;
            const std::uint32_t input = indexOf(makeNodeId(NodeSpace::ChannelInput, nodeNumber(node.id)));
            const auto contributions = predecessors[p]; // el pre está en el plan: todas sus conexiones también
            if (contributions.empty() || (contributions.size() == 1 && edgeFrom[contributions[0]] == input))
                continue; // sin plugins ni ramas: el pánico no cambia nada
            panicCross[p] = 1;
            if (input == kNone || reaches[input] == 0)
                continue; // la entrada no suena en ningún sitio: seco en silencio
            bool found = false;
            stack.assign(1, input);
            visitedBy[input] = p;
            while (!stack.empty() && !found)
            {
                const std::uint32_t i = stack.back();
                stack.pop_back();
                for (std::uint32_t k : successors[i])
                {
                    if (!inPlan(k) || desc.connections[k].toPort != InputPort::Main || visitedBy[edgeTo[k]] == p)
                        continue;
                    if (edgeTo[k] == p)
                    {
                        found = true;
                        break;
                    }
                    visitedBy[edgeTo[k]] = p;
                    stack.push_back(edgeTo[k]);
                }
            }
            if (!found)
                continue;
            const std::int64_t wanted = arrival[p] - leave[input];
            if (wanted > kMaxCompensationSamples)
                outcome.warnings.push_back({GraphWarningKind::LatencyClamped, node.id, clampToInt(wanted)});
            panicSource[p] = input;
            panicDelay[p] = static_cast<int>(std::clamp<std::int64_t>(wanted, 0, kMaxCompensationSamples));
        }
    }
    std::vector<char> audibleInPanic(nodeCount, 0);
    {
        std::vector<std::uint32_t> stack;
        auto visit = [&](std::uint32_t i)
        {
            if (audibleInPanic[i] == 0)
            {
                audibleInPanic[i] = 1;
                stack.push_back(i);
            }
        };
        // WS-252 (R3): el recorrido no empieza en la salida de la escucha. Si empezara, sus tomas saldrían «se oyen» y
        // el pánico las callaría (panicMute); así la escucha sigue sonando y, como sus tomas salen después del cruce
        // del pre, oye el seco igual que la PA.
        for (std::uint32_t i : plan)
            if (desc.nodes[i].kind == NodeKind::PhysicalOutput && !isListenNode(desc.nodes[i]))
                visit(i);
        while (!stack.empty())
        {
            const std::uint32_t i = stack.back();
            stack.pop_back();
            if (panicCross[i] != 0)
            {
                if (panicSource[i] != kNone)
                    visit(panicSource[i]);
                continue;
            }
            // WS-164 (ADR-0013 dec. 6, D3): un Send que se oye se silencia (panicMute), así que lo que hay detrás no se
            // oye por él. No se sigue hacia atrás: con una toma intermedia el recorrido entraría en los plugins del
            // canal y los pasaría a su seco (panicBypass) aunque estén detrás del cruce de su pre (dos rampas a la
            // vez).
            if (desc.nodes[i].kind == NodeKind::Send)
                continue;
            const bool plugin = desc.nodes[i].kind == NodeKind::Plugin;
            for (std::uint32_t k : predecessors[i])
                if (!plugin || desc.connections[k].toPort == InputPort::Main)
                    visit(edgeFrom[k]);
        }
    }

    // --- 5. Plan: pasos, conexiones en orden de empuje, modos y buffers por vida útil -----------------------------
    auto graph = std::make_unique<CompiledGraph>();
    graph->maxBlock = maxBlock;
    graph->sampleRate = request.sampleRate > 0.0 ? request.sampleRate : 48000.0;
    graph->controlRampSamples = hostRampSamples(graph->sampleRate);
    graph->panicRampSamples = panicRampSamples(graph->sampleRate); // WS-050
    const auto stepCount = static_cast<std::uint32_t>(plan.size());
    graph->steps.resize(stepCount);
    for (std::uint32_t s = 0; s < stepCount; ++s)
    {
        const std::uint32_t i = plan[s];
        const NodeDesc& node = desc.nodes[i];
        PlanStep& step = graph->steps[s];
        step.id = node.id;
        step.kind = node.kind;
        step.channel = node.channel;
        step.owner = node.owner;
        step.instance = nodeSlot[i] != nullptr ? nodeSlot[i]->instance : nullptr;
        step.lanes = node.numChannels;
        step.scLanes = nodeSlot[i] != nullptr ? nodeSlot[i]->sidechainChannels : 0;
        step.latency = latency[i];
        step.inputSamples = clampToInt(arrival[i]);
        // WS-050 (c): paso 4f.
        step.panicBypass = audibleInPanic[i] != 0;
        step.panicMute = node.kind == NodeKind::Send && audibleInPanic[i] != 0;
        step.panicCross = panicCross[i] != 0;
        step.panicDelay = panicDelay[i];
        if (panicSource[i] != kNone)
            step.panicSource = stepOf[panicSource[i]];
        if (node.kind == NodeKind::PhysicalInput || node.kind == NodeKind::PhysicalOutput)
        {
            step.physBegin = static_cast<std::uint32_t>(graph->physical.size());
            step.physCount = static_cast<std::uint32_t>(node.physicalChannels.size());
            graph->physical.insert(graph->physical.end(), node.physicalChannels.begin(), node.physicalChannels.end());
        }
    }

    // Conexiones agrupadas por paso de origen; dentro del grupo, en el orden de la descripción.
    graph->edges.reserve(connectionCount);
    std::vector<std::uint32_t> mainEdges; // índices en graph->edges de las conexiones a puertos Main
    std::vector<std::uint32_t> keyEdges;  // ídem, a puertos Sidechain
    std::vector<std::uint32_t> mainTarget;
    std::vector<std::uint32_t> keyTarget;
    for (std::uint32_t s = 0; s < stepCount; ++s)
    {
        graph->steps[s].edgeBegin = static_cast<std::uint32_t>(graph->edges.size());
        for (std::uint32_t k : successors[plan[s]])
        {
            if (!inPlan(k))
                continue;
            const Connection& c = desc.connections[k];
            PlanEdge edge;
            edge.fromStep = s;
            edge.toStep = stepOf[edgeTo[k]];
            edge.connection = k;
            edge.delay = planDelay[k];
            edge.tap = tapConnection[k] != 0;
            edge.port = c.toPort;
            edge.srcLanes = static_cast<std::uint8_t>(graph->steps[s].lanes);
            edge.dstLanes = static_cast<std::uint8_t>(c.toPort == InputPort::Main ? graph->steps[edge.toStep].lanes
                                                                                  : graph->steps[edge.toStep].scLanes);
            const auto index = static_cast<std::uint32_t>(graph->edges.size());
            (c.toPort == InputPort::Main ? mainEdges : keyEdges).push_back(index);
            (c.toPort == InputPort::Main ? mainTarget : keyTarget).push_back(edge.toStep);
            graph->edges.push_back(edge);
        }
        graph->steps[s].edgeCount = static_cast<std::uint32_t>(graph->edges.size()) - graph->steps[s].edgeBegin;
    }
    // Contribuyentes de cada puerto en orden de proceso del origen (las conexiones ya van por origen creciente).
    const Adjacency mainByStep(stepCount, mainTarget); // posiciones en mainEdges
    const Adjacency keyByStep(stepCount, keyTarget);   // posiciones en keyEdges
    auto mainInto = [&](std::uint32_t s, std::size_t j) { return mainEdges[mainByStep[s][j]]; };
    auto keyInto = [&](std::uint32_t s, std::size_t j) { return keyEdges[keyByStep[s][j]]; };
    // Las conexiones se recorren por paso de origen creciente: el primer contribuyente de cada puerto ya es el primero
    // de su lista. Préstamo: única conexión Main, sin retardo, mismo ancho y el origen sin otro lector.
    std::vector<std::uint32_t> borrowFrom(stepCount, kNone);
    for (std::uint32_t s = 0; s < stepCount; ++s)
    {
        PlanStep& step = graph->steps[s];
        const std::size_t mainCount = mainByStep[s].size();
        const std::size_t keyCount = keyByStep[s].size();
        for (std::size_t j = 0; j < mainCount; ++j)
            graph->edges[mainInto(s, j)].mode = j == 0 ? EdgeMode::First : EdgeMode::Add;
        for (std::size_t j = 0; j < keyCount; ++j)
            graph->edges[keyInto(s, j)].mode = j == 0 ? EdgeMode::First : EdgeMode::Add;
        if (mainCount == 1)
        {
            PlanEdge& edge = graph->edges[mainInto(s, 0)];
            if (edge.delay == 0 && edge.srcLanes == edge.dstLanes && graph->steps[edge.fromStep].edgeCount == 1)
            {
                edge.mode = EdgeMode::Borrow;
                borrowFrom[s] = edge.fromStep;
            }
        }
        step.mainSilent = step.kind != NodeKind::PhysicalInput && mainCount == 0;
        step.scSilent = step.scLanes > 0 && keyCount == 0;
    }

    // Vida útil: un buffer nace en el primer contribuyente de su puerto (o en su nodo si no tiene) y muere en el último
    // nodo de su cadena de préstamos, que es donde se entregan sus salidas.
    std::vector<std::uint32_t> head(stepCount);
    std::vector<std::uint32_t> chainEnd(stepCount);
    for (std::uint32_t s = 0; s < stepCount; ++s)
    {
        head[s] = borrowFrom[s] == kNone ? s : head[borrowFrom[s]];
        chainEnd[head[s]] = s;
    }
    std::vector<Interval> intervals;
    for (std::uint32_t s = 0; s < stepCount; ++s)
    {
        if (head[s] == s)
        {
            std::uint32_t start = s;
            for (std::size_t j = 0; j < mainByStep[s].size(); ++j)
                start = std::min(start, graph->edges[mainInto(s, j)].fromStep);
            intervals.push_back({start, chainEnd[s], s, false});
        }
        if (graph->steps[s].scLanes > 0)
        {
            std::uint32_t start = s;
            for (std::size_t j = 0; j < keyByStep[s].size(); ++j)
                start = std::min(start, graph->edges[keyInto(s, j)].fromStep);
            intervals.push_back({start, s, s, true});
        }
    }
    std::sort(intervals.begin(), intervals.end(), [](const Interval& a, const Interval& b)
              { return std::tie(a.start, a.step, a.sidechain) < std::tie(b.start, b.step, b.sidechain); });
    {
        using Active = std::pair<std::uint32_t, std::uint32_t>; // fin, buffer
        std::priority_queue<Active, std::vector<Active>, std::greater<Active>> active;
        std::priority_queue<std::uint32_t, std::vector<std::uint32_t>, std::greater<std::uint32_t>> freeBuffers;
        for (const Interval& interval : intervals)
        {
            while (!active.empty() && active.top().first < interval.start)
            {
                freeBuffers.push(active.top().second);
                active.pop();
            }
            std::uint32_t buffer = 0;
            if (freeBuffers.empty())
                buffer = graph->numBuffers++;
            else
            {
                buffer = freeBuffers.top();
                freeBuffers.pop();
            }
            active.emplace(interval.end, buffer);
            if (interval.sidechain)
                graph->steps[interval.step].scBuffer = buffer;
            else
                graph->steps[interval.step].buffer = buffer;
        }
    }
    for (std::uint32_t s = 0; s < stepCount; ++s)
        graph->steps[s].buffer = graph->steps[head[s]].buffer;
    for (PlanEdge& edge : graph->edges)
    {
        edge.srcBuffer = graph->steps[edge.fromStep].buffer;
        edge.dstBuffer =
            edge.port == InputPort::Main ? graph->steps[edge.toStep].buffer : graph->steps[edge.toStep].scBuffer;
    }

    // --- Memoria del plan: pool de buffers, punteros de AudioBlock y scratch -------------------------------------
    const auto blockSamples = static_cast<std::size_t>(maxBlock);
    graph->bufferPool.assign(static_cast<std::size_t>(graph->numBuffers) * kLanesPerBuffer * blockSamples, 0.0f);
    graph->bufferLanes.resize(static_cast<std::size_t>(graph->numBuffers) * kLanesPerBuffer);
    for (std::size_t lane = 0; lane < graph->bufferLanes.size(); ++lane)
        graph->bufferLanes[lane] = graph->bufferPool.data() + lane * blockSamples;
    graph->scratch.assign(kLanesPerBuffer * blockSamples, 0.0f);
    graph->fadeScratch.assign(kLanesPerBuffer * blockSamples, 0.0f);
    graph->tapScratch.assign(kLanesPerBuffer * blockSamples, 0.0f);
    for (int lane = 0; lane < kLanesPerBuffer; ++lane)
    {
        graph->scratchLanes[lane] = graph->scratch.data() + static_cast<std::size_t>(lane) * blockSamples;
        graph->fadeScratchLanes[lane] = graph->fadeScratch.data() + static_cast<std::size_t>(lane) * blockSamples;
        graph->tapScratchLanes[lane] = graph->tapScratch.data() + static_cast<std::size_t>(lane) * blockSamples;
    }
    // Estado de transición que escribe el audio (markTransition): preasignado aquí.
    graph->edgeFade.assign(graph->edges.size(), 0);
    graph->stepKept.assign(stepCount, 0);
    graph->stepPeer.assign(stepCount, kNoIndex);
    graph->stepFade.assign(stepCount, 0);
    graph->tapCopyFrom.assign(stepCount, nullptr);
    graph->panicCopyFrom.assign(stepCount, nullptr); // WS-050 (c)
    for (PlanStep& step : graph->steps)
    {
        if (step.kind != NodeKind::Plugin)
            continue;
        step.blockBegin = static_cast<std::uint32_t>(graph->blockChannels.size());
        for (int lane = 0; lane < step.lanes; ++lane)
            graph->blockChannels.push_back(graph->lanesOf(step.buffer)[lane]);
        for (int lane = 0; lane < step.scLanes; ++lane)
            graph->blockChannels.push_back(graph->lanesOf(step.scBuffer)[lane]);
    }

    // --- 6. Identidades locales (ADR-0006 §5 y anexo I) ----------------------------------------------------------
    // Nodo: id, tipo, anchos, canales físicos y, en los Plugin, la adopción de su instancia. La latencia no entra: un
    // cambio de latencia sólo mueve retardos (se comparan aparte al emparejar) y la señal del plugin sigue continua.
    // Conexión (contenido): identidad del origen + identidad del destino + puerto. Sin recursión: aguas abajo de un
    // cambio las identidades no cambian y sólo se funde en la frontera.
    std::vector<std::uint64_t> nodeIdentity(nodeCount, 0);
    graph->nodeIdentities.reserve(stepCount);
    for (std::uint32_t s = 0; s < stepCount; ++s)
    {
        const std::uint32_t i = plan[s];
        const NodeDesc& node = desc.nodes[i];
        Hasher h;
        h.add(node.id.value)
            .add(static_cast<std::uint64_t>(node.kind))
            .add(static_cast<std::uint64_t>(node.numChannels));
        h.add(static_cast<std::uint64_t>(nodeSlot[i] != nullptr ? nodeSlot[i]->sidechainChannels : 0));
        h.add(nodeSlot[i] != nullptr ? nodeSlot[i]->serial : 0);
        h.add(node.physicalChannels.size());
        for (int channel : node.physicalChannels)
            h.add(static_cast<std::uint64_t>(channel));
        nodeIdentity[i] = h.value();
        graph->steps[s].identity = nodeIdentity[i];
        graph->nodeIdentities.push_back({nodeIdentity[i], s});
    }
    std::sort(graph->nodeIdentities.begin(), graph->nodeIdentities.end(),
              [](const NodeIdentity& a, const NodeIdentity& b)
              { return std::tie(a.id, a.step) < std::tie(b.id, b.step); });
    graph->identities.reserve(graph->edges.size());
    for (std::uint32_t e = 0; e < graph->edges.size(); ++e)
    {
        const std::uint32_t k = graph->edges[e].connection;
        const std::uint64_t content = Hasher()
                                          .add(nodeIdentity[edgeFrom[k]])
                                          .add(nodeIdentity[edgeTo[k]])
                                          .add(static_cast<std::uint64_t>(desc.connections[k].toPort))
                                          .value();
        graph->identities.push_back({content, e});
    }

    // --- 7. Líneas de retardo (recursos estables de AudioGraph), con la identidad de contenido en la clave ---------
    // Una por conexión con retardo, salvo las tomas: una por origen, con clave (id, identidad local del origen) y el
    // destino vacío, del tamaño de su toma más larga.
    for (const EdgeIdentity& identity : graph->identities)
    {
        PlanEdge& edge = graph->edges[identity.edge];
        if (edge.delay > 0 && !edge.tap)
        {
            const Connection& c = desc.connections[edge.connection];
            edge.line =
                lines.acquireDelayLine({c.from, c.to, c.toPort, identity.id}, edge.srcLanes, edge.delay + maxBlock);
        }
    }
    for (PlanStep& step : graph->steps)
    {
        int longest = 0;
        for (std::uint32_t e = step.edgeBegin; e < step.edgeBegin + step.edgeCount; ++e)
            if (graph->edges[e].tap)
                longest = std::max(longest, graph->edges[e].delay);
        if (longest == 0)
            continue;
        step.tapLine =
            lines.acquireDelayLine({step.id, NodeId{}, InputPort::Main, step.identity}, step.lanes, longest + maxBlock);
        for (std::uint32_t e = step.edgeBegin; e < step.edgeBegin + step.edgeCount; ++e)
            if (graph->edges[e].tap)
                graph->edges[e].line = step.tapLine;
    }
    std::sort(graph->identities.begin(), graph->identities.end(), [](const EdgeIdentity& a, const EdgeIdentity& b)
              { return std::tie(a.id, a.edge) < std::tie(b.id, b.edge); });

    // Huella del plan (T30): orden de pasos, conexiones, modos, buffers e identidades. Sin punteros.
    {
        Hasher h;
        h.add(static_cast<std::uint64_t>(maxBlock)).add(graph->numBuffers).add(graph->steps.size());
        h.add(static_cast<std::uint64_t>(graph->controlRampSamples));
        for (const PlanStep& step : graph->steps)
        {
            h.add(step.id.value).add(static_cast<std::uint64_t>(step.kind)).add(step.channel.value).add(step.owner);
            h.add(static_cast<std::uint64_t>(step.lanes)).add(static_cast<std::uint64_t>(step.scLanes));
            h.add(static_cast<std::uint64_t>(step.latency)).add(static_cast<std::uint64_t>(step.inputSamples));
            h.add(step.buffer).add(step.scBuffer).add(step.mainSilent ? 1u : 0u).add(step.scSilent ? 1u : 0u);
            h.add(step.physCount).add(step.edgeBegin).add(step.edgeCount).add(step.blockBegin).add(step.identity);
            h.add(step.panicCross ? 1u : 0u).add(step.panicSource).add(static_cast<std::uint64_t>(step.panicDelay));
            h.add(step.panicBypass ? 1u : 0u).add(step.panicMute ? 1u : 0u); // WS-050 (c)
        }
        for (int channel : graph->physical)
            h.add(static_cast<std::uint64_t>(channel));
        for (const PlanEdge& edge : graph->edges)
        {
            h.add(edge.fromStep).add(edge.toStep).add(edge.srcBuffer).add(edge.dstBuffer).add(edge.connection);
            h.add(static_cast<std::uint64_t>(edge.delay)).add(edge.srcLanes).add(edge.dstLanes);
            h.add(static_cast<std::uint64_t>(edge.port)).add(static_cast<std::uint64_t>(edge.mode));
            h.add(edge.tap ? 1u : 0u);
        }
        for (const EdgeIdentity& identity : graph->identities)
            h.add(identity.id).add(identity.edge);
        graph->planHash = h.value();
    }

    outcome.graph = std::move(graph);
    return outcome;
}
} // namespace graph_detail
} // namespace backlinedsp
