#pragma once

// Medidores pico/RMS: el audio escribe atómicos preasignados, main los lee a kMeterRateHz y el protocolo los agrega
// en un único mensaje `meters` por intervalo, nunca uno por muestra.

#include <cstddef>
#include <cstdint>
#include <span>

namespace backlinedsp
{
/// Frecuencia de lectura y envío de medidores. WS-007: cabe de sobra por localhost; revisar con el
/// remoto por wifi (WS-037).
inline constexpr int kMeterRateHz = 30;

/// Punto de medida. @thread any @owner valor @blocking rt
enum class MeterPoint : std::uint8_t
{
    PhysicalInput,  ///< entrada del dispositivo; owner = canal físico (desde 1)
    PhysicalOutput, ///< salida del dispositivo; owner = canal físico (desde 1)
    ChannelPost,    ///< canal del rack tras cadena, ganancia y mute; owner = ChannelId::value
    PluginOutput,   ///< salida de un plugin; owner = PluginId::value
    ChannelInput,   ///< WS-211: entrada del canal tras su ganancia de entrada (también la suma de un bus); owner =
                    ///< ChannelId::value
    /// WS-215: retirado (era `chainOut`, la salida de la cadena de WS-211). Sólo existe para que `meters.subscribe` con
    /// `"chainOut"` se siga aceptando: ninguna lectura lo lleva nunca, así que no da datos. No es un punto de etapa.
    RetiredChainOutput
};

// --- WS-211 (ADR-0017) ---
// Punto de la ganancia de etapa del canal (valor 4 del enum; protocolo: `channelIn`). Se mide bajo demanda: sólo
// mientras algún cliente lo pide (AudioGraph::setStageMeters). WS-215 retiró el de la salida de la cadena (valor 5).

/// Entrada del canal tras su ganancia de entrada (también la suma de un bus); owner = ChannelId::value. La de un canal
/// con entradas físicas la compone el motor (medidor de la entrada física × ganancia), no el grafo.
inline constexpr MeterPoint kMeterPointChannelInput = MeterPoint::ChannelInput;

/// ¿Es un punto de etapa (de los que se miden bajo demanda)? @thread any @blocking rt
[[nodiscard]] constexpr bool isStageMeterPoint(MeterPoint point) noexcept
{
    return point == MeterPoint::ChannelInput;
}

/// Valor de `peak` y `rms` de una lectura «sin dato»: el punto existe pero no se está midiendo (los de etapa con la
/// medición bajo demanda apagada, AudioGraph::setStageMeters, o encendida y aún sin un bloque medido). Es negativo, así
/// que no se confunde con silencio (0, −∞ dB): un pico o un RMS medidos nunca son negativos.
inline constexpr float kMeterNoData = -1.0f;
// --- fin WS-211 ---

/// Qué mide una lectura; `lane` es el canal de audio dentro del punto (0 = L o mono, 1 = R).
/// @thread any @owner valor @blocking rt
struct MeterKey
{
    MeterPoint point = MeterPoint::PhysicalInput;
    std::uint32_t owner = 0;
    std::uint16_t lane = 0;
};

/// Lectura en escala lineal (1.0 = 0 dBFS). peak = máximo desde la lectura anterior; rms = ventana de ~300 ms.
/// @thread any @owner valor @blocking rt
struct MeterReading
{
    MeterKey key;
    float peak = 0.0f;
    float rms = 0.0f;
};

/// WS-211: ¿trae dato la lectura? false = «sin dato» (kMeterNoData), no silencio. @thread any @blocking rt
[[nodiscard]] constexpr bool hasMeterData(const MeterReading& reading) noexcept
{
    return reading.peak >= 0.0f;
}

/// Fuente de medidores. Implementación: dos atómicos por medidor, preasignados al abrir el dispositivo o al compilar el
/// grafo; el audio hace fetch-max del pico y guarda el RMS; el lector pone el pico a cero al leerlo.
/// @thread audio escribe (interno), main lee @owner AudioEngine (físicos) o AudioGraph (canales y plugins)
/// @blocking rt en la escritura, no en la lectura
class MeterSource
{
public:
    virtual ~MeterSource() = default;

    /// Número de medidores activos; cambia al abrir el dispositivo o al recompilar el grafo.
    /// @thread main @owner sin transferencia @blocking no
    virtual std::size_t meterCount() const = 0;

    /// Copia hasta out.size() lecturas y pone sus picos a cero. Lector único: el temporizador de medidores del motor.
    /// @thread main @owner escribe en el buffer del llamante @blocking no (no asigna)
    virtual std::size_t readMeters(std::span<MeterReading> out) = 0;
};
} // namespace backlinedsp
