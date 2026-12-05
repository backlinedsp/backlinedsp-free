#pragma once

// Ejecutor del plan compilado (ADR-0006 anexo A, `runPlan` y `deliver`, con el anexo I): pasos en orden, entregas por
// empuje al productor con préstamo, copia o suma, líneas de retardo del PDC, adaptación de anchos 1 -> 2 (duplica) y
// 2 -> 1 (promedia), fundidos de transición en la escritura y en la lectura de las conexiones, bypass de host con el
// seco retrasado, rampas de ganancia y mute de trims y envíos, eventos del recall y medidores ChannelPost y
// PluginOutput; WS-211: ganancia de entrada del canal con su medidor ChannelInput (WS-215 retiró la de salida de la
// cadena y su medidor). AudioGraph::render() lo llama por trozos de como mucho maxBlock muestras. No es API pública.

#include "backlinedsp/audio/AudioBlock.h"
#include "backlinedsp/graph/AudioGraph.h"
#include "graph/CompiledGraph.h"

#include <cstdint>

namespace backlinedsp::graph_detail
{
/// Fase de transición del bloque (ADR-0006 anexo A). @thread any @owner valor @blocking rt
enum class FadePhase : std::uint8_t
{
    None,
    Out, ///< últimos K bloques del plan: se funden de salida las conexiones marcadas (bajada lineal hasta 0)
    In   ///< primeros K bloques del plan: se funden de entrada las conexiones marcadas (subida lineal desde 0)
};

/// Contexto de un trozo. @thread audio @owner valor; `recall` prestado durante la llamada @blocking rt
struct RenderContext
{
    FadePhase phase = FadePhase::None;
    int fadeOffset = 0;                 ///< muestras del fundido ya recorridas antes de este trozo (bloques anteriores)
    int fadeLength = 0;                 ///< muestras de todo el fundido (K bloques del driver); <= 0 = sin fundido
    const RecallPlan* recall = nullptr; ///< eventos de parámetros del recall del bloque (sólo el primer trozo)
    float meterAlpha = 0.0f;            ///< peso de este trozo en el RMS de los medidores
    /// WS-050: botón de pánico (AudioGraph::setPanic), leído una vez por bloque: todos los plugins van al seco
    /// retrasado y los envíos a bus a 0, con rampa de kPanicRampMs.
    bool panic = false;
    // --- WS-211 (ADR-0017) ---
    /// Medición de las etapas encendida (AudioGraph::setStageMeters, leída una vez por bloque): sin ella el ejecutor
    /// aplica la ganancia de entrada igual pero no escribe su medidor.
    bool stageMeters = false;
    /// Primer trozo medido tras encenderla: los medidores de etapa empiezan de cero (MeterLane::restart).
    bool stageMetersRestart = false;
    // --- fin WS-211 ---
};

/// Procesa un trozo de `numSamples` (<= graph.maxBlock; se recorta si lo supera) leyendo y sumando en `io`. Las salidas
/// de `io` deben llegar a cero (contrato de DeviceBlock). Un canal físico inexistente o nullptr da silencio en la
/// entrada y se ignora en la salida. La salida de cada nodo Plugin se sanea: NaN e Inf pasan a 0 antes de mezclar el
/// bypass, entregar y medir (ADR-0006 anexo I punto 5). Devuelve cuántos nodos Plugin traían NaN o Inf en este trozo
/// (también se suman en su PluginControlBlock). No asigna, no bloquea y no lanza.
/// @thread audio @owner `graph` e `io` prestados durante la llamada @blocking rt
std::uint32_t runPlan(CompiledGraph& graph, const DeviceBlock& io, int numSamples,
                      const RenderContext& context) noexcept;

/// runPlan() sin fundidos, recall ni medidores (tests del plan). @thread audio @owner préstamo @blocking rt
std::uint32_t runPlan(CompiledGraph& graph, const DeviceBlock& io, int numSamples) noexcept;

/// Peso de un trozo de `numSamples` en la media exponencial del RMS (constante kMeterRmsTimeConstantMs).
/// @thread any @blocking rt
[[nodiscard]] float meterAlphaFor(int numSamples, double sampleRate) noexcept;
} // namespace backlinedsp::graph_detail
