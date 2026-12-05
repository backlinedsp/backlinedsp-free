#pragma once

// Tipos del modelo de parámetros uniforme: id estable por formato (ParamId, en Ids.h), índice denso en
// memoria (ParamIndex), valor normalizado 0..1 y texto. Base de snapshots, MIDI/OSC, scripting y remoto.

#include "backlinedsp/Ids.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <string>

namespace backlinedsp
{
/// Capacidad de la cola main -> audio de cada instancia (ParamEvent). Si se llena, el valor queda en la caché y se
/// reintenta en el siguiente tick de main. Ajustar tras WS-003/WS-007.
inline constexpr std::size_t kParamQueueCapacity = 512;

/// Posición densa 0..N-1 del parámetro en su instancia. Sólo vive en memoria: nunca se persiste ni sale por el
/// protocolo (ahí va ParamId). Cambia si el plugin rehace su lista (ParameterModel::layoutRevision()).
/// @thread any @owner valor @blocking rt
struct ParamIndex
{
    std::uint32_t value = 0;

    friend constexpr auto operator<=>(const ParamIndex&, const ParamIndex&) noexcept = default;
};

/// Propiedades del parámetro. @thread any @owner valor @blocking rt
enum class ParamFlags : std::uint32_t
{
    None = 0,
    Automatable = 1u << 0, ///< el plugin acepta cambios del host (MIDI, snapshots, remoto)
    Discrete = 1u << 1,    ///< escalonado: ParamInfo::numSteps > 0
    Boolean = 1u << 2,     ///< interruptor de dos estados
    ReadOnly = 1u << 3,    ///< salida del plugin (medidor interno): no entra en snapshots
    Hidden = 1u << 4,      ///< no se muestra en la UI genérica
    Bypass = 1u << 5       ///< bypass propio del plugin; el host usa su bypass con PDC (AudioGraph)
};

/// Unión de flags. @thread any @owner valor @blocking rt
[[nodiscard]] constexpr ParamFlags operator|(ParamFlags a, ParamFlags b) noexcept
{
    return static_cast<ParamFlags>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

/// ¿`set` contiene `flag`? @thread any @owner valor @blocking rt
[[nodiscard]] constexpr bool hasFlag(ParamFlags set, ParamFlags flag) noexcept
{
    return (static_cast<std::uint32_t>(set) & static_cast<std::uint32_t>(flag)) != 0;
}

/// Metadatos de un parámetro, independientes del formato. @thread main (los produce el plugin) @owner valor @blocking
/// no
struct ParamInfo
{
    ParamId id;
    std::string name;
    std::string unit;          ///< "dB", "Hz", "%"… (vacío si el plugin no lo da)
    std::string group;         ///< ruta de grupo del plugin ("Band 1"), vacía si no hay
    float defaultValue = 0.0f; ///< normalizado 0..1
    int numSteps = 0;          ///< 0 = continuo
    ParamFlags flags = ParamFlags::None;
};

/// Origen de un cambio, para deltas del protocolo y para evitar ecos. @thread any @owner valor @blocking rt
enum class ChangeSource : std::uint8_t
{
    Client,   ///< comando de un cliente del protocolo (UI de escritorio, remoto, CLI)
    Plugin,   ///< el propio plugin (su editor o su lógica interna)
    Snapshot, ///< recall (sólo en informes: el recall no pasa por ParameterModel::setValue)
    Midi,
    Osc,
    Session, ///< carga de sesión
    Script
};

/// Fase de un gesto (arrastre continuo de un control). @thread any @owner valor @blocking rt
enum class GesturePhase : std::uint8_t
{
    Begin,
    End
};

/// Cambio coalescido por parámetro, listo para publicar como delta. @thread main @owner valor @blocking rt
struct ParamUpdate
{
    ParamIndex index;
    float value = 0.0f; ///< normalizado 0..1
    ChangeSource source = ChangeSource::Plugin;
    bool gestureActive = false; ///< hay un gesto abierto (del plugin o de un cliente)
};

/// Cambio host -> plugin que se aplica en un bloque. sampleOffset es 0 en v1 (sin automatización intra-bloque).
/// @thread audio @owner memoria preasignada (cola de la instancia o RecallPlan) @blocking rt
struct ParamEvent
{
    ParamIndex index;
    float value = 0.0f; ///< normalizado 0..1
    std::uint32_t sampleOffset = 0;
};
} // namespace backlinedsp
