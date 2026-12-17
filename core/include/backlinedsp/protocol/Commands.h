#pragma once

// Comandos cliente -> motor (docs/protocol.md, "Comandos"). Cada comando es una intención que el motor valida
// (límites de edición, modo show) y confirma: primero los `delta` que provoca y después un `result` con el mismo `id`.
// La UI sólo pinta lo confirmado (ADR-0003). `nodeId` es el PluginId en v1 ("pl3").

#include "backlinedsp/Ids.h"
#include "backlinedsp/audio/AudioDevice.h"
#include "backlinedsp/audio/Meters.h"
#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/params/ParamTypes.h"
#include "backlinedsp/plugins/PluginEditor.h"
#include "backlinedsp/plugins/PluginTypes.h"
#include "backlinedsp/session/PluginPlacement.h"
#include "backlinedsp/session/SessionModel.h"
#include "backlinedsp/snapshots/Snapshot.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

namespace backlinedsp
{
/// `param.set`: valor normalizado 0..1. @thread any @owner valor @blocking no
struct ParamSet
{
    static constexpr std::string_view type = "param.set";
    PluginId nodeId;
    ParamId paramId;
    float value = 0.0f;
};

/// `param.gesture`: inicio o fin de arrastre de un control. @thread any @owner valor @blocking no
struct ParamGesture
{
    static constexpr std::string_view type = "param.gesture";
    PluginId nodeId;
    ParamId paramId;
    GesturePhase phase = GesturePhase::Begin;
};

/// `plugin.load`: instancia un plugin del catálogo en un canal; responde con {"nodeId"} cuando ya suena (y con
/// "joinId" si `place` es `parallelWith`). @thread any @owner valor @blocking no
struct PluginLoad
{
    static constexpr std::string_view type = "plugin.load";
    ChannelId channelId;
    std::optional<int> slot; ///< posición en la cadena desde 0; sin valor = al final
    PluginRef ref;           ///< basta con format + uid
    /// WS-202 (ADR-0013 anexo A): `{"after": ...}` o `{"parallelWith": ...}`; excluyente con `slot`. Sin valor, el
    /// plugin entra antes del fader si el canal tiene ramas.
    std::optional<PluginPlace> place;
};

/// `plugin.remove`. @thread any @owner valor @blocking no
struct PluginRemove
{
    static constexpr std::string_view type = "plugin.remove";
    PluginId nodeId;
};

/// `plugin.move`: a otro slot del mismo canal o de otro. @thread any @owner valor @blocking no
struct PluginMove
{
    static constexpr std::string_view type = "plugin.move";
    PluginId nodeId;
    ChannelId channelId;
    int slot = 0;
};

/// `plugin.bypass`: bypass de host con PDC. @thread any @owner valor @blocking no
struct PluginBypass
{
    static constexpr std::string_view type = "plugin.bypass";
    PluginId nodeId;
    bool bypass = false;
};

/// `plugin.replace`: sustituye la instancia (p. ej. un plugin faltante) conservando id y posición.
/// @thread any @owner valor @blocking no
struct PluginReplace
{
    static constexpr std::string_view type = "plugin.replace";
    PluginId nodeId;
    PluginRef ref;
};

/// `plugin.rename`: etiqueta visible del slot. @thread any @owner valor @blocking no
struct PluginRename
{
    static constexpr std::string_view type = "plugin.rename";
    PluginId nodeId;
    std::string label;
};

/// `editor.open`: crea, coloca y muestra la ventana del editor en el motor (ADR-0003 §a). Si focus.bringToFront, la
/// UI ya llamó a AllowSetForegroundWindow(pid del motor) en el manejador del clic. Responde {"foreground"} y, para la
/// UI local en Windows, {"window"} (WS-086 b). `frame` ("native" o "none") va en `placement.frame` y sólo cuenta al
/// crear la ventana. WS-115: `fit` ("auto" por defecto o "none") y `maxScale` (0,5-2, 1 por defecto) van en
/// `placement.fit` y `placement.maxScale`. WS-123: `ownerWindow` (HWND de la ventana de la app, sólo UI local en
/// Windows) va en `focus.ownerWindow`: la ventana del editor nace con ese dueño. @thread any @owner valor @blocking no
struct EditorOpen
{
    static constexpr std::string_view type = "editor.open";
    PluginId nodeId;
    EditorPlacement placement;
    EditorFocus focus;
};

/// `editor.show`: vuelve a mostrar un editor oculto; responde {"foreground"}. Con `placement` (`bounds`, `display`,
/// `fullscreen`, WS-063) recoloca antes la ventana, aunque ya esté visible; `fit` y `maxScale` (WS-115) sólo cuentan
/// con `placement`. WS-123: `ownerWindow` (en `focus.ownerWindow`) se aplica sólo si la ventana está oculta.
/// @thread any @owner valor @blocking no
struct EditorShow
{
    static constexpr std::string_view type = "editor.show";
    PluginId nodeId;
    EditorFocus focus;
    std::optional<EditorPlacement> placement;
};

/// `editor.hide`: oculta sin destruir (no libera memoria). @thread any @owner valor @blocking no
struct EditorHide
{
    static constexpr std::string_view type = "editor.hide";
    PluginId nodeId;
};

/// `editor.close`: destruye la ventana y libera la memoria del editor. @thread any @owner valor @blocking no
struct EditorClose
{
    static constexpr std::string_view type = "editor.close";
    PluginId nodeId;
};

// --- WS-086 (b) ---
/// `plugin.thumbnail`: miniatura del editor del plugin (ADR-0009, anexo B). Lleva exactamente uno de `nodeId` (la de
/// esa instancia o, si no tiene, la de catálogo de su tipo) o `ref` (`format` + `uid`: la de catálogo). Responde con
/// `{thumbnailRevision, width, height, source, mime, data}` (JPEG en base64, de ancho <= maxWidth). Con `refresh` y el
/// editor visible captura antes de responder; nunca abre un editor. Errores: `notFound.node`, `notFound.plugin`,
/// `plugin.noThumbnail`; el códec da `protocol.badMessage` con los dos campos clave, ninguno o maxWidth fuera de
/// 32..1280. Sólo lee: vale en modo SHOW. @thread any @owner valor @blocking no
struct PluginThumbnail
{
    static constexpr std::string_view type = "plugin.thumbnail";
    std::optional<PluginId> nodeId;
    std::optional<PluginRef> ref; ///< basta con format + uid
    int maxWidth = 320;
    bool refresh = false;
};
// --- fin WS-086 (b) ---

/// `snapshot.save`: captura un snapshot nuevo al final de la lista; responde con {"snapshotId"}.
/// @thread any @owner valor @blocking no
struct SnapshotSave
{
    static constexpr std::string_view type = "snapshot.save";
    std::string name;
};

/// `snapshot.update`: sobrescribe un snapshot con el estado actual. @thread any @owner valor @blocking no
struct SnapshotUpdate
{
    static constexpr std::string_view type = "snapshot.update";
    SnapshotId snapshotId;
};

/// `snapshot.recall`: recall total atómico. @thread any @owner valor @blocking no
struct SnapshotRecall
{
    static constexpr std::string_view type = "snapshot.recall";
    SnapshotId snapshotId;
};

/// `snapshot.delete`. @thread any @owner valor @blocking no
struct SnapshotDelete
{
    static constexpr std::string_view type = "snapshot.delete";
    SnapshotId snapshotId;
};

/// `snapshot.rename`. @thread any @owner valor @blocking no
struct SnapshotRename
{
    static constexpr std::string_view type = "snapshot.rename";
    SnapshotId snapshotId;
    std::string name;
};

/// `snapshot.move`: nueva posición en la lista, desde 0. @thread any @owner valor @blocking no
struct SnapshotMove
{
    static constexpr std::string_view type = "snapshot.move";
    SnapshotId snapshotId;
    int index = 0;
};

/// `snapshot.setTrigger`: asigna o quita (sin valor) el Program Change. @thread any @owner valor @blocking no
struct SnapshotSetTrigger
{
    static constexpr std::string_view type = "snapshot.setTrigger";
    SnapshotId snapshotId;
    std::optional<MidiProgramChange> midi;
};

/// `channel.add`: responde con {"channelId"}; falla con `limit.channels` si no cabe.
/// @thread any @owner valor @blocking no
struct ChannelAdd
{
    static constexpr std::string_view type = "channel.add";
    std::string name;
    std::vector<int> in;
    std::vector<int> out;
};

/// `channel.remove`. @thread any @owner valor @blocking no
struct ChannelRemove
{
    static constexpr std::string_view type = "channel.remove";
    ChannelId channelId;
};

/// `channel.move` (WS-135, ADR-0012 anexo A): lleva el canal (o bus) a `index` de `session.channels` (0 = primero).
/// Sólo cambia el orden de presentación. @thread any @owner valor @blocking no
struct ChannelMove
{
    static constexpr std::string_view type = "channel.move";
    ChannelId channelId;
    int index = 0;
};

/// `channel.set`: cambio parcial; sólo se aplican los campos presentes. @thread any @owner valor @blocking no
struct ChannelSet
{
    static constexpr std::string_view type = "channel.set";
    ChannelId channelId;
    std::optional<float> gainDb;
    std::optional<bool> mute;
    std::optional<std::string> name;
    std::optional<std::string> color;
    std::optional<std::vector<int>> in;
    std::optional<std::vector<int>> out;
    /// WS-165 (ADR-0013 dec. 6): salida del canal a un bus (como un subgrupo de mesa), a la vez que `out` si viene en
    /// la misma orden. Sin valor = no cambia; con `ChannelId{}` ("outBus": null) = quitar la salida a bus. Bloqueado
    /// por SHOW.
    std::optional<ChannelId> outBus;
    /// WS-165 (ADR-0013 dec. 7): papel del bus (sólo en un canal Bus; si no, `protocol.badMessage`). Bloqueado por
    /// SHOW.
    std::optional<BusRole> busRole;
    /// WS-211 (ADR-0017): ganancia de entrada del canal (antes del primer plugin), en dB, de −24 a +12 (sin suelo de
    /// silencio). Fuera de rango, NaN o infinito: `protocol.badMessage` y la orden no cambia nada. Es mezcla, como el
    /// fader: NO la bloquea SHOW.
    std::optional<float> inputGainDb;
    /// WS-215: la orden traía `chainOutGainDb` (no nulo), la ganancia de salida de la cadena que se retiró. El motor
    /// la ignora, valga lo que valga, y avisa con el `notice` `channel.chainOutGainRetired`; el resto de la orden se
    /// aplica igual (un cliente antiguo no se rompe).
    bool retiredChainOutGainDb = false;
};

/// `session.new`. `name` (WS-348, opcional): el nombre de la sesión sin guardar (el cliente manda «Sin título» en su
/// idioma). Vacío o sólo espacios = «Sin título» como siempre; el motor recorta los espacios, cambia los
/// caracteres de control por espacios y limita la longitud a 200 bytes. @thread any @owner valor @blocking no
struct SessionNew
{
    static constexpr std::string_view type = "session.new";
    std::string name;
};

/// `session.load`: ruta absoluta UTF-8 en la máquina del motor. @thread any @owner valor @blocking no
struct SessionLoad
{
    static constexpr std::string_view type = "session.load";
    std::string path;
};

/// `session.save`: sin ruta = guardar; con ruta = guardar como. @thread any @owner valor @blocking no
struct SessionSave
{
    static constexpr std::string_view type = "session.save";
    std::optional<std::string> path;
};

/// `audio.listDevices`: responde con backends y dispositivos. WS-022: por backend, nombres de entradas y salidas sin
/// cargar drivers; con `detail`, cada dispositivo descrito (en segundo plano: el `result` llega al terminar).
/// @thread any @owner valor @blocking no
struct AudioListDevices
{
    static constexpr std::string_view type = "audio.listDevices";
    std::string backend; ///< WS-022: vacío = todos
    bool detail = false; ///< WS-022: describir cada dispositivo (canales, tasas, buffers)
};

/// `audio.setDevice`: reabre el dispositivo (corta el audio un instante). @thread any @owner valor @blocking no
struct AudioSetDevice
{
    static constexpr std::string_view type = "audio.setDevice";
    AudioDeviceSetup setup;
};

/// `audio.describeDevice` (WS-022): canales, tasas y buffers de un par entrada/salida sin abrir el stream; si no
/// existe en esta máquina, el del sistema con aviso. El `result` llega al terminar la sonda (como mucho
/// kProbeTimeoutMs). @thread any @owner valor @blocking no
struct AudioDescribeDevice
{
    static constexpr std::string_view type = "audio.describeDevice";
    AudioDeviceSetup setup; ///< se usan backend, inputDevice y outputDevice
};

/// `plugins.list`: responde con el catálogo. @thread any @owner valor @blocking no
struct PluginsList
{
    static constexpr std::string_view type = "plugins.list";
};

/// `plugins.scan`: escaneo en segundo plano; el progreso va en `state.full.scanner`.
/// @thread any @owner valor @blocking no
struct PluginsScan
{
    static constexpr std::string_view type = "plugins.scan";
    bool rescanAll = false;
};

/// `scanner.start` (WS-013): escaneo de plugins en un proceso aparte; el progreso va en `state.full.scanner`. Falla con
/// `engine.busy` si ya hay uno en curso. `plugins.scan` es el alias sin filtros. @thread any @owner valor @blocking no
struct ScannerStart
{
    static constexpr std::string_view type = "scanner.start";
    std::vector<PluginFormatId> formats; ///< vacío = todos los registrados
    std::vector<std::string> extraPaths; ///< carpetas además de las estándar (UTF-8)
    bool rescanAll = false;              ///< ignora la caché (no la lista negra)
};

/// `scanner.cancel`: cancela el escaneo en curso; sin escaneo no hace nada. @thread any @owner valor @blocking no
struct ScannerCancel
{
    static constexpr std::string_view type = "scanner.cancel";
};

/// `plugins.catalog` (WS-013): responde con {"plugins":[PluginDescription...]}. `plugins.list` es su alias.
/// @thread any @owner valor @blocking no
struct PluginsCatalog
{
    static constexpr std::string_view type = "plugins.catalog";
};

/// `meters.subscribe`: lo atiende el servidor, no el motor. @thread any @owner valor @blocking no
struct MetersSubscribe
{
    static constexpr std::string_view type = "meters.subscribe";
    int rateHz = kMeterRateHz;
    /// vacío = los cuatro puntos clásicos (in, out, channel, plugin). WS-211: el de etapa (`channelIn`) se mide bajo
    /// demanda y sólo se envía si se pide aquí de forma explícita. WS-215: `chainOut` se acepta
    /// (MeterPoint::RetiredChainOutput) y nunca trae datos.
    std::vector<MeterPoint> points;
};

/// `meters.unsubscribe`: lo atiende el servidor. @thread any @owner valor @blocking no
struct MetersUnsubscribe
{
    static constexpr std::string_view type = "meters.unsubscribe";
};

/// `state.get`: pide un `state.full` (p. ej. tras un salto de revisión); lo atiende el servidor.
/// @thread any @owner valor @blocking no
struct StateGet
{
    static constexpr std::string_view type = "state.get";
};

/// `engine.shutdown`: guarda si se pide, libera el dispositivo y termina el motor (ADR-0003 §b).
/// @thread any @owner valor @blocking no
struct EngineShutdown
{
    static constexpr std::string_view type = "engine.shutdown";
    bool save = true;
    /// WS-198: sólo parar si no queda otra interfaz de escritorio conectada; si queda, el motor contesta ok con
    /// `data.kept = true` y sigue (varias ventanas: cerrar una no apaga el motor de la otra). Sin el campo = parar.
    bool onlyIfLastUi = false;
};

/// `routing.connect` (WS-025): une la salida de `from` con el puerto `port` de `to` en el routing del canal; un canal
/// lineal pasa antes a forma libre. Extremos como en la sesión ("in", "pre", "trim", "chN.in", "plN", "ndN"). Falla con
/// `routing.cycle`, `routing.noSidechain`, `routing.badEndpoint` o `notFound.endpoint`; repetir una conexión no hace
/// nada. Bloqueado por el modo SHOW. @thread any @owner valor @blocking no
struct RoutingConnect
{
    static constexpr std::string_view type = "routing.connect";
    ChannelId channelId;
    Endpoint from;
    Endpoint to;
    InputPort port = InputPort::Main;
};

/// `routing.disconnect` (WS-025): quita una conexión; `notFound.connection` si no existe. No se puede quitar la última
/// de un canal libre (un routing vacío significa forma lineal): `routing.badEndpoint`. Bloqueado por el modo SHOW.
/// @thread any @owner valor @blocking no
struct RoutingDisconnect
{
    static constexpr std::string_view type = "routing.disconnect";
    ChannelId channelId;
    Endpoint from;
    Endpoint to;
    InputPort port = InputPort::Main;
};

/// `routing.addNode` (WS-025): añade un nodo propio al canal y lo pasa a forma libre; responde con {"nodeId": "nd5"}.
/// Bloqueado por el modo SHOW. @thread any @owner valor @blocking no
struct RoutingAddNode
{
    static constexpr std::string_view type = "routing.addNode";
    ChannelId channelId;
    HostNodeKind kind = HostNodeKind::Sum; ///< en v1 sólo "sum"
};

/// `routing.removeNode` (WS-025): quita un nodo propio y las conexiones que lo tocan. Bloqueado por el modo SHOW.
/// @thread any @owner valor @blocking no
struct RoutingRemoveNode
{
    static constexpr std::string_view type = "routing.removeNode";
    ChannelId channelId;
    NodeId nodeId;
};

/// `send.add` (WS-025): envío del canal a un bus (`toBus`) o a la key de un plugin (`toSidechain`), exactamente uno
/// válido; responde con {"nodeId": "nd7"}. `routing.cycle` / `routing.noSidechain` si no cabe. Bloqueado por el modo
/// SHOW. WS-161: `gainDb` y `mute` iniciales opcionales (sin ellos nace a 0 dB y abierto, como siempre): el envío
/// nace ya con su nivel, sin pasar por 0 dB. `gainDb` no finito -> `protocol.badMessage`.
/// @thread any @owner valor @blocking no
struct SendAdd
{
    static constexpr std::string_view type = "send.add";
    ChannelId channelId;
    ChannelId toBus;
    PluginId toSidechain;
    bool pre = false;            ///< true: sale del pre (antes del trim)
    std::optional<float> gainDb; ///< WS-161: nivel inicial
    std::optional<bool> mute;    ///< WS-161: mute inicial
    /// WS-165 (ADR-0013 dec. 6, D2): de dónde toma la señal el envío. `In`, `Plugin` o `Node` (Sum) del propio canal =
    /// toma intermedia; `Pre` / `Trim` = toma clásica (el motor los normaliza a `pre` true / false y no guarda `from`);
    /// `OtherIn` del propio canal = `In`. Sin valor = la toma clásica que diga `pre`.
    std::optional<Endpoint> from;
};

/// `send.remove` (WS-025). Bloqueado por el modo SHOW. @thread any @owner valor @blocking no
struct SendRemove
{
    static constexpr std::string_view type = "send.remove";
    ChannelId channelId;
    NodeId nodeId;
};

/// `send.set` (WS-025): ganancia y mute son control continuo y valen en modo SHOW; cambiar `pre` altera el grafo y se
/// bloquea. WS-161: `toBus`/`toSidechain` (exactamente uno válido; ambos inválidos = el destino no cambia) cambian el
/// destino conservando `nodeId`, nivel, mute, `pre` y los valores del envío en los snapshots; valida como `send.add`
/// (incluido el ciclo) y es estructural (bloqueado por SHOW). @thread any @owner valor @blocking no
struct SendSet
{
    static constexpr std::string_view type = "send.set";
    ChannelId channelId;
    NodeId nodeId;
    std::optional<float> gainDb;
    std::optional<bool> mute;
    std::optional<bool> pre;
    ChannelId toBus;      ///< WS-161: nuevo destino bus
    PluginId toSidechain; ///< WS-161: nuevo destino key
    /// WS-165: nueva toma, con las mismas reglas que `SendAdd::from`. Sin valor = no cambia; con valor pero vacío
    /// ("from": null) = volver a la toma clásica que diga `pre`. Cambia el grafo: bloqueado por SHOW.
    std::optional<std::optional<Endpoint>> from;

    /// ¿Trae la orden un destino nuevo? @thread any @owner valor @blocking no
    [[nodiscard]] bool hasTarget() const noexcept
    {
        return toBus.isValid() || toSidechain.isValid();
    }
};

/// WS-161: envío que `channel.addBus` crea hacia el bus nuevo, desde el canal `channelId`.
struct BusSendFrom
{
    ChannelId channelId;
    bool pre = false;
    std::optional<float> gainDb; ///< sin valor = 0 dB, como `send.add`
    std::optional<bool> mute;
};

/// `channel.addBus` (WS-025): canal Bus de 1 o 2 líneas; cuenta como canal en los límites. Responde con {"channelId"}.
/// Bloqueado por el modo SHOW. WS-161: `plugin` carga ese plugin en la cadena del bus y `sendFrom` crea un envío del
/// canal indicado hacia el bus, todo en una orden atómica (si algo falla no se crea nada); la respuesta añade
/// `pluginId` (plN) y `nodeId` (ndN del envío) si se pidieron. @thread any @owner valor @blocking no
struct ChannelAddBus
{
    static constexpr std::string_view type = "channel.addBus";
    std::string name;
    int width = 2;
    std::vector<int> out;                ///< salidas físicas desde 1; vacío = sin salida
    std::optional<PluginRef> plugin;     ///< WS-161
    std::optional<BusSendFrom> sendFrom; ///< WS-161
    /// WS-165 (ADR-0013 dec. 7): papel del bus; sin valor = "fx" (o "group" con `outFrom`).
    std::optional<BusRole> busRole;
    /// WS-165: orden compuesta «+ Nuevo grupo…»: el bus nuevo recibe la salida física (y la salida a bus) que tenía
    /// este canal, y el canal pasa a salir sólo por él (`outBus` = el bus nuevo, `out` vacío), todo en una orden
    /// atómica. Implica `busRole` "group"; `ChannelId{}` = no se usa. Incompatible con `sendFrom` y con `busRole` "fx".
    ChannelId outFrom;
};

/// `routing.toLinear` (WS-025): pasa el canal a forma lineal si su routing es una cadena; si no `routing.notLinear`.
/// Bloqueado por el modo SHOW. @thread any @owner valor @blocking no
struct RoutingToLinear
{
    static constexpr std::string_view type = "routing.toLinear";
    ChannelId channelId;
};

/// `show.set` (WS-025): activa o desactiva el modo SHOW del motor; con él activo los comandos que cambian el routing,
/// cargan plugins, cambian de dispositivo o borran/actualizan snapshots devuelven `show.locked`. El estado se publica
/// en `engine.showLocked`. @thread any @owner valor @blocking no
struct ShowSet
{
    static constexpr std::string_view type = "show.set";
    bool on = false;
};

/// `control.devices` (WS-018 b): responde con {"devices": [{"id", "name"}]} (dispositivos MIDI de entrada).
/// @thread any @owner valor @blocking no
struct ControlDevices
{
    static constexpr std::string_view type = "control.devices";
};

/// `control.setDevice`: dispositivo MIDI de entrada por id o nombre; vacío = ninguno. `control.deviceNotFound` si no
/// está en la lista. @thread any @owner valor @blocking no
struct ControlSetDevice
{
    static constexpr std::string_view type = "control.setDevice";
    std::string device;
};

/// `control.setOsc`: configuración OSC; `control.oscPortBusy` (y se conserva la anterior) si el puerto no abre.
/// @thread any @owner valor @blocking no
struct ControlSetOsc
{
    static constexpr std::string_view type = "control.setOsc";
    OscSettings osc;
};

/// `control.learn.start`: arma el MIDI learn para una acción; el siguiente mensaje MIDI crea el binding (caduca a los
/// 30 s). El estado va en `state.control.learn`. @thread any @owner valor @blocking no
struct ControlLearnStart
{
    static constexpr std::string_view type = "control.learn.start";
    ControlAction action;
    std::string label;
};

/// `control.learn.cancel`. @thread any @owner valor @blocking no
struct ControlLearnCancel
{
    static constexpr std::string_view type = "control.learn.cancel";
};

/// `control.binding.add`: responde con {"bindingId": "bd3"}; `control.invalidSource` si el origen no es válido.
/// @thread any @owner valor @blocking no
struct ControlBindingAdd
{
    static constexpr std::string_view type = "control.binding.add";
    MidiSource source;
    ControlAction action;
    std::string label;
};

/// `control.binding.update`: cambio parcial; `control.notFoundBinding` si no existe. @thread any @owner valor
/// @blocking no
struct ControlBindingUpdate
{
    static constexpr std::string_view type = "control.binding.update";
    std::uint32_t bindingId = 0;
    std::optional<MidiSource> source;
    std::optional<ControlAction> action;
    std::optional<std::string> label;
};

/// `control.binding.remove`. @thread any @owner valor @blocking no
struct ControlBindingRemove
{
    static constexpr std::string_view type = "control.binding.remove";
    std::uint32_t bindingId = 0;
};

/// `scanner.blacklist` (WS-013): responde con {"files": [{"path", "reason", "when"}]}.
/// @thread any @owner valor @blocking no
struct ScannerBlacklist
{
    static constexpr std::string_view type = "scanner.blacklist";
};

/// `scanner.unblacklist`: saca un archivo de la lista negra para reintentarlo; responde {"removed": bool}.
/// @thread any @owner valor @blocking no
struct ScannerUnblacklist
{
    static constexpr std::string_view type = "scanner.unblacklist";
    std::string path; ///< UTF-8, tal como la devolvió `scanner.blacklist`
};

// --- WS-038 ---
/// `chain.exportRfx`: escribe la cadena de un canal como `.RfxChain` de Reaper. Responde con
/// {"exported": n, "path": "...", "warnings": [...]}. @thread any @owner valor @blocking no
struct ChainExportRfx
{
    static constexpr std::string_view type = "chain.exportRfx";
    ChannelId channelId;
    std::string path;          ///< UTF-8
    bool includeState = false; ///< estado con la cabecera provisional (no verificada con Reaper)
};

/// `chain.importRfx`: añade al final de la cadena del canal los plugins de un `.RfxChain`. Responde con
/// {"imported", "missing": [], "stateNotImported": [], "substituted": [], "warnings": []}.
/// @thread any @owner valor @blocking no
struct ChainImportRfx
{
    static constexpr std::string_view type = "chain.importRfx";
    ChannelId channelId;
    std::string path;        ///< UTF-8
    std::optional<int> slot; ///< WS-099: posición de inserción en la cadena; ausente = al final
};
// --- fin WS-038 ---

// --- WS-037 ---
/// `network.set` (WS-037): abre (`lan = true`) o cierra la escucha del motor en la LAN. Con `false` sólo escucha en
/// 127.0.0.1. Cortar y reatar el puerto desconecta a todos los clientes (la UI local reconecta sola). El ajuste se
/// guarda en las preferencias del motor, no en la sesión, y se publica en `network`. No lo bloquea el modo SHOW.
/// @thread any @owner valor @blocking no
struct NetworkSet
{
    static constexpr std::string_view type = "network.set";
    bool lan = false;
};
// --- fin WS-037 ---

// --- WS-025 (b) ---
/// `channel.solo`: solo del canal. Es estado de ejecución del motor (no se guarda en la sesión) y se publica en
/// `channels.<id>.solo`; el audio lo aplica el grafo cuando exista (WS-056): silencia los demás canales sin tocar su
/// mute. Varios canales pueden estar en solo. Control continuo: no lo bloquea el modo SHOW. `notFound.channel` si el
/// canal no existe. @thread any @owner valor @blocking no
struct ChannelSolo
{
    static constexpr std::string_view type = "channel.solo";
    ChannelId channelId;
    bool solo = false;
};

/// `audio.resetXruns`: pone a cero los contadores de xruns del motor de audio. Sin motor de audio abierto responde ok
/// sin efecto, con {"applied": false}. No lo bloquea el modo SHOW. @thread any @owner valor @blocking no
struct AudioResetXruns
{
    static constexpr std::string_view type = "audio.resetXruns";
};

/// `snapshot.setColour`: color del snapshot como ARGB (la UI usa la paleta de ocho); la sesión lo guarda como
/// "#RRGGBB" y el estado lo publica así en `snapshots.<id>.color`. El canal alfa se ignora; 0 quita el color.
/// @thread any @owner valor @blocking no
struct SnapshotSetColour
{
    static constexpr std::string_view type = "snapshot.setColour";
    SnapshotId snapshotId;
    std::uint32_t argb = 0;
};

/// `snapshot.setKeyTrigger`: tecla textual del snapshot ("F1", "ctrl+1"); vacía la quita. El motor sólo la guarda (la
/// interpreta la UI); rechaza textos de más de 32 bytes o con caracteres de control. @thread any @owner valor
/// @blocking no
struct SnapshotSetKeyTrigger
{
    static constexpr std::string_view type = "snapshot.setKeyTrigger";
    SnapshotId snapshotId;
    std::string key;
};

/// `plugin.copy`: duplica un plugin (referencia, etiqueta, bypass, estado y parámetros) en un canal; responde con
/// {"nodeId"} del nuevo. Como `plugin.load`: límites de edición, canal activo y modo SHOW (bloqueado). En un canal
/// con routing explícito que sea una cadena, el canal vuelve antes a forma lineal; en un grafo el plugin queda sin
/// conectar. @thread any @owner valor @blocking no
struct PluginCopy
{
    static constexpr std::string_view type = "plugin.copy";
    PluginId nodeId;
    ChannelId channelId;
    std::optional<int> slot; ///< posición en la cadena destino desde 0; sin valor = al final
};
// --- fin WS-025 (b) ---

// --- WS-048 (a) ---
/// `session.set`: ajustes de la sesión; cambio parcial (sólo se aplican los campos presentes). Hoy sólo
/// `latencyBudgetMs`: presupuesto de latencia por canal en ms, 0 = sin presupuesto, rango 0 a 1000 (si no,
/// `protocol.badMessage`). El motor lo guarda y lo publica en `state.session.latencyBudgetMs`; no lo aplica (la UI
/// avisa). Bloqueado en modo SHOW. @thread any @owner valor @blocking no
struct SessionSet
{
    static constexpr std::string_view type = "session.set";
    std::optional<float> latencyBudgetMs;
};
// --- fin WS-048 (a) ---

// --- WS-050 (a) ---
/// `panic.set`: botón de pánico. Con `on` todos los plugins de los canales activos pasan a bypass efectivo (seco con
/// su latencia: el PDC no cambia) y los envíos a bus se silencian, con rampa de 5 ms; trim, mute y patch siguen. Es un
/// control del motor: no cambia la sesión, no la marca sucia, no entra en snapshots y `snapshot.recall` no lo quita.
/// Se publica en `engine.panic` ({on, since}) y avisa con `notice` `panic.on`/`panic.off`. Permitido en modo SHOW.
/// @thread any @owner valor @blocking no
struct PanicSet
{
    static constexpr std::string_view type = "panic.set";
    bool on = false;
};
// --- fin WS-050 (a) ---

// --- WS-051 (a) ---
/// `diagnostics.report`: informe de diagnóstico del motor (versión, sistema, dispositivo de audio, latencia, plugins,
/// escáner, avisos recientes, control, red y sesión). `format` es "markdown" o "json" (otro valor:
/// `protocol.badMessage`); con `includeNotices` false se omiten los últimos avisos. Responde con `{"format","text"}`.
/// Sólo lee: vale en modo SHOW. @thread any @owner valor @blocking no
struct DiagnosticsReport
{
    static constexpr std::string_view type = "diagnostics.report";
    std::string format = "markdown";
    bool includeNotices = true;
};

/// `diagnostics.save`: escribe el informe de forma atómica. Sin `path` va a `<datos>/diagnostics/backlinedsp-<fecha>-
/// <hora>.md` (o `.json`); con `path` debe ser absoluta (si no, `protocol.badMessage`). Responde con `{"path",
/// "bytes","format"}`; un fallo de disco da `session.io`. Vale en modo SHOW. @thread any @owner valor @blocking sí
/// (disco)
struct DiagnosticsSave
{
    static constexpr std::string_view type = "diagnostics.save";
    std::optional<std::string> path;
    std::string format = "markdown";
    bool includeNotices = true;
};
// --- fin WS-051 (a) ---

// --- WS-054 ---
/// `audio.loopback.start`: mide la latencia real con un cable de una salida física a una entrada física. El motor emite
/// un impulso (como mucho -6 dBFS) sólo por `output`, lo busca en `input` y publica el resultado en
/// `engine.audio.loopback` (`measuring` y después `done` o `noSignal`); responde al momento con `{id, output, input}`.
/// Canales físicos desde 1; sin valor = el primero abierto. Bloqueado en modo SHOW.
/// @thread any @owner valor @blocking no
struct AudioLoopbackStart
{
    static constexpr std::string_view type = "audio.loopback.start";
    std::optional<int> output;
    std::optional<int> input;
    std::optional<float> levelDb; ///< nivel del impulso, de -40 a -6 dBFS (por defecto -6)
};

/// `audio.loopback.cancel`: cancela la medida en curso (la salida vuelve al grafo con rampa); responde {"cancelled"}.
/// Nunca lo bloquea el modo SHOW. @thread any @owner valor @blocking no
struct AudioLoopbackCancel
{
    static constexpr std::string_view type = "audio.loopback.cancel";
};
// --- fin WS-054 ---

/// WS-153, `audio.xrunLog`: historial de cortes de audio y marcas (reinicio del contador, dispositivo abierto, perdido
/// o recuperado) con `seq` mayor que `sinceSeq` (0 = todo lo que queda; como mucho las 200 últimas). No cambia el
/// audio ni la sesión (no lo bloquea el modo SHOW), pero antes recoge los cortes pendientes del motor (pasan al
/// historial) y vuelca el registro a disco. Responde {entries, lastSeq, dropped, droppedEvents, since, capacity}.
/// @thread any @owner valor @blocking no
struct AudioXrunLog
{
    static constexpr std::string_view type = "audio.xrunLog";
    std::uint64_t sinceSeq = 0;
};

/// WS-159, `system.processes`: lista de procesos del sistema por consumo de CPU, para el monitor de rendimiento. Sólo
/// informa (BacklineDSP no cierra ni toca procesos ajenos) y no cambia el audio ni la sesión: vale en modo SHOW. Cada
/// petición mantiene vivo el muestreador (hilo propio, cada 2 s, que se para solo tras ~10 s sin peticiones). La
/// primera respuesta, sin dos muestras aún, trae `warmingUp: true` y la lista vacía. `top` se acota a 1-50 (15).
/// `sort` ("cpu" por defecto, o "memory") es el criterio por el que se ordena Y se recorta: `top` son los N que más
/// CPU (o memoria) usan. Responde {supported, warmingUp, sort, intervalMs, sampledAtMs, wallTimeMs, wallTime,
/// cpuTotalPercent, processes}.
/// @thread any @owner valor @blocking no
struct SystemProcesses
{
    static constexpr std::string_view type = "system.processes";
    int top = 15;
    std::string sort = "cpu"; ///< "cpu" | "memory"
};

// --- WS-219 (b2, ADR-0018) ---
/// `channel.listenInput`: «Escuchar entrada», orden momentánea. Mientras `on` está vigente el canal suena sin su cadena
/// (la entrada con su ganancia de entrada). Retención por cliente: el canal escucha mientras algún cliente la mantiene
/// y cada cliente sólo suelta la suya. `on: true` caduca a los kInputListenLeaseMs si el cliente no la renueva
/// (repitiendo la orden); un cliente que cae suelta las suyas en el acto. Es estado de ejecución del motor: no entra en
/// la sesión, ni en snapshots ni en cues, y se publica en `channels.<id>.listenInput`. Permitida con SHOW. Responde
/// {leaseMs}; errores `notFound.channel` y `channel.inputNotAudible` (la entrada no llega a la salida del canal).
/// @thread any @owner valor
/// @blocking no
struct ChannelListenInput
{
    static constexpr std::string_view type = "channel.listenInput";
    ChannelId channelId;
    bool on = false;
};
// --- fin WS-219 (b2) ---

// --- WS-220 (a) ---
/// `plugin.listenBypass`: «Escuchar sin plugin», orden momentánea. Mientras `on` está vigente el plugin se procesa como
/// si estuviera en bypass (rampa y PDC del bypass normal), SIN cambiar su `bypass` de la sesión ni ensuciarla: el
/// bypass efectivo es «guardado O alguien lo escucha». Misma retención por cliente que `channel.listenInput` (caduca a
/// los kInputListenLeaseMs sin renovar; un cliente que cae suelta la suya; se limpia al quitar o mover el plugin,
/// quitar su canal y con `session.new`/`session.load`). No entra en la sesión, ni en snapshots ni en cues; se publica
/// en `plugins.<id>.listenBypass`. Permitida con SHOW (como `plugin.bypass`). Responde {leaseMs} con `on: true`; error
/// `notFound.node` si el plugin no existe. @thread any @owner valor
/// @blocking no
struct PluginListenBypass
{
    static constexpr std::string_view type = "plugin.listenBypass";
    PluginId pluginId;
    bool on = false;
};
// --- fin WS-220 (a) ---

// --- WS-252 (b) ---
/// `listen.set`: designa o ajusta el bus de escucha por el que suenan los solos de canal y de bus (auriculares, cuña).
/// `out`: una (mono) o dos salidas físicas desde 1 y sin repetir; con `out` se designa la escucha (o se cambian sus
/// salidas). `point`: "pfl" (antes del fader, por defecto) o "afl" (después). `gainDb`: nivel de la escucha, hasta
/// +6 dB; al designarla por primera vez nace en -10 dB. Al menos un campo; `point` y `gainDb` solos exigen una
/// escucha ya designada (si no, `protocol.badMessage`). Errores: `routing.listenOverlap` si alguna salida es la de un
/// canal o bus de la sesión (los `details.channels` son los canales en conflicto), `protocol.badMessage` si `out` o
/// `gainDb` no valen. En SHOW sólo se bloquea `out` (`show.locked`): el punto y el nivel son mezcla. Cambiar las
/// salidas con algún solo puesto los quita con el aviso `solo.cleared`. La escucha se guarda en la sesión (`listen`).
/// @thread any @owner valor @blocking no
struct ListenSet
{
    static constexpr std::string_view type = "listen.set";
    std::optional<std::vector<int>> out;
    std::optional<std::string> point; ///< "pfl" | "afl"
    std::optional<float> gainDb;
};

/// `listen.clear`: quita la escucha designada; los solos vuelven a sonar en la PA (con el aviso `solo.cleared` si había
/// alguno). Sin escucha designada es un ok sin efecto. Bloqueado por el modo SHOW (cambia las salidas).
/// @thread any @owner valor @blocking no
struct ListenClear
{
    static constexpr std::string_view type = "listen.clear";
};
// --- fin WS-252 (b) ---

// --- WS-249 (a): sesiones recientes y recuperación ---
/// `session.revert`: descarta una sesión recuperada de un autoguardado y carga el archivo guardado (o deja una sesión
/// vacía si no tenía ruta). Sin sesión recuperada responde `session.nothingToRevert`. Bloqueado por el modo SHOW.
/// @thread any @owner valor @blocking no
struct SessionRevert
{
    static constexpr std::string_view type = "session.revert";
};

/// `session.recent.remove`: quita una ruta de las sesiones recientes. Una ruta que no está es un ok sin efecto. Vale
/// con el modo SHOW (sólo toca la lista, no el rack). @thread any @owner valor @blocking no
struct SessionRecentRemove
{
    static constexpr std::string_view type = "session.recent.remove";
    std::string path;
};

/// `session.recent.clear`: vacía las sesiones recientes. Vale con el modo SHOW. @thread any @owner valor @blocking no
struct SessionRecentClear
{
    static constexpr std::string_view type = "session.recent.clear";
};
// --- fin WS-249 (a) ---

// --- WS-260 (e1, ADR-0015 I2 y enmienda 2026-11-26) ---
/// Largo máximo del `type` de una orden de módulo. @thread any @owner valor @blocking rt
inline constexpr std::size_t kMaxExtensionTypeLength = 128;

/// ¿Tiene `type` forma de orden de un módulo del motor? Tres o más segmentos `[a-z][A-Za-z0-9]*` separados por un punto
/// (el id del módulo, de dos o más segmentos, y la orden), sólo ASCII y como mucho kMaxExtensionTypeLength. No dice si
/// algún módulo la atiende. Pura. @thread any @owner valor @blocking rt
[[nodiscard]] constexpr bool isExtensionCommandType(std::string_view type) noexcept
{
    if (type.empty() || type.size() > kMaxExtensionTypeLength)
        return false;
    std::size_t segments = 0;
    bool segmentStart = true; // el siguiente carácter abre un segmento
    for (const char c : type)
    {
        const bool lower = c >= 'a' && c <= 'z';
        const bool other = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (segmentStart)
        {
            if (!lower)
                return false;
            ++segments;
            segmentStart = false;
        }
        else if (c == '.')
            segmentStart = true;
        else if (!lower && !other)
            return false;
    }
    return !segmentStart && segments >= 3;
}

/// Orden de un módulo del motor (`<módulo>.<orden>`): un `type` que no es de core, con `id` y con la forma de
/// isExtensionCommandType(). El códec la construye sin saber qué módulos hay; el servidor contesta en el hilo de red
/// `protocol.unknownType` si ningún módulo activo tiene ese prefijo (ServerConfig::extensionPrefixes). `type` es sólo
/// un marcador para los recorridos estáticos del variante y para docs/protocol.md: el `type` del cable es `name`, y
/// commandType() devuelve `name`. @thread any @owner valor @blocking no
struct ExtensionCommand
{
    static constexpr std::string_view type = "<module>.<command>";
    std::string name;        ///< `type` del cable: "acme.diag.state"
    std::string data = "{}"; ///< el objeto `data`, como texto JSON compacto
};
// --- fin WS-260 (e1) ---

/// Cualquier comando. @thread any @owner valor @blocking no
using Command = std::variant<
    ParamSet, ParamGesture, PluginLoad, PluginRemove, PluginMove, PluginBypass, PluginReplace, PluginRename, EditorOpen,
    EditorShow, EditorHide, EditorClose, SnapshotSave, SnapshotUpdate, SnapshotRecall, SnapshotDelete, SnapshotRename,
    SnapshotMove, SnapshotSetTrigger, ChannelAdd, ChannelRemove, ChannelSet, SessionNew, SessionLoad, SessionSave,
    AudioListDevices, AudioSetDevice, PluginsList, PluginsScan, ScannerStart, ScannerCancel, PluginsCatalog,
    MetersSubscribe, MetersUnsubscribe, StateGet, EngineShutdown, RoutingConnect, RoutingDisconnect, RoutingAddNode,
    RoutingRemoveNode, SendAdd, SendRemove, SendSet, ChannelAddBus, RoutingToLinear, ShowSet, ControlDevices,
    ControlSetDevice, ControlSetOsc, ControlLearnStart, ControlLearnCancel, ControlBindingAdd, ControlBindingUpdate,
    ControlBindingRemove, ScannerBlacklist, ScannerUnblacklist, ChainExportRfx, ChainImportRfx, NetworkSet,
    AudioDescribeDevice, ChannelSolo, AudioResetXruns, SnapshotSetColour, SnapshotSetKeyTrigger, PluginCopy, SessionSet,
    PanicSet, DiagnosticsReport, DiagnosticsSave, AudioLoopbackStart, AudioLoopbackCancel, PluginThumbnail, ChannelMove,
    AudioXrunLog, SystemProcesses, ChannelListenInput, PluginListenBypass, ListenSet, ListenClear, SessionRevert,
    SessionRecentRemove, SessionRecentClear, ExtensionCommand>; // ExtensionCommand, siempre la última (WS-260)

/// Comando con su `id` de petición (único por conexión, lo elige el cliente). @thread any @owner valor @blocking no
struct CommandEnvelope
{
    std::uint64_t requestId = 0;
    Command command;
};

/// Nombre JSON (`type`) de un comando; el de un ExtensionCommand es su `name`. @thread any @owner valor @blocking rt
[[nodiscard]] inline std::string_view commandType(const Command& command) noexcept
{
    return std::visit(
        [](const auto& alternative) noexcept -> std::string_view
        {
            if constexpr (std::is_same_v<std::decay_t<decltype(alternative)>, ExtensionCommand>)
                return alternative.name;
            else
                return alternative.type;
        },
        command);
}
} // namespace backlinedsp
