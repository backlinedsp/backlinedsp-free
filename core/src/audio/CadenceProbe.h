#pragma once

// Sonda de cadencia de open() (SPIKE-juce-host, riesgo 1): WASAPI acepta buffers que el driver no cumple, sin error.
// Durante kCadenceProbeMs se cuentan callbacks y muestras entregadas y se compara con el tiempo real transcurrido.
// Funciones puras para poder probarlas sin dispositivo. No es API pública.

#include <cstdint>
#include <span>

namespace backlinedsp::audio_detail
{
/// Calentamiento tras arrancar el stream antes de medir: los primeros callbacks de WASAPI llegan irregulares
/// (SpikeHost descartaba 500 ms antes de armar sus contadores).
inline constexpr int kCadenceWarmupMs = 250;
/// Déficit máximo de muestras entregadas respecto a las esperadas (fracción). 384 muestras en WASAPI exclusivo con la
/// Realtek entregaban el 96 % (SPIKE-juce-host): debe rechazarse.
inline constexpr double kMaxDeliveryDeficit = 0.03;
/// Tolerancia de borde de la ventana de medida, en bloques: la ventana de main corta un callback por cada extremo.
inline constexpr double kWindowEdgeBlocks = 1.5;
/// Tamaños de buffer que open() prueba como máximo antes de rendirse.
inline constexpr int kMaxBufferAttempts = 4;
/// Margen sobre el buffer efectivo medido al elegir el siguiente tamaño (481 medidas -> 480 disponible).
inline constexpr double kEffectiveSizeTolerance = 0.02;

/// Lo medido durante la ventana de la sonda. @thread main @owner valor @blocking rt
struct CadenceMeasurement
{
    std::uint64_t callbacks = 0;
    std::uint64_t samples = 0;
    std::int64_t elapsedNs = 0;
};

/// Veredicto de la sonda. @thread main @owner valor @blocking rt
struct CadenceVerdict
{
    bool ok = false;
    double deliveredRatio = 0.0;   ///< muestras entregadas / muestras esperadas en tiempo real
    float measuredPeriodMs = 0.0f; ///< periodo medio entre callbacks
    int effectiveBufferSize = 0;   ///< round(periodo medio × sampleRate)
};

/// Evalúa la medida: ok si el déficit no pasa de max(kMaxDeliveryDeficit × esperado, kWindowEdgeBlocks × bloque medio).
/// @thread any @owner valor @blocking rt
CadenceVerdict evaluateCadence(const CadenceMeasurement& measurement, double sampleRate) noexcept;

/// Menor tamaño de `available` mayor que `current`; 0 si no hay. @thread any @owner valor @blocking rt
int nextLargerBufferSize(std::span<const int> available, int current) noexcept;

/// Siguiente tamaño a probar tras una sonda fallida. Si la cadencia medida es utilizable (buffer efectivo mayor que el
/// actual y dentro de los tamaños disponibles), el menor disponible que lo cubra con kEffectiveSizeTolerance: la
/// cadencia dice a qué periodo despierta de verdad el driver. Si no lo es (p. ej. un solo callback en la ventana), el
/// tamaño nativo del driver (`defaultSize`) si es mayor que el actual. Si nada de eso aplica, el siguiente mayor.
/// 0 si no hay tamaños mayores. Realtek en WASAPI exclusivo (06-measure.log): 160 -> efectivo 481 -> 480; 144 con un
/// solo callback -> 480 (nativo).
/// @thread any @owner valor @blocking rt
int nextBufferSizeToTry(std::span<const int> available, int current, const CadenceVerdict& verdict,
                        int defaultSize) noexcept;
} // namespace backlinedsp::audio_detail
