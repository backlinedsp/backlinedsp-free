#pragma once

// Vistas no propietarias de buffers de audio. Sin JUCE: el callback de JUCE se adapta a estas vistas sin copiar.

#include <cstdint>

namespace backlinedsp
{
/// Bloque planar (un puntero por canal) que se procesa in situ: entrada y salida comparten memoria. Lo arma el grafo
/// en el hilo de audio sobre buffers preasignados al compilar; sólo es válido durante el bloque en curso.
/// @thread audio @owner el grafo compilado (memoria preasignada) @blocking rt
struct AudioBlock
{
    float* const* channels = nullptr; ///< numChannels punteros a numSamples muestras
    int numChannels = 0;
    int numSamples = 0;
};

/// Bloque del driver tal como llega al callback, indexado por canal físico (índice 0 = canal físico 1). Los canales
/// desactivados valen nullptr. Las salidas llegan a cero: el renderer escribe o suma sobre ellas.
/// @thread audio @owner AudioEngine (tabla de punteros preasignada al abrir el dispositivo) @blocking rt
struct DeviceBlock
{
    const float* const* inputs = nullptr;
    int numInputs = 0;
    float* const* outputs = nullptr;
    int numOutputs = 0;
    int numSamples = 0;
    std::uint64_t blockIndex = 0; ///< bloques desde que se abrió el dispositivo
    std::uint64_t hostTimeNs = 0; ///< marca de tiempo del driver si la da; 0 = desconocida
};
} // namespace backlinedsp
