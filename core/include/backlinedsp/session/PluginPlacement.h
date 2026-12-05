#pragma once

// Colocación de un plugin nuevo en el routing de un canal y retirada de uno existente (WS-202, ADR-0013 anexo A).
// Son funciones puras sobre el modelo de sesión: las usan el editor del motor (`plugin.load {place}`, `plugin.copy`,
// `plugin.remove`) y, en WS-203, el motor simulado de la interfaz. No tocan el audio ni el grafo.

#include "backlinedsp/Ids.h"
#include "backlinedsp/protocol/Messages.h"
#include "backlinedsp/session/SessionModel.h"

#include <cstdint>
#include <optional>

namespace backlinedsp
{
/// Dónde colocar un plugin nuevo (`place` de `plugin.load`). @thread any @owner valor @blocking no
struct PluginPlace
{
    enum class Kind : std::uint8_t
    {
        BeforeFader, ///< sin `place`: lo que entraba en `pre` por el puerto principal pasa por el plugin nuevo
        After,       ///< en serie tras `anchor` (`in`, `plN` o `ndN`)
        ParallelWith ///< rama en paralelo de `anchor` (un `plN`); el motor crea la unión si hace falta
    };

    Kind kind = Kind::BeforeFader;
    Endpoint anchor; ///< ignorado con BeforeFader

    friend constexpr bool operator==(const PluginPlace&, const PluginPlace&) noexcept = default;
};

/// Resultado de placePlugin(). @thread any @owner valor @blocking no
struct PlacementResult
{
    std::optional<ErrorInfo> error; ///< sin valor = colocado
    /// ParallelWith: la unión donde confluyen las dos ramas (un nodo `ndN` o `pre`). Vacío en los demás casos.
    std::optional<Endpoint> join;

    [[nodiscard]] bool ok() const noexcept
    {
        return !error.has_value();
    }
};

/// Conecta `plugin` (que debe estar ya en `session.plugins` y en `channel.chain`) según `place`. Si hace falta crea el
/// nodo Sum de la unión (con `session.nextId.nd`). Canal lineal: BeforeFader no cambia nada (la posición en la cadena
/// la fijó el llamante), After recoloca `plugin` en `channel.chain` justo tras el ancla y el canal sigue lineal, y
/// ParallelWith lo pasa a forma libre. Canal libre: ver ADR-0013 anexo A. Errores: `notFound.node` (plugin o nodo
/// inexistente), `routing.badEndpoint` (ancla de otro canal, `pre`, `trim`, `plN` sin fuente o sin destino principal).
/// Atómica: si falla, ni `session` ni `channel` cambian. Pura. @thread main @owner modifica `session` y `channel`
/// @blocking no
PlacementResult placePlugin(SessionModel& session, ChannelModel& channel, PluginId plugin, const PluginPlace& place);

/// Quita del routing del canal las conexiones de `plugin` (no lo borra de `chain`). Es sustituirlo por un cable (cada
/// entrada principal pasa a sus destinos), salvo cuando eso sumaría la misma señal dos veces: si el destino es una
/// unión (un Sum o `pre`) que, sin contar el plugin, ya recibe por otra entrada algo derivado de esa fuente por un
/// camino que no pasa por el plugin (una rama hermana), se omite el puente. La unión que queda con una sola entrada se
/// deshace (su entrada pasa a sus destinos) y la que queda sin entradas también, salvo que de ella salga un cable de
/// key o que un envío del canal tome de ella (`from`, WS-164). No toca las tomas que nombran a `plugin` (eso lo hace
/// quien lo quita). Canal lineal: no hace nada. Pura. @thread main @owner modifica `channel` @blocking no
void unlinkPlugin(ChannelModel& channel, PluginId plugin);

/// Resultado de `removeHostNodeBridged`.
enum class NodeRemoval
{
    Removed,     ///< nodo quitado
    NotFound,    ///< el canal no tiene ese nodo propio
    HasBranches, ///< recibe dos o más entradas: no se toca nada
};

/// WS-217 (D2): quita un nodo propio (unión o Send heredado) sustituyéndolo por un cable, como `unlinkPlugin` con un
/// plugin: su única entrada pasa a sus destinos (con el puerto de cada cable de salida) salvo que eso sume la misma
/// señal dos veces; con cero entradas se quita con sus cables. Con dos o más entradas no cambia nada y devuelve
/// `HasBranches`. Los envíos que tomaban del nodo vuelven a su toma clásica. Pura. @thread main @owner modifica
/// `channel` @blocking no
NodeRemoval removeHostNodeBridged(ChannelModel& channel, NodeId node);
} // namespace backlinedsp
