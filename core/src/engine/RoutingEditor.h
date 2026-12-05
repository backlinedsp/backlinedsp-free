#pragma once

// Edición del routing libre de la sesión por comandos del protocolo (WS-025, ADR-0006): conexiones, nodos propios,
// envíos, buses y vuelta a forma lineal. Valida, detecta ciclos sobre describeRack() de toda la sesión y deja el modelo
// intacto si falla. No toca el grafo de audio (eso lo conecta WS-011 c). Todo corre en main. No es API pública: vive en
// core/src.

#include "engine/SessionEditor.h"

namespace backlinedsp
{
/// Color por defecto de un canal nuevo según su número. @thread any @owner valor @blocking no
const char* defaultChannelColor(std::uint32_t channelNumber) noexcept;

// WS-164: hasCycle() vive ahora en backlinedsp/graph/Rack.h (lo usa también la lectura de sesiones).

/// Quita de toda la sesión las conexiones de routing que nombran a `plugin`, reconectando sus orígenes con sus destinos
/// para no cortar la señal; con `removeSends` también los envíos a su key. WS-164: los envíos que tomaban de `plugin`
/// vuelven a su toma clásica (conservan `pre`). @thread main
void purgePluginRouting(SessionModel& session, PluginId plugin, bool removeSends);

/// Quita de toda la sesión los envíos hacia el bus `channel` y las conexiones que toman su entrada. WS-164 (D8): los
/// canales que salían por él (`outBus`) pasan a `heirOutBus` (el `outBus` que tenía el bus borrado; inválido = ninguno)
/// y, si no tenían salidas físicas, a `heirOut` (las suyas). Se llama con el canal ya quitado de la sesión.
/// @thread main @owner modifica la sesión @blocking no
void purgeChannelRouting(SessionModel& session, ChannelId channel, const std::vector<int>& heirOut,
                         ChannelId heirOutBus);

/// WS-164: los envíos de `channel` cuya toma (`from`) es `tap` vuelven a la toma clásica (conservan `pre`). Se usa al
/// quitar el plugin o el nodo de una toma. @thread main @owner modifica el canal @blocking no
void resetSendTaps(ChannelModel& channel, const Endpoint& tap);

/// WS-025 (b): si el canal tiene routing explícito y éste es una cadena (`classifyChannel` = lineal), lo devuelve a
/// forma lineal para poder insertar o copiar un plugin en un slot sin dejarlo sin conectar. Un grafo de verdad
/// (ramas, nodos propios, key por routing) no se toca. Devuelve true si cambió algo. @thread main
/// @owner modifica el canal @blocking no
bool normalizeToLinearIfChain(ChannelModel& channel, const SessionModel& session);

class RoutingEditor
{
public:
    RoutingEditor(SessionModel& session, const EditionLimits& limits) : s_(session), limits_(limits)
    {
    }

    /// @thread main @owner modifica la sesión @blocking no
    EditOutcome connect(const RoutingConnect& command);
    EditOutcome disconnect(const RoutingDisconnect& command);
    EditOutcome addNode(const RoutingAddNode& command);
    EditOutcome removeNode(const RoutingRemoveNode& command);
    EditOutcome addSend(const SendAdd& command);
    EditOutcome removeSend(const SendRemove& command);
    EditOutcome setSend(const SendSet& command);
    EditOutcome addBus(const ChannelAddBus& command);
    EditOutcome toLinear(const RoutingToLinear& command);

    /// WS-165: ¿puede el canal `channel` salir al bus `target` (`channel.set {outBus}`)? nullopt = sí. `target`
    /// inválido = quitar la salida a bus (siempre se puede, salvo canal inexistente o fuera de la edición). No modifica
    /// la sesión: quien llama asigna `outBus` después de validar el resto de la orden. Errores: `notFound.channel`,
    /// `routing.badEndpoint` (no es un bus), `limit.channels` (canal o bus fuera de la edición) y `routing.cycle`.
    /// @thread main @owner valor @blocking no
    std::optional<EditOutcome> validateOutBus(ChannelId channel, ChannelId target) const;

private:
    /// WS-161: destino de un envío (send.add y send.set {to}): exactamente uno, un bus que existe o una key válida.
    /// nullopt = válido. @thread main @owner valor @blocking no
    std::optional<EditOutcome> checkSendTarget(ChannelId toBus, PluginId toSidechain) const;

    SessionModel& s_;
    EditionLimits limits_; ///< por valor (igual que SessionEditor): nunca una referencia a un temporal
};
} // namespace backlinedsp
