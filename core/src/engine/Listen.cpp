// WS-252 (parte a): bus de escucha. Funciones puras; ver Listen.h.

#include "engine/Listen.h"

#include <algorithm>
#include <set>

namespace backlinedsp
{
const char* toString(ListenState state) noexcept
{
    switch (state)
    {
    case ListenState::None:
        return "none";
    case ListenState::Ok:
        return "ok";
    case ListenState::Invalid:
        return "invalid";
    case ListenState::Overlap:
        return "overlap";
    case ListenState::MissingChannels:
        return "missingChannels";
    case ListenState::NoDevice:
        return "noDevice";
    }
    return "none";
}

const char* toString(SoloRouting routing) noexcept
{
    return routing == SoloRouting::Listen ? "listen" : "inPlace";
}

bool isValidListenOutputs(std::span<const int> outputs) noexcept
{
    if (outputs.empty() || outputs.size() > kMaxListenOutputs)
        return false;
    for (std::size_t i = 0; i < outputs.size(); ++i)
    {
        if (outputs[i] < 1)
            return false;
        for (std::size_t j = 0; j < i; ++j)
            if (outputs[j] == outputs[i])
                return false;
    }
    return true;
}

std::vector<ChannelId> listenOverlap(const SessionModel& session, std::span<const int> outputs)
{
    std::vector<ChannelId> result;
    for (const auto& channel : session.channels)
    {
        const bool overlaps = std::any_of(channel.out.begin(), channel.out.end(), [&](int ch)
                                          { return std::find(outputs.begin(), outputs.end(), ch) != outputs.end(); });
        if (overlaps)
            result.push_back(channel.id);
    }
    return result;
}

std::vector<int> freeListenOutputs(const SessionModel& session, int deviceOutputs)
{
    std::set<int> used;
    for (const auto& channel : session.channels)
        used.insert(channel.out.begin(), channel.out.end());
    std::vector<int> result;
    for (int ch = 1; ch <= deviceOutputs; ++ch)
        if (used.count(ch) == 0)
            result.push_back(ch);
    return result;
}

ListenStatus listenAvailability(const ListenConfig& config, const SessionModel& session, bool deviceOpen,
                                std::span<const int> openedOutputs)
{
    ListenStatus status;
    if (!config.designated())
        return status;
    if (!isValidListenOutputs(config.outputs))
    {
        status.state = ListenState::Invalid;
        return status;
    }
    // El solape va antes que el dispositivo: es un error de la sesión que el técnico debe ver aunque no haya audio.
    status.overlapping = listenOverlap(session, config.outputs);
    if (!status.overlapping.empty())
    {
        status.state = ListenState::Overlap;
        return status;
    }
    if (!deviceOpen)
    {
        status.state = ListenState::NoDevice;
        return status;
    }
    for (const int ch : config.outputs)
        if (std::find(openedOutputs.begin(), openedOutputs.end(), ch) == openedOutputs.end())
            status.missing.push_back(ch);
    status.state = status.missing.empty() ? ListenState::Ok : ListenState::MissingChannels;
    return status;
}

bool isListenNodeId(NodeId node) noexcept
{
    switch (nodeSpace(node))
    {
    case NodeSpace::Listen:
        return true;
    case NodeSpace::ChannelInput:
    case NodeSpace::ChannelPre:
    case NodeSpace::ChannelTrim:
    case NodeSpace::ChannelOutput:
        return nodeNumber(node) == kListenChannelId.value;
    case NodeSpace::Invalid:
    case NodeSpace::Host:
    case NodeSpace::Plugin:
        break;
    }
    return false;
}

std::vector<ChannelId> addListenToLayout(RackLayout& rack, const ListenConfig& config,
                                         std::span<const ChannelId> soloed)
{
    std::vector<ChannelId> taps;
    if (!config.designated() || soloed.empty())
        return taps;
    const bool pfl = config.point == ListenPoint::Pfl;
    for (ChannelStrip& strip : rack.channels)
    {
        if (!strip.active || strip.id == kListenChannelId ||
            std::find(soloed.begin(), soloed.end(), strip.id) == soloed.end())
            continue;
        SendStrip tap;
        tap.id = listenTapId(strip.id);
        tap.toBus = kListenChannelId;
        tap.preFader = pfl; // PFL: del pre; AFL: del trim (describeRack, toma clásica)
        strip.sends.push_back(tap);
        taps.push_back(strip.id);
    }
    if (taps.empty())
        return taps;
    ChannelStrip bus;
    bus.id = kListenChannelId;
    bus.kind = ChannelKind::Bus;
    bus.busWidth = static_cast<int>(std::min(config.outputs.size(), kMaxListenOutputs));
    bus.outputs = config.outputs;
    bus.gainDb = config.levelDb; // informativo: el nivel suena por ChannelControl (setChannelControl)
    rack.channels.push_back(std::move(bus));
    return taps;
}
} // namespace backlinedsp
