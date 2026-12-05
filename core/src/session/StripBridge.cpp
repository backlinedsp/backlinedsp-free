// Puente ChannelModel <-> ChannelStrip (WS-024): ver StripBridge.h.

#include "backlinedsp/session/StripBridge.h"

#include <charconv>

namespace backlinedsp
{
namespace
{
/// Número decimal positivo de `text` (sin signo ni espacios), o nullopt.
std::optional<std::uint32_t> parseNumber(std::string_view text) noexcept
{
    if (text.empty() || text.size() > 10 || text.front() == '0')
        return std::nullopt;
    std::uint64_t value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || end != text.data() + text.size() || value == 0 || value > 0xFFFFFFFFull)
        return std::nullopt;
    return static_cast<std::uint32_t>(value);
}

int channelWidth(const ChannelModel& channel) noexcept
{
    if (channel.kind == ChannelKind::Bus)
        return channel.busWidth;
    return channel.in.empty() ? 2 : static_cast<int>(channel.in.size());
}

NodeId toNodeId(const Endpoint& endpoint, ChannelId own) noexcept
{
    switch (endpoint.kind)
    {
    case EndpointKind::In:
        return makeNodeId(NodeSpace::ChannelInput, own.value);
    case EndpointKind::Pre:
        return makeNodeId(NodeSpace::ChannelPre, own.value);
    case EndpointKind::Trim:
        return makeNodeId(NodeSpace::ChannelTrim, own.value);
    case EndpointKind::OtherIn:
        return makeNodeId(NodeSpace::ChannelInput, endpoint.number);
    case EndpointKind::Plugin:
        return makeNodeId(NodeSpace::Plugin, endpoint.number);
    case EndpointKind::Node:
        return makeNodeId(NodeSpace::Host, endpoint.number);
    }
    return NodeId{};
}

std::optional<Endpoint> toEndpoint(NodeId id, ChannelId own) noexcept
{
    const auto number = nodeNumber(id);
    switch (nodeSpace(id))
    {
    case NodeSpace::ChannelInput:
        if (number == own.value)
            return Endpoint{EndpointKind::In, 0};
        return Endpoint{EndpointKind::OtherIn, number};
    case NodeSpace::ChannelPre:
        if (number == own.value)
            return Endpoint{EndpointKind::Pre, 0};
        return std::nullopt;
    case NodeSpace::ChannelTrim:
        if (number == own.value)
            return Endpoint{EndpointKind::Trim, 0};
        return std::nullopt;
    case NodeSpace::Plugin:
        return Endpoint{EndpointKind::Plugin, number};
    case NodeSpace::Host:
        return Endpoint{EndpointKind::Node, number};
    default:
        return std::nullopt;
    }
}
} // namespace

std::string hostNodeToString(NodeId id)
{
    return "nd" + std::to_string(nodeNumber(id));
}

std::optional<NodeId> parseHostNodeId(std::string_view text) noexcept
{
    if (text.substr(0, 2) != "nd")
        return std::nullopt;
    const auto number = parseNumber(text.substr(2));
    if (!number || *number > kNodeNumberMask)
        return std::nullopt;
    return makeNodeId(NodeSpace::Host, *number);
}

std::string endpointToString(const Endpoint& endpoint)
{
    switch (endpoint.kind)
    {
    case EndpointKind::In:
        return "in";
    case EndpointKind::Pre:
        return "pre";
    case EndpointKind::Trim:
        return "trim";
    case EndpointKind::OtherIn:
        return "ch" + std::to_string(endpoint.number) + ".in";
    case EndpointKind::Plugin:
        return "pl" + std::to_string(endpoint.number);
    case EndpointKind::Node:
        return "nd" + std::to_string(endpoint.number);
    }
    return {};
}

std::optional<Endpoint> parseEndpoint(std::string_view text) noexcept
{
    if (text == "in")
        return Endpoint{EndpointKind::In, 0};
    if (text == "pre")
        return Endpoint{EndpointKind::Pre, 0};
    if (text == "trim")
        return Endpoint{EndpointKind::Trim, 0};
    if (text.size() > 5 && text.substr(0, 2) == "ch" && text.substr(text.size() - 3) == ".in")
    {
        if (const auto number = parseNumber(text.substr(2, text.size() - 5)))
            return Endpoint{EndpointKind::OtherIn, *number};
        return std::nullopt;
    }
    if (text.substr(0, 2) == "pl")
    {
        if (const auto number = parseNumber(text.substr(2)))
            return Endpoint{EndpointKind::Plugin, *number};
        return std::nullopt;
    }
    if (const auto node = parseHostNodeId(text))
        return Endpoint{EndpointKind::Node, nodeNumber(*node)};
    return std::nullopt;
}

const char* busRoleToString(BusRole role) noexcept
{
    return role == BusRole::Group ? "group" : "fx";
}

std::optional<BusRole> parseBusRole(std::string_view text) noexcept
{
    if (text == "fx")
        return BusRole::Fx;
    if (text == "group")
        return BusRole::Group;
    return std::nullopt;
}

ChannelStrip toStripDescription(const ChannelModel& channel, const SessionModel& /*session*/)
{
    ChannelStrip strip;
    strip.id = channel.id;
    strip.inputs = channel.in;
    strip.outputs = channel.out;
    strip.chain = channel.chain;
    strip.gainDb = channel.gainDb;
    strip.mute = channel.mute;
    strip.active = true;
    strip.kind = channel.kind;
    strip.busWidth = channel.busWidth;
    strip.outBus = channel.outBus;           // WS-164
    strip.inputGainDb = channel.inputGainDb; // WS-211
    for (const auto& send : channel.sends)
    {
        SendStrip s;
        s.id = send.id;
        s.toBus = send.toBus;
        s.toSidechain = send.toSidechain;
        s.preFader = send.pre;
        s.gainDb = send.gainDb;
        s.mute = send.mute;
        if (send.from) // WS-164: "in" -> entrada propia, "pl3" -> plugin, "nd5" -> nodo Host
            s.tap = toNodeId(*send.from, channel.id);
        strip.sends.push_back(s);
    }
    for (const auto& node : channel.nodes)
    {
        NodeDesc desc;
        desc.id = node.id;
        desc.kind = node.kind == HostNodeKind::Send ? NodeKind::Send : NodeKind::Sum;
        desc.numChannels = channelWidth(channel);
        desc.channel = channel.id;
        strip.nodes.push_back(desc);
    }
    for (const auto& c : channel.routing)
        strip.routing.push_back({toNodeId(c.from, channel.id), toNodeId(c.to, channel.id), c.port});
    return strip;
}

ChannelModel applyStrip(const ChannelModel& base, const ChannelStrip& strip)
{
    ChannelModel channel = base;
    channel.in = strip.inputs;
    channel.out = strip.outputs;
    channel.chain = strip.chain;
    channel.gainDb = strip.gainDb;
    channel.mute = strip.mute;
    channel.kind = strip.kind;
    channel.busWidth = strip.busWidth;
    channel.outBus = strip.outBus;           // WS-164 (busRole es sólo de la sesión: se conserva el de `base`)
    channel.inputGainDb = strip.inputGainDb; // WS-211
    channel.sends.clear();
    for (const auto& send : strip.sends)
    {
        SendModel model{send.id, send.toBus, send.toSidechain, send.preFader, send.gainDb, send.mute, std::nullopt};
        if (send.tap.isValid())
            model.from = toEndpoint(send.tap, channel.id);
        channel.sends.push_back(model);
    }
    channel.nodes.clear();
    for (const auto& node : strip.nodes)
        if (node.kind == NodeKind::Sum || node.kind == NodeKind::Send)
            channel.nodes.push_back({node.id, node.kind == NodeKind::Send ? HostNodeKind::Send : HostNodeKind::Sum});
    channel.routing.clear();
    for (const auto& c : strip.routing)
    {
        const auto from = toEndpoint(c.from, channel.id);
        const auto to = toEndpoint(c.to, channel.id);
        if (from && to)
            channel.routing.push_back({*from, *to, c.toPort});
    }
    return channel;
}
} // namespace backlinedsp
