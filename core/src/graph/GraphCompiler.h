#pragma once

// Compilador del grafo en main (ADR-0006 §4-§5 y anexo B, pasos 1-7): validación, orden topológico de Kahn con
// desempate estable, poda de huérfanos, PDC por puntos de unión, alineación de salidas (PerGroup, Global o latencia
// fija), plan con buffers por vida útil y préstamo in situ, líneas de retardo e identidades de conexión. Puro salvo por
// el proveedor de líneas de retardo. No es API pública.

#include "backlinedsp/graph/AudioGraph.h"
#include "graph/CompiledGraph.h"
#include "graph/DelayLine.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace backlinedsp::graph_detail
{
/// Tamaño de bloque con el que se compila mientras no hay dispositivo (prepareToRender lo sustituye).
inline constexpr int kDefaultCompileBlockSize = 512;

/// Lo que el compilador necesita de una instancia adoptada. `numChannels` y `sidechainChannels` son los del
/// ProcessSetup con el que se preparó (LayoutMismatch y existencia del puerto Sidechain, ADR-0006 §3).
/// @thread main @owner valor; `instance` prestada de AudioGraph @blocking no
struct PluginSlot
{
    PluginId id;
    PluginInstance* instance = nullptr;
    int numChannels = 2;
    int sidechainChannels = 0;
    std::uint64_t serial = 0; ///< número de adopción: otra instancia con el mismo id es otro nodo para la transición
};

/// Entrada del compilador. @thread main @owner valor; punteros y span prestados durante la llamada @blocking no
struct CompileRequest
{
    const GraphDescription* description = nullptr;
    std::span<const PluginSlot> plugins;
    GraphCompileOptions options;
    int maxBlockSize = kDefaultCompileBlockSize;
    double sampleRate = 48000.0; ///< rampas de control del plan (kHostControlRampMs)
    int numPhysicalInputs = -1;  ///< < 0: sin dispositivo, no se avisa MissingPhysicalChannel
    int numPhysicalOutputs = -1; ///< < 0: sin dispositivo, no se avisa MissingPhysicalChannel
    /// Sube el retardo de la salida de cada Send a su entrada y comparte una línea de toma por origen (anexo F,
    /// WS-011 c). false = una línea por conexión, como en (b) (sólo para medir la diferencia).
    bool shareSendLines = true;
};

/// Latencia que reportaba un plugin del plan al compilar (sin recortar): runMaintenance() la compara con la actual.
/// @thread main @owner valor @blocking no
struct PluginLatency
{
    PluginId plugin;
    int reported = 0;

    friend constexpr bool operator==(const PluginLatency&, const PluginLatency&) noexcept = default;
};

/// Resultado de compileGraph(). Con error, `graph` es nulo y `warnings` está vacío.
/// @thread main @owner el llamante recibe la propiedad de `graph` @blocking no
struct CompileOutcome
{
    CommitError error = CommitError::None;
    std::string detail;
    std::vector<GraphWarning> warnings;
    std::unique_ptr<CompiledGraph> graph;
    LatencyReport report;                 ///< generation = 0: la fija quien publica
    std::vector<PluginLatency> latencies; ///< plugins del plan, ordenados por id
};

/// Compila `request`. Las líneas de retardo se piden a `lines` con clave (origen, destino, puerto).
/// @thread main @owner devuelve la propiedad del grafo compilado @blocking no (asigna)
CompileOutcome compileGraph(const CompileRequest& request, DelayLineProvider& lines);

/// Nombre legible de un nodo para `detail` y logs: "nd5", "pl3", "ch2.in", "ch2.pre", "ch2.trim", "ch2.out".
/// @thread any @owner devuelve una copia @blocking no (asigna)
std::string formatNodeId(NodeId id);
} // namespace backlinedsp::graph_detail
