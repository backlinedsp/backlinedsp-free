#pragma once

// Comprobaciones de límites de edición antes de añadir canales, plugins o clientes remotos (WS-016). Devuelven un
// error tipado con el código de protocolo (limit.*), el uso actual y el máximo, y un mensaje claro para el usuario.
// Funciones puras sobre el modelo de sesión: el motor las llama en main antes de aplicar un comando.

#include "backlinedsp/edition/EditionLimits.h"
#include "backlinedsp/protocol/Messages.h"
#include "backlinedsp/protocol/Protocol.h"
#include "backlinedsp/session/SessionModel.h"

#include <optional>
#include <string>

namespace backlinedsp
{
/// Rechazo por límite de edición. `code` es limit.channels, limit.pluginInstances o limit.remoteClients; `used` y `max`
/// van en `details` del `result` ({"used": 5, "max": 5}). @thread any @owner valor @blocking no
struct LimitError
{
    ErrorCode code = ErrorCode::LimitChannels;
    int used = 0;
    int max = 0;
    std::string message; ///< texto para el usuario, en español
    JsonText args; ///< WS-334: argumentos para componerlo en el idioma del cliente (ErrorInfo::args); vacío = sin forma
};

/// ¿Cabe un canal más? nullopt = sí. Cuenta los canales activos (los que pasan del límite no procesan). Pura.
/// @thread any @owner devuelve una copia @blocking no
std::optional<LimitError> checkCanAddChannel(const SessionModel& session, const EditionLimits& limits);

/// ¿Cabe un plugin más? nullopt = sí. Cuenta las instancias activas de resolveActiveSet(). Pura.
/// @thread any @owner devuelve una copia @blocking no
std::optional<LimitError> checkCanAddPlugin(const SessionModel& session, const EditionLimits& limits);

/// ¿Cabe un cliente remoto más? `inUse` no incluye la UI local autenticada con el token de engine.json. Pura.
/// @thread any @owner devuelve una copia @blocking no
std::optional<LimitError> checkCanAddRemoteClient(int inUse, const EditionLimits& limits);
} // namespace backlinedsp
