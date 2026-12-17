#include "backlinedsp/ui/rack/ChainState.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/session/StripBridge.h"
#include "backlinedsp/ui/PluginFamily.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

namespace backlinedsp::ui
{
namespace
{
const PluginModel* lookupPlugin(const SessionModel& session, PluginId id)
{
    const auto it =
        std::find_if(session.plugins.begin(), session.plugins.end(), [id](const PluginModel& p) { return p.id == id; });
    return it == session.plugins.end() ? nullptr : &*it;
}

std::string pluginName(const PluginModel& p)
{
    return p.label.empty() ? p.ref.name : p.label;
}

/// "3 Bombo": la posición del canal en el Rack y su nombre (WS-200). Una sola numeración en toda la app; nunca el id de
/// sesión («ch3»). Con el canal ya quitado de la sesión sólo queda «?».
std::string chName(const SessionModel& session, ChannelId channel)
{
    const int position = channelPosition(session, channel);
    if (position == 0)
        return "?";
    const ChannelModel* ch = findChannel(session, channel);
    if (ch == nullptr || ch->name.empty())
        return std::to_string(position);
    return std::to_string(position) + " " + ch->name;
}

const ChannelModel* channelOfPlugin(const SessionModel& session, PluginId id)
{
    for (const auto& c : session.channels)
        if (std::find(c.chain.begin(), c.chain.end(), id) != c.chain.end())
            return &c;
    return nullptr;
}

constexpr const char* kArrowRight = "\xE2\x86\x92";

/// "#RRGGBB" -> 0xFFRRGGBB; 0 si no es un color válido (WS-080: acento de los envíos y las fuentes externas).
std::uint32_t colourOf(const ChannelModel* channel)
{
    if (channel == nullptr || channel->color.size() != 7 || channel->color[0] != '#')
        return 0;
    std::uint32_t v = 0;
    for (std::size_t i = 1; i < 7; ++i)
    {
        const char c = channel->color[i];
        std::uint32_t d = 0;
        if (c >= '0' && c <= '9')
            d = static_cast<std::uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f')
            d = static_cast<std::uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            d = static_cast<std::uint32_t>(c - 'A' + 10);
        else
            return 0;
        v = (v << 4) | d;
    }
    return 0xFF000000u | v;
}

NodeId nodeOf(NodeSpace space, std::uint32_t number)
{
    return makeNodeId(space, number);
}
} // namespace

std::string shapeReasonText(ChannelShape shape)
{
    switch (shape)
    {
    case ChannelShape::Linear:
        return {};
    case ChannelShape::HostNodes:
        return i18n::tr("app.chain.shape.hostNodes");
    case ChannelShape::SidechainRouting:
        return i18n::tr("app.chain.shape.sidechain");
    case ChannelShape::Parallel:
        return i18n::tr("app.chain.shape.parallel");
    case ChannelShape::NotAChain:
        return i18n::tr("app.chain.shape.notAChain");
    }
    return {};
}

int channelPosition(const SessionModel& session, ChannelId channel)
{
    for (std::size_t i = 0; i < session.channels.size(); ++i)
        if (session.channels[i].id == channel)
            return static_cast<int>(i) + 1;
    return 0;
}

std::string sidechainTargetName(const SessionModel& session, PluginId plugin)
{
    const auto* pm = lookupPlugin(session, plugin);
    const auto* owner = channelOfPlugin(session, plugin);
    const std::string pluginLabel = pm != nullptr ? pluginName(*pm) : std::string("?");
    if (owner == nullptr)
        return i18n::tr("app.chain.key.target", {{"plugin", pluginLabel}});
    return i18n::tr("app.chain.key.targetIn", {{"plugin", pluginLabel}, {"channel", chName(session, owner->id)}});
}

std::vector<std::string> sidechainOrigins(const SessionModel& session, PluginId plugin)
{
    std::vector<std::string> sources;
    const auto addSource = [&sources](std::string s)
    {
        if (std::find(sources.begin(), sources.end(), s) == sources.end())
            sources.push_back(std::move(s));
    };
    for (const auto& ch : session.channels)
    {
        // WS-317: el nombre del canal (dos búsquedas lineales y una cadena) sólo se compone si de verdad es una fuente.
        const auto self = [&] { return chName(session, ch.id); };
        for (const auto& send : ch.sends)
            if (send.toSidechain == plugin)
                addSource(self());
        for (const auto& c : ch.routing)
        {
            if (c.port != InputPort::Sidechain || c.to.kind != EndpointKind::Plugin || c.to.number != plugin.value)
                continue;
            switch (c.from.kind)
            {
            case EndpointKind::In:
            case EndpointKind::Pre:
            case EndpointKind::Trim:
                addSource(self());
                break;
            case EndpointKind::OtherIn:
                addSource(chName(session, ChannelId{c.from.number}));
                break;
            case EndpointKind::Plugin:
                if (const auto* pm = lookupPlugin(session, PluginId{c.from.number}))
                    addSource(pluginName(*pm));
                break;
            case EndpointKind::Node:
                addSource(i18n::tr("app.chain.key.sourceSum"));
                break;
            }
        }
    }
    return sources;
}

std::string sidechainBadge(const SessionModel& session, PluginId plugin)
{
    const auto sources = sidechainOrigins(session, plugin);
    if (sources.empty())
        return {};
    std::string list;
    for (std::size_t i = 0; i < sources.size(); ++i)
        list += (i > 0 ? ", " : "") + sources[i];
    return i18n::tr("app.chain.key.badge", {{"sources", list}});
}

ChainState buildChainState(const SessionModel& session, ChannelId channelId, ChainText text)
{
    // WS-317: con `Skip` no se llama a la biblioteca de textos (ni a `sidechain*`, ni a `shapeReasonText`): los textos
    // traducidos quedan vacíos y esta función se puede ejecutar fuera del hilo de la interfaz.
    const bool compose = text == ChainText::Compose;
    ChainState st;
    const ChannelModel* chp = findChannel(session, channelId);
    if (chp == nullptr)
        return st;
    const ChannelModel& ch = *chp;
    st.valid = true;
    st.channel = ch.id;
    st.position = channelPosition(session, ch.id);
    st.name = ch.name;
    st.isBus = ch.kind == ChannelKind::Bus;

    const ChannelStrip original = toStripDescription(ch, session);
    st.shape = classifyChannel(original);
    if (compose)
        st.shapeReason = shapeReasonText(st.shape);
    st.freeForm = !original.routing.empty();
    st.canReturnToLinear = st.freeForm && st.shape == ChannelShape::Linear;
    const ChannelStrip strip = toFreeForm(original);

    auto& nodes = st.nodes;
    std::map<std::uint32_t, std::size_t> index;
    std::vector<bool> isStripSend;
    const auto add = [&](ChainNodeView n, bool stripSend = false) -> std::size_t
    {
        index[n.id.value] = nodes.size();
        nodes.push_back(std::move(n));
        isStripSend.push_back(stripSend);
        return nodes.size() - 1;
    };

    const NodeId inId = nodeOf(NodeSpace::ChannelInput, ch.id.value);
    const NodeId preId = nodeOf(NodeSpace::ChannelPre, ch.id.value);
    const NodeId trimId = nodeOf(NodeSpace::ChannelTrim, ch.id.value);
    const NodeId outId = nodeOf(NodeSpace::ChannelOutput, ch.id.value);

    {
        ChainNodeView n;
        n.id = inId;
        n.kind = ChainNodeKind::Input;
        if (compose)
            n.label = i18n::tr(st.isBus ? "app.chain.node.busInput" : "app.chain.node.input");
        n.owner = ch.id;
        add(std::move(n));
    }

    // Fuentes de otros canales: la entrada de otro canal que alimenta una key por routing...
    for (const auto& c : strip.routing)
        if (nodeSpace(c.from) == NodeSpace::ChannelInput && nodeNumber(c.from) != ch.id.value &&
            index.count(c.from.value) == 0)
        {
            ChainNodeView n;
            n.id = c.from;
            n.kind = ChainNodeKind::External;
            n.owner = ChannelId{nodeNumber(c.from)};
            if (compose)
                n.label = i18n::tr("app.chain.node.inputOf", {{"name", chName(session, n.owner)}});
            n.accentArgb = colourOf(findChannel(session, n.owner));
            add(std::move(n));
        }
    // ... y los envíos de otros canales que llegan a este bus.
    std::vector<NodeId> incomingSends;
    if (st.isBus)
        for (const auto& other : session.channels)
            for (const auto& send : other.sends)
                if (send.toBus == ch.id && other.id != ch.id)
                {
                    ChainNodeView n;
                    n.id = send.id;
                    n.kind = ChainNodeKind::External;
                    n.owner = other.id;
                    if (compose)
                        n.label = i18n::tr(send.pre ? "app.chain.node.sendOfPre" : "app.chain.node.sendOfPost",
                                           {{"name", chName(session, other.id)}});
                    n.accentArgb = colourOf(&other);
                    add(std::move(n));
                    incomingSends.push_back(send.id);
                }

    for (const PluginId pid : strip.chain)
    {
        ChainNodeView n;
        n.id = nodeOf(NodeSpace::Plugin, pid.value);
        n.kind = ChainNodeKind::Plugin;
        n.plugin = pid;
        n.owner = ch.id;
        if (const auto* pm = lookupPlugin(session, pid))
        {
            n.label = pluginName(*pm);
            n.format = std::string(toString(pm->ref.format));
            n.vendor = pm->ref.vendor;
            n.family = pluginFamily({}, pm->ref.name.empty() ? n.label : pm->ref.name);
            n.bypass = pm->bypass;
            n.missing = pm->missing;
            n.sidechainable = !(pm->sidechainChannels.has_value() && *pm->sidechainChannels == 0);
            n.keyKnown = pm->sidechainChannels.has_value() && *pm->sidechainChannels > 0; // WS-204
            n.latencyMs = pm->missing ? 0.0f : estimatedLatencyMs(*pm);
            n.latencySamples = pm->missing ? 0
                                           : static_cast<int>(std::lround(static_cast<double>(estimatedLatencyMs(*pm)) *
                                                                          session.audio.sampleRate / 1000.0));
        }
        else
        {
            n.label = "?";
            n.missing = true;
        }
        if (compose)
        {
            n.badge = sidechainBadge(session, pid);
            n.keyOrigins =
                sidechainOrigins(session, pid); // WS-204: la celda «KEY» ajusta el rótulo sin partir el número
        }
        add(std::move(n));
    }

    int sendCount = 0;
    for (const auto& hn : strip.nodes)
    {
        ChainNodeView n;
        n.id = hn.id;
        n.owner = ch.id;
        if (hn.kind == NodeKind::Send)
        {
            n.kind = ChainNodeKind::Send;
            ++sendCount;
            if (compose)
                n.label = i18n::tr("app.chain.node.send", {{"n", sendCount}});
        }
        else
        {
            n.kind = ChainNodeKind::Sum;
            n.label = "\xE2\x8A\x95"; // se completa con las ramas al tener los cables
        }
        add(std::move(n));
    }

    for (const auto& [id, kind, key] : {std::tuple{preId, ChainNodeKind::Pre, "app.chain.node.pre"},
                                        std::tuple{trimId, ChainNodeKind::Trim, "app.rack.fader"},
                                        std::tuple{outId, ChainNodeKind::Output, "app.rack.output.title"}})
    {
        ChainNodeView n;
        n.id = id;
        n.kind = kind;
        if (compose)
            n.label = i18n::tr(key);
        n.owner = ch.id;
        add(std::move(n));
    }

    // Envíos del canal (SendStrip): nodo propio bajo la cadena, con el destino en la etiqueta.
    for (const auto& s : strip.sends)
    {
        SendView sv;
        sv.id = s.id;
        sv.toBus = s.toBus;
        sv.toPlugin = s.toSidechain;
        sv.pre = s.preFader;
        sv.gainDb = s.gainDb;
        sv.mute = s.mute;
        if (s.toSidechain.isValid())
        {
            if (compose)
                sv.destination = sidechainTargetName(session, s.toSidechain);
        }
        else if (const auto* bus = findChannel(session, s.toBus))
            sv.destination = bus->name;
        else
            sv.destination = "?";
        ChainNodeView n;
        n.id = s.id;
        n.kind = ChainNodeKind::Send;
        n.owner = ch.id;
        if (compose)
            n.label = std::string(kArrowRight) + " " + sv.destination;
        if (s.toSidechain.isValid())
            n.accentArgb = colourOf(channelOfPlugin(session, s.toSidechain));
        else
            n.accentArgb = colourOf(findChannel(session, s.toBus));
        add(std::move(n), true);
        st.sends.push_back(std::move(sv));
    }

    // Cables: los del routing (sólo entre nodos que se dibujan) y los que añade siempre el motor.
    const auto addEdge = [&](NodeId from, NodeId to, InputPort port, bool fixed)
    { st.edges.push_back({from, to, port, fixed, 0.0f, 0.0f}); };
    for (const auto& c : strip.routing)
        if (index.count(c.from.value) != 0 && index.count(c.to.value) != 0)
            addEdge(c.from, c.to, c.toPort, false);
    for (const NodeId sid : incomingSends)
        addEdge(sid, inId, InputPort::Main, true);
    addEdge(preId, trimId, InputPort::Main, true);
    addEdge(trimId, outId, InputPort::Main, true);
    for (const auto& s : strip.sends)
    {
        // WS-166 (b): el cable del envío sale de su toma (entrada, plugin o unión del propio canal) si la hay y se
        // dibuja; si no, de la clásica (pre o trim).
        const bool tapped = s.tap.isValid() && index.count(s.tap.value) != 0;
        addEdge(tapped ? s.tap : (s.preFader ? preId : trimId), s.id, InputPort::Main, true);
    }

    // WS-203: la unión se rotula con las ramas que recibe («⊕ 2 ramas»).
    for (auto& nd : nodes)
        if (nd.kind == ChainNodeKind::Sum)
        {
            nd.inputs = static_cast<int>(std::count_if(st.edges.begin(), st.edges.end(), [&](const ChainEdgeView& e)
                                                       { return e.to == nd.id && e.port == InputPort::Main; }));
            if (compose)
                nd.label = i18n::tr("app.chain.node.sum", {{"count", nd.inputs}});
        }

    // Columnas por orden topológico estable (se elige siempre el primer nodo cuyos orígenes ya están colocados).
    const std::size_t n = nodes.size();
    std::vector<std::vector<std::size_t>> preds(n);
    for (const auto& e : st.edges)
    {
        const auto fi = index[e.from.value];
        const auto ti = index[e.to.value];
        if (!isStripSend[fi] && !isStripSend[ti])
            preds[ti].push_back(fi);
    }
    std::vector<int> col(n, 0);
    std::vector<bool> done(n, false);
    std::vector<std::size_t> topo;
    std::size_t mainCount = 0;
    for (std::size_t i = 0; i < n; ++i)
        mainCount += isStripSend[i] ? 0 : 1;
    const auto columnOf = [&](std::size_t i)
    {
        if (preds[i].empty())
            return (nodes[i].kind == ChainNodeKind::Input || nodes[i].kind == ChainNodeKind::External) ? 0 : 1;
        int c = 0;
        for (const auto p : preds[i])
            c = std::max(c, col[p]);
        return c + 1;
    };
    while (topo.size() < mainCount)
    {
        bool progress = false;
        for (std::size_t i = 0; i < n && !progress; ++i)
        {
            if (done[i] || isStripSend[i])
                continue;
            if (!std::all_of(preds[i].begin(), preds[i].end(), [&](std::size_t p) { return done[p]; }))
                continue;
            col[i] = columnOf(i);
            done[i] = true;
            topo.push_back(i);
            progress = true;
        }
        if (!progress) // ciclo en una sesión mal formada: lo que queda se apila en la columna 1
        {
            for (std::size_t i = 0; i < n; ++i)
                if (!done[i] && !isStripSend[i])
                {
                    col[i] = 1;
                    done[i] = true;
                    topo.push_back(i);
                }
        }
    }
    const auto preIdx = index[preId.value];
    const auto trimIdx = index[trimId.value];
    const auto outIdx = index[outId.value];
    int maxOther = 0;
    for (std::size_t i = 0; i < n; ++i)
        if (!isStripSend[i] && i != preIdx && i != trimIdx && i != outIdx)
            maxOther = std::max(maxOther, col[i]);
    col[preIdx] = maxOther + 1;
    col[trimIdx] = maxOther + 2;
    col[outIdx] = maxOther + 3;

    // Latencia acumulada por la ruta más larga y retardo que insertaría el PDC en cada cable.
    std::vector<float> inMs(n, 0.0f), cum(n, 0.0f);
    for (const auto i : topo)
    {
        float in = 0.0f;
        for (const auto p : preds[i])
            in = std::max(in, cum[p]);
        inMs[i] = in;
        float lat = 0.0f;
        if (nodes[i].kind == ChainNodeKind::Plugin && nodes[i].latencySamples > 0)
            lat = static_cast<float>(nodes[i].latencySamples) * 1000.0f / static_cast<float>(session.audio.sampleRate);
        cum[i] = in + lat;
        nodes[i].pathLatencyMs = cum[i];
    }
    for (auto& e : st.edges)
    {
        const auto fi = index[e.from.value];
        const auto ti = index[e.to.value];
        e.latencyMs = cum[fi];
        if (!isStripSend[ti])
            e.pdcDelayMs = std::max(0.0f, inMs[ti] - cum[fi]);
    }
    st.totalLatencyMs = cum[outIdx];

    // Filas dentro de cada columna y envíos bajo la cadena (columna siguiente a su toma).
    std::map<int, int> used;
    for (std::size_t i = 0; i < n; ++i)
    {
        if (isStripSend[i])
            continue;
        nodes[i].column = col[i];
        nodes[i].row = used[col[i]]++;
    }
    for (std::size_t i = 0; i < n; ++i)
    {
        if (!isStripSend[i])
            continue;
        const auto* sv = st.findSend(nodes[i].id);
        const auto tap = (sv != nullptr && sv->pre) ? preIdx : trimIdx;
        nodes[i].column = col[tap] + 1;
        nodes[i].row = used[nodes[i].column]++;
        nodes[i].pathLatencyMs = cum[tap];
    }
    int maxCol = 0, maxRow = 0;
    for (const auto& nd : nodes)
    {
        maxCol = std::max(maxCol, nd.column);
        maxRow = std::max(maxRow, nd.row);
    }
    st.columnCount = maxCol + 1;
    st.rowCount = maxRow + 1;
    return st;
}
} // namespace backlinedsp::ui
