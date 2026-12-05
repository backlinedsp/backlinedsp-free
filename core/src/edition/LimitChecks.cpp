// Comprobaciones de límites de edición (WS-016): LimitChecks.h.

#include "backlinedsp/edition/LimitChecks.h"

#include "backlinedsp/session/ActiveSet.h"

namespace backlinedsp
{
namespace
{
LimitError makeError(ErrorCode code, int used, int max, std::string message)
{
    return LimitError{code, used, max, std::move(message)};
}
} // namespace

std::optional<LimitError> checkCanAddChannel(const SessionModel& session, const EditionLimits& limits)
{
    const auto used = static_cast<int>(resolveActiveSet(session, limits).activeChannels.size());
    if (canAddOne(limits.channels, used))
        return std::nullopt;
    return makeError(ErrorCode::LimitChannels, used, limits.channels,
                     "Has alcanzado el límite de " + std::to_string(limits.channels) +
                         " canales de esta edición. Quita un canal para añadir otro.");
}

std::optional<LimitError> checkCanAddPlugin(const SessionModel& session, const EditionLimits& limits)
{
    const auto used = static_cast<int>(resolveActiveSet(session, limits).activePlugins.size());
    if (canAddOne(limits.pluginInstances, used))
        return std::nullopt;
    return makeError(ErrorCode::LimitPluginInstances, used, limits.pluginInstances,
                     "Has alcanzado el límite de " + std::to_string(limits.pluginInstances) +
                         " plugins de esta edición. Quita un plugin para añadir otro.");
}

std::optional<LimitError> checkCanAddRemoteClient(int inUse, const EditionLimits& limits)
{
    if (canAddOne(limits.remoteClients, inUse))
        return std::nullopt;
    return makeError(ErrorCode::LimitRemoteClients, inUse, limits.remoteClients,
                     "Has alcanzado el límite de " + std::to_string(limits.remoteClients) +
                         " clientes remotos de esta edición.");
}
} // namespace backlinedsp
