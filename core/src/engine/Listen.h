#pragma once

// WS-252 (parte a): bus de escucha. Los solos de canal y de bus suenan por unas salidas físicas que designa el técnico
// (auriculares, cuña) en vez de callar a los demás canales en la PA.
//  - El motor crea un canal interno (kListenChannelId, un Bus) cuya salida son las salidas de escucha y, por cada canal
//    o bus en solo, una toma (Send en NodeSpace::Listen) desde su pre (PFL) o su trim (AFL) hacia él. Sólo mientras
//    hay algún solo por la escucha: sin solos la descripción del grafo es la de siempre.
//  - El compilador trata la escucha aparte (R1-R3, GraphCompiler.cpp) para que la PA no cambie muestra a muestra.
//  - Escucha disponible = designada, válida, sin solapes con la salida de ningún canal y con sus salidas abiertas en el
//    dispositivo. Sin ella, el solo es el de siempre (en sitio).
// Funciones puras sobre el modelo de sesión; las usa AudioHost y (parte b) el motor para validar órdenes y publicar el
// estado. No es API pública: vive en core/src.

#include "backlinedsp/Ids.h"
#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/session/SessionModel.h"

#include <cstdint>
#include <span>
#include <vector>

namespace backlinedsp
{
/// Punto de la toma de los solos de canal y de bus. @thread any @owner valor @blocking rt
enum class ListenPoint : std::uint8_t
{
    Pfl, ///< el pre del canal: después de su cadena, antes del fader y del mute (E2: por defecto)
    Afl  ///< el trim del canal: después del fader y del mute
};

/// Nivel con el que nace la escucha al designarla (protección de oídos). @thread any
inline constexpr float kListenDefaultLevelDb = -10.0f;

/// Como mucho dos salidas físicas: una (mono, E4) o un par. @thread any
inline constexpr std::size_t kMaxListenOutputs = 2;

/// Escucha designada: estado de ejecución del host (la sesión la guarda la parte b). @thread main @owner valor
/// @blocking no
struct ListenConfig
{
    std::vector<int> outputs; ///< salidas físicas desde 1; vacío = sin escucha
    ListenPoint point = ListenPoint::Pfl;
    float levelDb =
        kListenDefaultLevelDb; ///< nivel de la escucha (control de host: tope +6 dB, −60 o menos = silencio)

    /// ¿Hay escucha designada? @thread any @owner valor @blocking rt
    [[nodiscard]] bool designated() const noexcept
    {
        return !outputs.empty();
    }

    friend bool operator==(const ListenConfig&, const ListenConfig&) = default;
};

/// Disponibilidad de la escucha. @thread any @owner valor @blocking rt
enum class ListenState : std::uint8_t
{
    None,            ///< sin escucha designada
    Ok,              ///< disponible: los solos suenan por la escucha
    Invalid,         ///< salidas mal formadas (más de dos, < 1 o repetidas)
    Overlap,         ///< alguna salida de escucha es la salida de algún canal o bus de la sesión
    MissingChannels, ///< alguna salida de escucha no está abierta en el dispositivo
    NoDevice         ///< no hay dispositivo abierto
};

/// Texto de ListenState: "none", "ok", "invalid", "overlap", "missingChannels", "noDevice".
/// @thread any @owner valor @blocking rt
const char* toString(ListenState state) noexcept;

/// Por dónde suenan los solos. @thread any @owner valor @blocking rt
enum class SoloRouting : std::uint8_t
{
    InPlace, ///< sin escucha disponible: como siempre, callan en la PA los demás canales de entrada
    Listen   ///< escucha disponible: tomas hacia la escucha; la PA no cambia
};

/// Texto de SoloRouting: "inPlace", "listen". @thread any @owner valor @blocking rt
const char* toString(SoloRouting routing) noexcept;

/// Disponibilidad de la escucha y su motivo. @thread main @owner valor @blocking no
struct ListenStatus
{
    ListenState state = ListenState::None;
    std::vector<ChannelId> overlapping; ///< Overlap: canales cuya salida coincide con la escucha, en orden de sesión
    std::vector<int> missing;           ///< MissingChannels: salidas de escucha que no están abiertas, en orden

    friend bool operator==(const ListenStatus&, const ListenStatus&) = default;
};

/// ¿Son válidas como salidas de escucha? (1 o 2, cada una >= 1, sin repetir). Vacío no es válido (es «sin escucha»).
/// Pura. @thread any @owner valor @blocking no
[[nodiscard]] bool isValidListenOutputs(std::span<const int> outputs) noexcept;

/// Canales y buses de la sesión cuya salida física coincide con alguna de `outputs`, en orden de sesión (para rechazar
/// con `routing.listenOverlap` en la parte b). Pura. @thread any @owner devuelve una copia @blocking no
[[nodiscard]] std::vector<ChannelId> listenOverlap(const SessionModel& session, std::span<const int> outputs);

/// Salidas físicas 1..deviceOutputs que no usa ningún canal ni bus: las que se pueden ofrecer como escucha.
/// Pura. @thread any @owner devuelve una copia @blocking no
[[nodiscard]] std::vector<int> freeListenOutputs(const SessionModel& session, int deviceOutputs);

/// Disponibilidad de `config` con esta sesión y el dispositivo: sin designar -> None; mal formada -> Invalid; sin
/// dispositivo abierto -> NoDevice; solape -> Overlap; salidas que no están en `openedOutputs` -> MissingChannels; si
/// no, Ok. Pura. @thread any @owner devuelve una copia @blocking no
[[nodiscard]] ListenStatus listenAvailability(const ListenConfig& config, const SessionModel& session, bool deviceOpen,
                                              std::span<const int> openedOutputs);

/// NodeId de la toma de `source` hacia la escucha (NodeSpace::Listen). @thread any @owner valor @blocking rt
[[nodiscard]] constexpr NodeId listenTapId(ChannelId source) noexcept
{
    return makeNodeId(NodeSpace::Listen, source.value);
}

/// ¿Es un nodo de la escucha (una toma o un nodo derivado del canal kListenChannelId)? Para quitarla de lo que se
/// publica (latencia). @thread any @owner valor @blocking rt
[[nodiscard]] bool isListenNodeId(NodeId node) noexcept;

/// Añade a `rack` el bus de escucha (un Bus kListenChannelId al final, con `config.outputs`, ancho = número de salidas,
/// sin cadena ni envíos, ganancia = nivel) y una toma por cada canal de `soloed` que esté en `rack` y activo (desde su
/// pre con PFL o su trim con AFL). Sin ninguna toma no añade nada (el grafo queda como sin escucha). Devuelve los
/// canales con toma, en el orden de `rack`. No comprueba la disponibilidad (es cosa de quien llama).
/// Pura. @thread any @owner devuelve una copia @blocking no
std::vector<ChannelId> addListenToLayout(RackLayout& rack, const ListenConfig& config,
                                         std::span<const ChannelId> soloed);
} // namespace backlinedsp
