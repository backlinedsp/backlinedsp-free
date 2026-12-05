#pragma once

// Puente entre el modelo de sesión (ChannelModel, texto persistente) y el grafo (ChannelStrip de graph/Rack.h):
// WS-024, ADR-0006 anexo E. Es puro: no toca JUCE ni el estado del motor.

#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/session/SessionModel.h"

#include <optional>
#include <string>
#include <string_view>

namespace backlinedsp
{
/// Texto persistente de un nodo Host: "nd7". @thread any @owner devuelve una copia @blocking no (asigna)
std::string hostNodeToString(NodeId id);

/// Inverso: "nd7" -> makeNodeId(Host, 7). nullopt si el prefijo o el número no son válidos (> 0, cabe en 24 bits).
/// @thread any @owner valor @blocking no
std::optional<NodeId> parseHostNodeId(std::string_view text) noexcept;

/// Texto persistente de un extremo: "in", "pre", "trim", "ch1.in", "pl3", "nd5". @thread any @owner copia @blocking no
std::string endpointToString(const Endpoint& endpoint);

/// Inverso de endpointToString(); nullopt si no es ninguno de los formatos. @thread any @owner valor @blocking no
std::optional<Endpoint> parseEndpoint(std::string_view text) noexcept;

/// WS-165: texto del papel de un bus en el protocolo: "fx" o "group". @thread any @owner valor @blocking no
const char* busRoleToString(BusRole role) noexcept;

/// Inverso de busRoleToString(); nullopt si no es "fx" ni "group". @thread any @owner valor @blocking no
std::optional<BusRole> parseBusRole(std::string_view text) noexcept;

/// ChannelModel -> ChannelStrip para el grafo (`active` = true: los límites de edición los aplica el llamante). Los
/// extremos "in", "pre" y "trim" se resuelven contra el propio canal; los envíos y nodos Host se copian. WS-164: copia
/// `outBus` y traduce la toma de cada envío (`from` -> `tap`). WS-211: copia `inputGainDb`.
/// `session` no se modifica; se recibe por si el puente necesita datos de otros canales. Pura. @thread any @owner
/// devuelve una copia @blocking no
ChannelStrip toStripDescription(const ChannelModel& channel, const SessionModel& session);

/// Inversa: devuelve `base` con los campos de routing de `strip` (in/out, ganancia, mute, chain, kind, busWidth, sends,
/// nodes, routing y, WS-164, `outBus` y la toma de los envíos; WS-211, las ganancias de etapa). Conserva nombre, color,
/// `busRole` y claves desconocidas de `base`. Las conexiones cuyo extremo no se puede expresar en la sesión (p. ej. el
/// pre de otro canal) se descartan, igual que una toma así (el envío queda con su toma clásica). Para un canal lineal
/// applyStrip(c, toStripDescription(c, s)) == c. Pura. @thread any @owner devuelve una copia @blocking no
ChannelModel applyStrip(const ChannelModel& base, const ChannelStrip& strip);
} // namespace backlinedsp
