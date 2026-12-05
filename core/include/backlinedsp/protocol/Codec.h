#pragma once

// Conversión JSON <-> mensajes tipados (WS-017, con nlohmann/json en la implementación). La usan el servidor del motor
// y los clientes C++ (UI de escritorio, backlinedsp-cli), así que ambos lados comparten una sola definición del
// formato.

#include "backlinedsp/protocol/Commands.h"
#include "backlinedsp/protocol/Messages.h"

#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace backlinedsp
{
/// Mensajes que envía un cliente. @thread any @owner valor @blocking no
using ClientMessage = std::variant<Hello, Ping, Bye, CommandEnvelope>;

/// Mensajes que envía el motor. @thread any @owner valor @blocking no
using ServerMessage = std::variant<Welcome, StateFull, Delta, Result, ErrorMessage, Notice, MetersFrame, Pong>;

/// Texto -> mensaje de cliente; nullopt y `error` relleno (protocol.badMessage, protocol.unknownType) si no es válido.
/// Pura. @thread network @owner devuelve una copia @blocking no (CPU)
std::optional<ClientMessage> parseClientMessage(std::string_view json, ErrorInfo& error);

/// Texto -> mensaje del motor (lado cliente). Pura. @thread any @owner devuelve una copia @blocking no (CPU)
std::optional<ServerMessage> parseServerMessage(std::string_view json, ErrorInfo& error);

/// Mensaje de cliente -> texto JSON compacto. Pura. @thread any @owner devuelve una copia @blocking no (CPU)
std::string serialize(const ClientMessage& message);

/// Mensaje del motor -> texto JSON compacto. Pura. @thread any @owner devuelve una copia @blocking no (CPU)
std::string serialize(const ServerMessage& message);
} // namespace backlinedsp
