#pragma once

// Lo que el audio real aporta al documento de estado (WS-056, docs/protocol.md §3): `engine.audio` (la pantalla I/O)
// con el estado del dispositivo, `lastError` y el diagnóstico del render; la latencia por canal y por plugin;
// `hasEditor` e `instance` de cada plugin; `latency` con la llegada a cada nodo y el retardo del PDC en cada conexión;
// y `editors`. Parchea el JSON que construye buildStateDocument() para no mezclar esta lógica con la del modelo. No es
// API pública.

#include "engine/AudioHost.h"

#include <nlohmann/json.hpp>

#include <string>

namespace backlinedsp
{
/// Clave de un nodo del grafo en `latency.nodes` y `latency.delays`: "ch1.in", "ch1.pre", "ch1.trim", "ch1.out",
/// "pl3" o "nd5". @thread any @owner devuelve una copia @blocking no
std::string nodeKey(NodeId node);

/// Vuelca `runtime` sobre `state` (el objeto `state` de `state.full`). Pura. @thread main @owner modifica `state`
/// @blocking no
void applyAudioRuntime(nlohmann::json& state, const AudioRuntime& runtime);
} // namespace backlinedsp
