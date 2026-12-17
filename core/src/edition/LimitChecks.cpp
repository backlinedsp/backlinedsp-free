// Comprobaciones de límites de edición (WS-016): LimitChecks.h.

#include "backlinedsp/edition/LimitChecks.h"

#include "backlinedsp/session/ActiveSet.h"
#include "protocol/EngineTexts.h"

namespace backlinedsp
{
namespace
{
/// WS-334: el texto en español y sus `args` salen de la misma forma (EngineTexts).
LimitError makeError(ErrorCode code, int used, int max, const engine_texts::EngineText& text)
{
    return LimitError{code, used, max, text.message, text.args};
}
} // namespace

std::optional<LimitError> checkCanAddChannel(const SessionModel& session, const EditionLimits& limits)
{
    const auto used = static_cast<int>(resolveActiveSet(session, limits).activeChannels.size());
    if (canAddOne(limits.channels, used))
        return std::nullopt;
    return makeError(ErrorCode::LimitChannels, used, limits.channels, engine_texts::limitChannels(limits.channels));
}

std::optional<LimitError> checkCanAddPlugin(const SessionModel& session, const EditionLimits& limits)
{
    const auto used = static_cast<int>(resolveActiveSet(session, limits).activePlugins.size());
    if (canAddOne(limits.pluginInstances, used))
        return std::nullopt;
    return makeError(ErrorCode::LimitPluginInstances, used, limits.pluginInstances,
                     engine_texts::limitPluginInstances(limits.pluginInstances));
}

std::optional<LimitError> checkCanAddRemoteClient(int inUse, const EditionLimits& limits)
{
    if (canAddOne(limits.remoteClients, inUse))
        return std::nullopt;
    return makeError(ErrorCode::LimitRemoteClients, inUse, limits.remoteClients,
                     engine_texts::limitRemoteClients(limits.remoteClients));
}
} // namespace backlinedsp
