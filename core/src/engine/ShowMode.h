#pragma once

// Política del modo SHOW en el motor (WS-025): qué comandos del protocolo se rechazan con `show.locked`. Espeja la
// lista de core/ui/.../ShowModePolicy.h (WS-036): routing, carga de plugins, canales, dispositivo y borrado o
// actualización de snapshots, la tecla de un snapshot y `session.new`/`session.load` (WS-127). Tampoco se puede cambiar
// el control externo (WS-062; control.devices y control.learn.cancel siguen), ni lanzar la medida de loopback (WS-054).
// Los controles continuos (parámetros, bypass, mute, ganancias, recall, guardar un snapshot nuevo) siguen operativos.
// WS-161: `send.set` con `to` (cambiar el destino de un envío) y `channel.addBus` con `plugin`/`sendFrom` también se
// bloquean. WS-165: `channel.set` con `outBus` o `busRole` y `send.set` con `from` (también `from: null`) cambian el
// routing y se bloquean; `send.add` y `channel.addBus` (con `busRole`/`outFrom`) ya lo estaban. WS-211: `channel.set`
// con `inputGainDb` es mezcla, como el fader, y NO se bloquea (sólo `in`/`out`/`outBus`/`busRole`; WS-215: un
// `chainOutGainDb` retirado tampoco: se ignora con aviso).
// WS-252 (b, E5): `listen.set` con `out` y `listen.clear` cambian por dónde suenan los solos y se bloquean; el punto y
// el nivel de la escucha (`listen.set` sin `out`) son mezcla y NO se bloquean.
// El botón de pánico
// (`panic.set`, WS-050) nunca se bloquea: existe justo para el directo. Pura; no es API pública: vive en core/src.

#include "backlinedsp/protocol/Commands.h"

#include <type_traits>
#include <variant>

namespace backlinedsp
{
/// ¿Bloquea el modo SHOW este comando? @thread any @owner valor @blocking no
[[nodiscard]] inline bool isLockedByShowMode(const Command& command) noexcept
{
    return std::visit(
        [](const auto& c) noexcept -> bool
        {
            using T = std::decay_t<decltype(c)>;
            if constexpr (std::is_same_v<T, ChannelSet>)
                // asignar entradas o salidas físicas es routing; WS-165: la salida a bus y el papel del bus también
                return c.in.has_value() || c.out.has_value() || c.outBus.has_value() || c.busRole.has_value();
            else if constexpr (std::is_same_v<T, ListenSet>)
                return c.out.has_value();
            else if constexpr (std::is_same_v<T, SendSet>)
                // ganancia y mute son control continuo; pre/post, destino y (WS-165) toma no
                return c.pre.has_value() || c.hasTarget() || c.from.has_value();
            else
                return std::is_same_v<T, PluginLoad> || std::is_same_v<T, PluginCopy> ||
                       std::is_same_v<T, PluginRemove> || std::is_same_v<T, PluginMove> ||
                       std::is_same_v<T, PluginReplace> || std::is_same_v<T, ChannelAdd> ||
                       std::is_same_v<T, ChannelAddBus> || std::is_same_v<T, ChannelRemove> ||
                       std::is_same_v<T, ChannelMove> || std::is_same_v<T, AudioSetDevice> ||
                       std::is_same_v<T, SnapshotUpdate> || std::is_same_v<T, SnapshotDelete> ||
                       std::is_same_v<T, RoutingConnect> || std::is_same_v<T, RoutingDisconnect> ||
                       std::is_same_v<T, RoutingAddNode> || std::is_same_v<T, RoutingRemoveNode> ||
                       std::is_same_v<T, SendAdd> || std::is_same_v<T, SendRemove> ||
                       std::is_same_v<T, RoutingToLinear> || std::is_same_v<T, ListenClear> ||
                       std::is_same_v<T, ChainImportRfx> || // WS-038: importar una cadena carga plugins
                       std::is_same_v<T, SessionSet> || // WS-048: el presupuesto de latencia no cambia durante un show
                       // WS-062: el dispositivo MIDI, el OSC y el mapa de bindings no cambian durante un show
                       std::is_same_v<T, ControlSetDevice> || std::is_same_v<T, ControlSetOsc> ||
                       std::is_same_v<T, ControlBindingAdd> || std::is_same_v<T, ControlBindingUpdate> ||
                       std::is_same_v<T, ControlBindingRemove> || std::is_same_v<T, ControlLearnStart> ||
                       // WS-054: la medida de loopback emite un impulso por una salida (cancelarla sí se puede)
                       std::is_same_v<T, AudioLoopbackStart> ||
                       // WS-127 (ADR-0012, el motor es la barrera): cambiar la tecla de un snapshot o toda la sesión
                       // (nueva o cargada) no se hace en pleno show. `session.save` sigue permitida.
                       std::is_same_v<T, SnapshotSetKeyTrigger> || std::is_same_v<T, SessionNew> ||
                       std::is_same_v<T, SessionLoad> ||
                       // WS-249 (a): volver a la versión guardada carga otra sesión; las recientes sólo tocan la lista
                       std::is_same_v<T, SessionRevert>;
        },
        command);
}
} // namespace backlinedsp
