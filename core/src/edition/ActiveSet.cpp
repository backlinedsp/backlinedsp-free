// Aplicación de límites de edición al modelo de sesión (WS-016): funciones puras de ActiveSet.h.

#include "backlinedsp/session/ActiveSet.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace backlinedsp
{
namespace
{
int clampCount(std::size_t count)
{
    return static_cast<int>(std::min<std::size_t>(count, static_cast<std::size_t>(EditionLimits::kUnlimited)));
}

bool isChannelActive(const ActiveSet& active, ChannelId id)
{
    return std::find(active.activeChannels.begin(), active.activeChannels.end(), id) != active.activeChannels.end();
}
} // namespace

ActiveSet resolveActiveSet(const SessionModel& session, const EditionLimits& limits)
{
    ActiveSet result;

    // Canales: los primeros `limits.channels` en orden de sesión.
    for (const auto& channel : session.channels)
    {
        if (canAddOne(limits.channels, clampCount(result.activeChannels.size())))
            result.activeChannels.push_back(channel.id);
        else
            result.inactiveChannels.push_back(channel.id);
    }

    std::unordered_map<std::uint32_t, const PluginModel*> byId;
    for (const auto& plugin : session.plugins)
        byId.emplace(plugin.id.value, &plugin);

    // Plugins: canales activos en orden, cadena en orden. Un plugin faltante no consume cupo y no procesa.
    std::unordered_set<std::uint32_t> assigned;
    for (const auto& channel : session.channels)
    {
        if (!isChannelActive(result, channel.id))
            continue;
        for (const auto pluginId : channel.chain)
        {
            const auto found = byId.find(pluginId.value);
            if (found == byId.end() || !assigned.insert(pluginId.value).second)
                continue;
            if (!found->second->missing && canAddOne(limits.pluginInstances, clampCount(result.activePlugins.size())))
                result.activePlugins.push_back(pluginId);
            else
                result.inactivePlugins.push_back(pluginId);
        }
    }

    // El resto (canales inactivos o fuera de toda cadena) queda inactivo, en orden de sesión.
    for (const auto& plugin : session.plugins)
        if (assigned.insert(plugin.id.value).second)
            result.inactivePlugins.push_back(plugin.id);

    return result;
}

RackLayout toRackLayout(const SessionModel& session, const ActiveSet& active)
{
    const std::unordered_set<std::uint32_t> activePlugins = [&]
    {
        std::unordered_set<std::uint32_t> ids;
        for (const auto id : active.activePlugins)
            ids.insert(id.value);
        return ids;
    }();

    RackLayout rack;
    for (const auto& channel : session.channels)
    {
        ChannelStrip strip;
        strip.id = channel.id;
        strip.inputs = channel.in;
        strip.outputs = channel.out;
        strip.gainDb = channel.gainDb;
        strip.mute = channel.mute;
        strip.active = isChannelActive(active, channel.id);
        if (strip.active)
            for (const auto pluginId : channel.chain)
                if (activePlugins.count(pluginId.value) != 0)
                    strip.chain.push_back(pluginId);
        rack.channels.push_back(std::move(strip));
    }
    return rack;
}

EditionUsage computeUsage(const ActiveSet& active, const EditionLimits& limits, int remoteClientsInUse)
{
    EditionUsage usage;
    usage.channels = {clampCount(active.activeChannels.size()), limits.channels};
    usage.pluginInstances = {clampCount(active.activePlugins.size()), limits.pluginInstances};
    usage.remoteClients = {remoteClientsInUse, limits.remoteClients};
    return usage;
}
} // namespace backlinedsp
