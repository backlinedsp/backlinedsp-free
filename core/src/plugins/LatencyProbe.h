#pragma once

// Sonda de latencia del escáner (WS-048 a): instancia ya creada -> latencia a 48 kHz y bloques de 64, y si cambia al
// preparar con bloques de 128. No es API pública: vive en core/src. Corre en el proceso escáner (o en main en tests).

#include "backlinedsp/plugins/PluginInstance.h"

namespace backlinedsp::plugins_detail
{
inline constexpr int kLatencyProbeBlock = 64;
inline constexpr int kLatencyProbeBlockAlt = 128;

struct LatencyProbeResult
{
    int samples = -1;    ///< -1 = no se pudo medir (el plugin no acepta el formato de la sonda)
    bool varies = false; ///< la latencia cambia con el tamaño de bloque
};

/// Prepara con {48000, 64, 2}, lee la latencia, procesa un bloque de silencio y la lee otra vez (vale la mayor: hay
/// plugins que la publican tarde; con `sidechainChannels` > 0 se prepara con el bus de key, como hace el motor);
/// libera; repite con bloques de 128 para detectar si depende del buffer. Deja la instancia liberada. @thread main
/// (escáner) @owner sin transferencia @blocking sí (el plugin asigna memoria)
LatencyProbeResult probeLatency(PluginInstance& instance, int sidechainChannels = 0);

/// Escribe el resultado en la descripción. @thread main (escáner) @owner sin transferencia @blocking sí
void probeLatencyInto(PluginInstance& instance, PluginDescription& description);
} // namespace backlinedsp::plugins_detail
