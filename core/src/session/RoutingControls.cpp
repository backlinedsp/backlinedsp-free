// Controles de main con salida a bus y toma de los envíos (WS-164): ver RoutingControls.h.

#include "backlinedsp/session/RoutingControls.h"

#include "graph/GainRange.h"

#include <algorithm>

namespace backlinedsp
{
bool hasIntermediateTap(const SendModel& send) noexcept
{
    if (!send.from)
        return false;
    switch (send.from->kind)
    {
    case EndpointKind::In:
    case EndpointKind::Plugin:
    case EndpointKind::Node:
        return true;
    case EndpointKind::Pre:
    case EndpointKind::Trim:
    case EndpointKind::OtherIn:
        return false;
    }
    return false;
}

bool followsChannelFader(const SendModel& send) noexcept
{
    return !send.pre && hasIntermediateTap(send);
}

SendControl effectiveSendControl(const SendModel& send, const ChannelControl& channelEffective) noexcept
{
    if (!followsChannelFader(send))
        return SendControl{send.id, send.gainDb, send.mute};
    // En serie, el fondo de cualquiera de las dos ganancias es silencio (linearGain da 0): la suma también debe serlo,
    // o −60 dB de envío con +6 dB de canal sonaría a −54 dB. NaN cuenta como fondo (no llega nunca al audio).
    constexpr float floor = graph_detail::kSilentGainDb;
    const bool silent = !(send.gainDb > floor) || !(channelEffective.gainDb > floor);
    const float gainDb = silent ? floor : send.gainDb + channelEffective.gainDb;
    // followsChannel: el grafo publica la suma con el tope de dos controles en serie (+12 dB), no el de uno (+6 dB),
    // y así suena como un envío clásico post con los mismos mandos (WS-164, corrección tras el QA).
    return SendControl{send.id, gainDb, send.mute || channelEffective.mute, true};
}

std::vector<ChannelId> effectiveSolo(const SessionModel& session, std::span<const ChannelId> soloed)
{
    std::vector<ChannelId> result;
    if (soloed.empty())
        return result;
    const auto isSoloed = [&](ChannelId id) { return std::find(soloed.begin(), soloed.end(), id) != soloed.end(); };
    const auto findChannel = [&](ChannelId id) -> const ChannelModel*
    {
        const auto it = std::find_if(session.channels.begin(), session.channels.end(),
                                     [&](const ChannelModel& c) { return c.id == id; });
        return it == session.channels.end() ? nullptr : &*it;
    };
    for (const auto& channel : session.channels)
    {
        bool solo = isSoloed(channel.id);
        // Sigue la salida a bus hacia abajo (como mucho un paso por canal: un bucle no cuelga).
        const ChannelModel* current = &channel;
        for (std::size_t step = 0; !solo && step < session.channels.size() && current->outBus.isValid(); ++step)
        {
            const ChannelModel* bus = findChannel(current->outBus);
            if (bus == nullptr || bus->kind != ChannelKind::Bus || bus == current)
                break;
            solo = isSoloed(bus->id);
            current = bus;
        }
        if (solo)
            result.push_back(channel.id);
    }
    // Lo pedido que no está en la sesión (aún) también cuenta: el llamante decide qué hacer con ello.
    for (const ChannelId id : soloed)
        if (std::find(result.begin(), result.end(), id) == result.end())
            result.push_back(id);
    return result;
}
} // namespace backlinedsp
