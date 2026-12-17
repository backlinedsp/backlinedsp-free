#pragma once

// JSON del mapa de control (WS-018): lo comparten la sesión (clave `control`, SessionIo) y el documento de estado del
// protocolo (clave `control.map`, StateDocument). nlohmann/json es detalle de implementación: no es API pública.

#include "backlinedsp/control/ControlMap.h"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace backlinedsp
{
/// Acción de un binding: `{"kind": "recallSnapshot", "snapshot": "sn1"}`, etc. (WS-025: la usan los comandos
/// `control.learn.start` y `control.binding.*`). @thread any @owner devuelve una copia @blocking no
nlohmann::ordered_json controlActionToJson(const ControlAction& action);

/// Inverso; nullopt y `problem` relleno si no es una acción válida. @thread any @owner devuelve una copia @blocking no
std::optional<ControlAction> controlActionFromJson(const nlohmann::ordered_json& object, std::string& problem);

/// `{"id": "bd1", "label": "...", "source": "pc:1:5", "action": {...}}`. Los bindings implícitos (id 0) no se escriben.
/// @thread any @owner devuelve una copia @blocking no
nlohmann::ordered_json bindingToJson(const Binding& binding);

/// nullopt y `problem` relleno si el objeto no es un binding válido. @thread any @owner devuelve una copia @blocking no
std::optional<Binding> bindingFromJson(const nlohmann::ordered_json& object, std::string& problem);

/// Forma de sesión: `{"midiDevice", "bindings": [...], "osc": {...}, "nextBindingId"}`. @thread any @owner devuelve una
/// copia @blocking no
nlohmann::ordered_json controlToJson(const ControlMap& map);

/// Forma de estado: igual, pero `bindings` indexado por id y `bindingOrder` aparte (rutas de delta estables).
/// @thread any @owner devuelve una copia @blocking no
nlohmann::ordered_json controlToStateJson(const ControlMap& map);

/// Lee la forma de sesión. Lo que no es válido se omite y se explica en `problems` (un binding de una versión futura no
/// debe impedir abrir la sesión). WS-195: lo que es DESCONOCIDO (no inválido) se conserva: claves de `control`, `osc`,
/// de cada binding y de su acción, y las asignaciones enteras de una versión posterior (origen de otro tipo o
/// `action.kind` desconocida, en `foreignBindings`); de estas últimas `kept` (si no es nulo) recibe (índice en
/// `bindings`, texto) para avisar. WS-334 (fase 4ab, C3): `problemArgs` (si no es nulo) recibe, paralelo a `problems`,
/// los `args` (JSON) con los que el cliente recompone cada problema en `engine.notice.session.invalidControl.<forma>`;
/// quien no lo pasa no cambia. @thread any @owner devuelve una copia @blocking no
ControlMap controlFromJson(const nlohmann::ordered_json& object, std::vector<std::string>& problems,
                           std::vector<std::pair<std::size_t, std::string>>* kept = nullptr,
                           std::vector<std::string>* problemArgs = nullptr);
} // namespace backlinedsp
