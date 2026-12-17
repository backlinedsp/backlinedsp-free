#pragma once

// Vista de la sesión para la pantalla Rack (WS-031). Datos puros, sin JUCE: la UI sólo lee un RackState y manda
// comandos por IRackSource. Hoy lo implementa MockEngine; WS-017/WS-032 lo implementarán con el protocolo del motor.

#include "backlinedsp/Ids.h"
#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/control/MidiInput.h"
#include "backlinedsp/edition/EditionLimits.h"
#include "backlinedsp/params/ParamTypes.h"
#include "backlinedsp/plugins/PluginEditor.h"
#include "backlinedsp/plugins/PluginTypes.h"
#include "backlinedsp/session/SessionModel.h"
#include "backlinedsp/snapshots/Snapshot.h"
#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/rack/ChainState.h"
#include "backlinedsp/ui/rack/EngineNotices.h"
#include "backlinedsp/ui/rack/IoState.h"
#include "backlinedsp/ui/rack/PluginDetail.h"
#include "backlinedsp/ui/rack/ProcessesModel.h"
#include "backlinedsp/ui/rack/SnapshotValues.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// WS-073: estado de la instancia del plugin en el motor (`plugins.<id>.instance`, WS-056).
enum class SlotInstance : std::uint8_t
{
    Ready,             ///< suena
    Loading,           ///< AU asíncrono: suena en seco hasta que llega
    NotInCatalog,      ///< el catálogo de esta máquina no lo conoce: en seco
    LoadFailed,        ///< la instancia falló al cargar
    LayoutUnsupported, ///< no acepta el ancho del canal
    FormatUnavailable, ///< formato no disponible en este SO
    None               ///< sin instancia: inactivo por límite de edición o canal inactivo
};

/// WS-073: metadatos de la miniatura del editor (`plugins.<id>.thumbnail`, WS-086 b). `revision` 0 = no hay. La imagen
/// no va aquí: se pide con `IRackSource::requestThumbnail` y se lee con `thumbnailPayload`.
struct SlotThumbnail
{
    std::uint64_t revision = 0;
    int width = 0;
    int height = 0;
    bool live = false; ///< `source: "live"` (esta instancia); false = `catalog` (la última vista de ese tipo)

    [[nodiscard]] bool present() const noexcept
    {
        return revision != 0 && width > 0 && height > 0;
    }
    friend bool operator==(const SlotThumbnail&, const SlotThumbnail&) = default;
};

/// Un slot de la cadena de un canal. `active` = false cuando queda por encima del límite de la edición (se ve en gris).
struct SlotView
{
    PluginId id;
    std::string label;
    std::string format; ///< "VST3", "CLAP", "AU"
    bool bypass = false;
    bool missing = false;
    bool active = true;
    float latencyMs = 0.0f;
    std::string scBadge; ///< WS-044: "SC <- ch1" (con flecha) si recibe una key de otro canal; vacío si no
    bool keyKnown =
        false; ///< WS-204: se SABE que tiene entrada de sidechain (`sidechainChannels` > 0): lleva «Key desde…»
    bool noSidechain = false; ///< WS-044: el plugin se preparó sin bus de sidechain (no admite envíos a su key)
    std::string uid; ///< WS-074: uid del plugin; con `format` es su identidad en la biblioteca (perfil de claves)
    /// WS-074: parámetros clave ya resueltos (perfil del usuario o heurística), en orden de aparición, para que la
    /// tarjeta v2 (WS-073/075) los pinte sin recalcular. Lo rellena `fillSlotKeyParams()`; vacío = aún no resuelto.
    std::vector<ParamId> keyParams;
    // --- WS-073 ---
    std::string vendor;                          ///< fabricante (`ref.vendor`); vacío = no se sabe
    SlotInstance instance = SlotInstance::Ready; ///< `plugins.<id>.instance`; el mock siempre Ready
    int nonFiniteBlocks = 0;                     ///< bloques con NaN/Inf saneados (salida silenciada)
    SlotThumbnail thumbnail;                     ///< `plugins.<id>.thumbnail`
    bool pinned = false;                         ///< fijado en la tira (preferencia de UI por sesión, no del motor)
    /// WS-220 (b): el motor publica `plugins.<id>.listenBypass` (un motor anterior no la conoce: «Escuchar sin plugin»
    /// sigue usando `plugin.bypass`) y algún cliente mantiene la escucha (no se guarda en la sesión).
    bool listenBypassKnown = false;
    bool listenBypass = false;
    /// WS-220 (b): el bypass que se PINTA (guardado o «Escuchar sin plugin» activa). Las acciones usan `bypass`.
    [[nodiscard]] bool shownBypass() const noexcept
    {
        return bypass || (listenBypassKnown && listenBypass);
    }
    // --- fin WS-073 ---

    friend bool operator==(const SlotView&, const SlotView&) = default;
};

/// WS-166 (b): de dónde toma la señal un envío, siempre del propio canal (`send.set {from}`, WS-165). `Trim` y `Pre`
/// son la toma clásica (tras el fader / tras la cadena y antes del fader); el resto, una toma intermedia.
struct SendTap
{
    enum class Kind : std::uint8_t
    {
        Trim,   ///< final del canal, tras el fader (la clásica post-fader)
        Pre,    ///< final de la cadena, antes del fader (la clásica pre-fader)
        Input,  ///< la entrada del canal, antes de todo (señal seca)
        Plugin, ///< tras ese plugin de la cadena
        Node    ///< tras esa unión (Sum)
    };
    Kind kind = Kind::Trim;
    PluginId plugin; ///< sólo `Plugin`
    NodeId node;     ///< sólo `Node`

    [[nodiscard]] bool classic() const noexcept
    {
        return kind == Kind::Trim || kind == Kind::Pre;
    }
    friend bool operator==(const SendTap&, const SendTap&) = default;
};

/// Un envío del canal tal como lo lista el Rack: "-> Bus FX" o "-> SC Comp (ch3)" (con flecha). WS-044.
struct SendLine
{
    NodeId id;
    std::string text;
    bool pre = false;
    // --- WS-162: destino y nivel, para agrupar «quién manda a este bus» y detectar bucles sin tocar el motor ---
    ChannelId toBus;      ///< destino bus (excluyente con `toSidechain`)
    PluginId toSidechain; ///< destino key: este plugin
    float gainDb = 0.0f;  ///< nivel del envío
    bool mute = false;    ///< mute del envío
    // --- fin WS-162 ---
    // --- WS-166 (b): la toma publicada (`sends[].from`); sin ese dato, la clásica que diga `pre` ---
    SendTap tap;
    // --- fin WS-166 (b) ---

    friend bool operator==(const SendLine&, const SendLine&) = default;
};

/// WS-162: nivel con el que nace un envío nuevo cuando la vista no pide otro: cerrado (el mínimo del fader, −60 dB
/// publicado como «−∞»). Decisión D6 del diseño de WS-156; el protocolo exige un número finito.
inline constexpr float kNewSendClosedDb = kMinDb;

/// WS-162: petición de «Nuevo bus con plugin» (`channel.addBus` compuesto, WS-161).
struct BusWithPluginRequest
{
    std::string name;                ///< vacío = Invalid
    int width = 2;                   ///< 1 (mono) o 2 (estéreo)
    std::optional<PluginRef> plugin; ///< sin plugin = bus vacío (con el envío igualmente)
    ChannelId from;                  ///< canal que envía; la salida del bus es la suya
    /// WS-163 (c): false = sólo bus y plugin, SIN envío (ADR-0013 decisión 2: nunca se crean envíos cerrados por
    /// adelantado); la salida del bus sigue siendo la de `from`. `pre`, `gainDb` y `mute` no cuentan entonces.
    bool createSend = true;
    bool pre = false;                ///< toma del envío: false = post-fader (D6)
    float gainDb = kNewSendClosedDb; ///< nivel inicial del envío: cerrado (D6)
    bool mute = false;
};

/// Una columna de canal. `active` = false cuando el canal pasa del límite de la edición (gris, no procesa).
struct ChannelView
{
    ChannelId id;
    std::string name;
    std::uint32_t colourArgb = 0; ///< dato de la sesión; 0 = sin color (la vista usa el color de borde del tema)
    float gainDb = 0.0f;
    bool mute = false;
    bool solo = false;
    bool active = true;
    std::vector<int> in;         ///< patch (WS-034): canales físicos de entrada que alimentan el canal, desde 1
    std::vector<int> out;        ///< canales físicos de salida a los que va el canal, desde 1
    std::vector<SlotView> slots; ///< en orden de proceso; en un canal "grafo" es sólo lectura
    bool bus = false;            ///< WS-044: canal Bus (destino de envíos)
    ChannelShape shape = ChannelShape::Linear; ///< WS-044: != Linear = el Rack lo muestra como "grafo"
    std::string shapeReason;                   ///< "ramas paralelas", "sidechain", "nodos propios", "no es una cadena"
    std::vector<SendLine> sends;               ///< WS-044
    /// WS-090: un canal origen por cada envío de otros canales que llega a este (sólo un bus los recibe). Lo que
    /// `channel.remove` poda con el canal; sirve para avisar antes de quitarlo.
    std::vector<ChannelId> sendSources;
    /// WS-090: canales cuyo routing lee la entrada de este canal como key (cables `OtherIn`), uno por cable.
    std::vector<ChannelId> keySources;
    // --- WS-166 (a), WS-165: salida a un grupo (al final del struct) ---
    /// Bus al que sale este canal además de `out` (un grupo: Bombo y Caja → «Batería»); inválido = ninguno.
    ChannelId outBus;
    /// Papel de un bus: bus de efecto (por defecto) o grupo. Un canal de entrada lo lleva en `Fx` y no lo usa.
    BusRole busRole = BusRole::Fx;
    /// QA de WS-166 (a): los canales que salen por este bus (`outBus` = este canal), en el orden del Rack. Rotula la
    /// cabecera de un grupo («GRUPO · 2 canales»).
    std::vector<ChannelId> outSources;
    // --- fin WS-166 ---
    // --- WS-211 (c): ganancia de entrada (al final del struct; WS-215 retiró la de salida de la cadena) ---
    float inputGainDb = 0.0f; ///< ganancia antes del primer plugin, de −24 a +12 dB
    /// El motor publica la clave `channels.<id>.inputGainDb`. Con un motor anterior es false y la interfaz no enseña
    /// sus mandos.
    bool stageGainsKnown = false;
    // --- fin WS-211 (c) ---
    // --- WS-219 (b3): «Escuchar entrada» (al final del struct) ---
    /// Algún cliente mantiene «Escuchar entrada» en este canal (`channels.<id>.listenInput`; no se guarda en la
    /// sesión).
    bool listenInput = false;
    /// El motor publica la clave (`listenInput`). Con un motor anterior es false y la interfaz no enseña el botón.
    bool listenInputKnown = false;
    // --- fin WS-219 (b3) ---

    friend bool operator==(const ChannelView&, const ChannelView&) = default;
};

/// Un snapshot tal como lo pinta la pantalla de snapshots (WS-035). El color y la tecla no están en el modelo de
/// snapshot v1 (ADR-0004 §6): hoy los guarda el motor simulado; con el motor real hará falta ampliar el esquema.
struct SnapshotView
{
    SnapshotId id;
    std::string name;
    std::uint32_t colourArgb = 0; ///< 0 = sin color
    std::optional<MidiProgramChange> trigger;
    std::string keyTrigger; ///< WS-059: tecla textual de la sesión ("F1", "ctrl+1"); vacía = ninguna
    /// WS-081: lo que guarda (para "qué cambiará" y "cambios desde el recall"). WS-317: las líneas de texto de la lista
    /// («1  Voz principal  +0,0 dB», «EQ voz  bypass») ya no viajan en el estado: `snapshotLines()` las compone en la
    /// interfaz, sólo para el snapshot que se enseña.
    SnapshotValues values;

    friend bool operator==(const SnapshotView&, const SnapshotView&) = default;
};

/// WS-317: las líneas de la lista de un snapshot, con el mismo texto y el mismo orden que antes iban en `SnapshotView`.
/// Las compone `snapshotLines()` (RackLogic.h) en el hilo de la interfaz.
struct SnapshotLines
{
    std::vector<std::string> channels; ///< «1  Voz principal  +1,0 dB» (o «… MUTE»)
    std::vector<std::string> plugins;  ///< «EQ voz  activo» / «EQ voz  BYPASS»
};

/// Estado del enlace con el motor (WS-039). Una fuente simulada siempre está Connected.
enum class ConnectionStatus : std::uint8_t
{
    Connected,    ///< hay socket con el motor y se recibió su estado
    Reconnecting, ///< conectando por primera vez o recuperando una caída ("Reconectando, el audio sigue")
    Lost          ///< lleva más de kEngineStartTimeoutMs sin volver: la app puede ofrecer relanzar el motor
};

/// WS-037 (b): `state.network` del motor. Alimenta el panel de emparejamiento de tablets; el mock no lo lleva.
struct NetworkInfo
{
    bool lan = false;                   ///< el motor escucha en 0.0.0.0 (si no, sólo en 127.0.0.1)
    std::uint16_t port = 0;             ///< puerto real (HTTP y WebSocket)
    std::vector<std::string> addresses; ///< IPv4 de las interfaces activas, sin loopback ni 169.254.x.x

    friend bool operator==(const NetworkInfo&, const NetworkInfo&) = default;
};

/// WS-114 (d): `state.control.lastMessage` (WS-062), el último mensaje MIDI que llegó al motor (también el que consume
/// el learn). `ageMs` es la edad al publicar; no se refresca.
struct MidiActivity
{
    MidiSourceKind kind = MidiSourceKind::ControlChange;
    int channel = 1; ///< 1-16
    int number = 0;  ///< programa, CC o nota
    int value = 0;   ///< valor del CC o velocidad de la nota; 0 en un Program Change
    int ageMs = 0;

    friend bool operator==(const MidiActivity&, const MidiActivity&) = default;
};

/// WS-061: `state.control` del motor. Alimenta la pantalla Ajustes (MIDI) y, desde WS-114 (d), el modo Mapping. `known`
/// = el motor lo publica (el mock lo simula).
struct ControlInfo
{
    bool known = false;
    std::string midiDevice;     ///< `control.map.midiDevice` (id o nombre; vacío = ninguno)
    bool midiOpen = false;      ///< el dispositivo está abierto
    bool learnArmed = false;    ///< hay un MIDI learn esperando mensaje
    std::string lastError;      ///< último fallo del control externo; vacío = ninguno
    std::string lastErrorCause; ///< WS-334 (3b): `lastError` con forma (JSON de `{"code","args"}`); vacío = sin forma
    std::vector<Binding>
        bindings; ///< `control.map.bindings` en su orden (los `trigger.midi` de snapshot no están aquí)
    std::optional<MidiActivity> lastMessage; ///< WS-114 (d): `state.control.lastMessage`; nullopt = ninguno todavía
    bool oscEnabled = false;                 ///< WS-114 (d): `control.map.osc.enabled`
    bool oscOpen = false;                    ///< el socket UDP está abierto
    int oscPort = 0;                         ///< puerto UDP real (`oscPort`); 0 = ninguno

    friend bool operator==(const ControlInfo&, const ControlInfo&) = default;
};

/// WS-050 (b): `engine.panic` del motor más lo necesario para contar el tiempo. `since` va en ms del reloj monótono del
/// motor (no es hora de pared); el último `pong.clockMs` y el instante local en que llegó dejan calcular "activo desde
/// hace N s" sin pedir nada más (ver panicElapsedMs en rack/PanicLogic.h). El mock usa un solo reloj para las tres
/// cosas.
struct PanicInfo
{
    bool on = false;
    std::optional<std::uint64_t> sinceMs; ///< `engine.panic.since`; nullopt = apagado o un motor que no lo informa
    std::uint64_t clockMs = 0;            ///< último `pong.clockMs` (0 = aún no hay ninguno)
    std::int64_t clockLocalMs = 0;        ///< reloj local (steady, ms) en el que llegó ese pong; 0 = ninguno

    friend bool operator==(const PanicInfo&, const PanicInfo&) = default;
};

/// WS-252 (b): bus de escucha (por dónde suenan los solos) y solos puestos: `listen` y `solo` del documento de estado.
/// `known` = el motor las publica (uno anterior a WS-252 no: la interfaz no enseña la escucha). `reason` es el texto
/// del motor: "none" | "ok" | "invalid" | "overlap" | "missingChannels" | "noDevice". Las salidas van desde 1.
struct ListenInfo
{
    bool known = false;
    bool designated = false;            ///< `listen.designated`: hay salidas de escucha en la sesión
    std::vector<int> outputs;           ///< `listen.outputs`: una (mono) o dos
    bool afl = false;                   ///< `listen.point`: false = PFL (por defecto), true = AFL
    float levelDb = -10.0f;             ///< `listen.levelDb`
    bool available = false;             ///< `listen.available`: los solos suenan por la escucha
    std::string reason = "none";        ///< `listen.reason`: por qué no está disponible (o "ok"/"none")
    std::vector<int> missing;           ///< `listen.missing`: salidas de escucha que el dispositivo no tiene abiertas
    std::vector<ChannelId> overlapping; ///< `listen.overlapping`: canales cuya salida coincide con la escucha
    std::vector<int> freeOutputs;       ///< `listen.freeOutputs`: salidas del dispositivo que se pueden ofrecer
    std::vector<ChannelId> soloActive;  ///< `solo.active`: canales en solo
    bool soloOnListen = false;          ///< `solo.routing` == "listen" (si no, los solos suenan en la PA)

    friend bool operator==(const ListenInfo&, const ListenInfo&) = default;
};

/// WS-252 (b): petición de `listen.set`; cada campo ausente se deja como está. @thread main @owner valor
struct ListenRequest
{
    std::optional<std::vector<int>> outputs; ///< designa o cambia las salidas (1 o 2; bloqueado con SHOW)
    std::optional<bool> afl;                 ///< false = PFL, true = AFL
    std::optional<float> levelDb;            ///< nivel de la escucha, hasta +6 dB
};

/// WS-249 (a): una sesión de las recientes (`session.recent`), la más reciente primero. @thread main @owner valor
struct RecentSession
{
    std::string path;   ///< ruta absoluta con `/` (UTF-8)
    std::string name;   ///< nombre del archivo sin extensión
    bool exists = true; ///< false = «no se encuentra» (el menú la atenúa)
    /// ISO 8601 UTC (`2026-11-24T10:00:00Z`) de la última vez que se abrió o guardó; vacío = sin fecha (el motor no la
    /// publica para entradas de un archivo antiguo: no se inventa). La interfaz la muestra como «hace 2 días».
    std::string usedAt;

    friend bool operator==(const RecentSession&, const RecentSession&) = default;
};

/// Estado completo que pinta la vista. Sin niveles de medidor: esos van por IRackSource::meters() a 30 Hz.
struct RackState
{
    std::string sessionId; ///< WS-073: `session.id` (clave de las preferencias por sesión, como los fijados)
    std::string showName;
    std::vector<ChannelView> channels;
    std::vector<SnapshotView> snapshots;
    int activeSnapshotIndex = -1; ///< -1 = ninguno
    SnapshotValues live;          ///< WS-081: valores vivos de la sesión, con la misma forma que `SnapshotView::values`
    double sampleRate = 48000.0;
    int bufferSize = 64;
    bool showMode = false;     ///< modo SHOW: bloquea routing y carga/descarga de plugins
    EngineLifecycle lifecycle; ///< WS-198 (c2): `engine.role` y `engine.uiLoss` (los avisos V1–V4 de la shell los leen)
    bool isFreeEdition = true;
    EditionLimits limits = kFreeEditionLimits;
    EditionUsage usage;
    float latencyMs = 0.0f;       ///< latencia total de la peor cadena
    float latencyBudgetMs = 0.0f; ///< WS-048 (b): presupuesto de latencia por canal en ms; 0 = sin presupuesto
    IoState io;                   ///< dispositivo, patch y loopback (pantalla I/O, WS-034)

    ConnectionStatus connection = ConnectionStatus::Connected; ///< WS-039: enlace con el motor
    bool sessionDirty = false; ///< WS-039 (c): `session.dirty` del motor; el mock no lo lleva (siempre false)
    std::string sessionPath;   ///< WS-039 (c): ruta del .backline; vacío = sesión nueva sin guardar
    bool sessionReadOnly =
        false; ///< WS-198 (c2): sesión de una versión más nueva: sólo se puede guardar con otro nombre
    std::string sessionImportedFrom; ///< WS-230 (d): `session.importedFrom.path`; vacío = no es una importación
    // --- WS-249 (a): sesiones recientes y recuperación (`session.recent`, `session.recovered`) ---
    std::vector<RecentSession> recentSessions; ///< hasta 8, la más reciente primero
    bool sessionRecovered = false;             ///< la sesión viene de un autoguardado (se puede «volver a lo guardado»)
    std::int64_t sessionRecoveredAtMs = 0;     ///< cuándo se escribió ese autoguardado (ms Unix)
    std::string sessionRecoveredOriginal;      ///< archivo guardado al que corresponde; vacío = nunca se guardó
    // --- fin WS-249 (a) ---
    NetworkInfo network; ///< WS-037 (b): escucha del motor en la red local
    ControlInfo control; ///< WS-061: MIDI y bindings del control externo
    PanicInfo panic;     ///< WS-050 (b): botón de pánico del motor
    ListenInfo listen;   ///< WS-252 (b): escucha y solos (`known` = false con un motor anterior)
};

struct ChannelMeters
{
    MeterLevels in;
    MeterLevels out;
    // --- WS-211 (c): medidores de etapa (al final del struct) ---
    /// `in` mide la entrada del canal TRAS su ganancia de entrada (punto `channelIn`; también la suma de un bus). Con
    /// false (no se piden o el motor no los publica) `in` son las entradas físicas del patch, como antes.
    bool inAfterGain = false;
    // --- fin WS-211 (c) --- (WS-215 retiró el medidor `chainOut`)
};

/// Resultado de un comando. Todo lo que no es Ok deja el estado intacto.
enum class CommandResult
{
    Ok,
    NotFound,     ///< id inexistente
    Locked,       ///< bloqueado por el modo SHOW (ShowModePolicy)
    LimitReached, ///< sobrepasaría el límite de la edición
    Invalid,      ///< argumentos incoherentes
    Unsupported,  ///< la fuente o el protocolo aún no tienen esa acción: la UI dice "Aún no disponible" (WS-039 c)
    NoChange
};

/// WS-148: rechazo que el motor da DESPUÉS de aceptar `setChannelPatch` (la orden salió bien y la respuesta llega más
/// tarde). La vista lo avisa y vuelve a dibujar el patch publicado.
struct PatchRejection
{
    ChannelId channel;
    bool input = true; ///< lado del patch (false = salida)
    CommandResult result = CommandResult::Invalid;
    std::string message; ///< texto del motor; puede venir vacío
};

/// WS-123 (UI): aviso del enlace con el motor para la mitigación «soltar y recuperar» de las ventanas de editor con
/// dueño (OwnerCoupling). Sólo lo emite una fuente con motor real; el mock lo dispara a mano en las pruebas.
struct LinkEvent
{
    enum class Kind : std::uint8_t
    {
        CommandSending,  ///< una orden está a punto de enviarse (el aviso llega ANTES del envío, en el hilo de la UI)
        CommandFinished, ///< llegó la respuesta o el error de una orden (en update())
        Pong             ///< llegó un `pong` (`busy` = lo contestó el hilo de red con main en una operación larga)
    };
    Kind kind = Kind::Pong;
    std::string type;      ///< tipo de la orden ("plugin.load"...); vacío en Pong
    bool busy = false;     ///< sólo en Pong
    std::int64_t atMs = 0; ///< reloj local monótono en ms (steadyNowMs) en el que ocurrió
};

/// Qué cambió, para repintar sólo eso.
struct RackChange
{
    std::vector<ChannelId> channels;  ///< columnas afectadas
    std::vector<ChannelId> chains;    ///< WS-044: canales cuyo grafo (chainState) cambió, aunque su columna no
    bool top = false;                 ///< barra superior (snapshot, show, tasa)
    bool snapshots = false;           ///< lista de snapshots o snapshot activo
    bool usage = false;               ///< indicador de límites / latencia (barra inferior)
    bool io = false;                  ///< pantalla I/O: dispositivo, patch, xruns o loopback
    std::vector<PluginId> plugins;    ///< WS-032: plugins cuyos parámetros o editor cambiaron (pantalla del plugin)
    bool control = false;             ///< WS-061: dispositivos MIDI o `state.control` (pantalla Ajustes)
    bool diagnostics = false;         ///< WS-051 (b): llegó la respuesta de un informe de diagnóstico
    bool xrunLog = false;             ///< WS-153: llegó la respuesta de `audio.xrunLog` (historial de cortes)
    bool processes = false;           ///< WS-159: llegó la respuesta de `system.processes` (monitor de procesos)
    bool chainTransfer = false;       ///< WS-083: llegó la respuesta de `chain.exportRfx` / `chain.importRfx`
    bool listen = false;              ///< WS-252 (b): cambió `RackState::listen` (escucha o solos)
    std::vector<PluginId> thumbnails; ///< WS-073: plugins cuya miniatura (imagen) acaba de llegar
    /// WS-249 (a): cambió algo de la sesión como documento: ruta, nombre, cambios sin guardar, recientes o
    /// recuperación. No cuenta como `top`.
    bool session = false;
    bool modules =
        false; ///< WS-260 (e5): cambió engineModules() (conexión nueva, conexión perdida o `modules.<id>`); no marca
               ///< `top`/`channels`/`snapshots`/`chains` (`RackView` recalcula su disposición con cualquier RackChange)
};

/// WS-051 (b): último resultado de `diagnostics.save` / `diagnostics.report`. No va en RackState: no se difunde con
/// cada delta; las vistas lo leen cuando `seq` cambia.
struct DiagnosticsState
{
    enum class Kind : std::uint8_t
    {
        None,
        Save,  ///< `diagnostics.save`: `path` y `bytes`
        Report ///< `diagnostics.report`: `text`
    };
    std::uint64_t seq = 0; ///< sube con cada respuesta (buena o mala)
    Kind kind = Kind::None;
    bool ok = false;
    std::string path; ///< ruta absoluta con `/`
    std::uint64_t bytes = 0;
    std::string format; ///< "markdown" | "json"
    std::string text;   ///< sólo en Report
    std::string error;  ///< motivo del motor si !ok (o texto genérico)
    bool operator==(const DiagnosticsState&) const = default;
};

/// WS-083: último resultado de `chain.exportRfx` / `chain.importRfx` (plantillas de canal). Como DiagnosticsState, no
/// va en RackState: las vistas lo leen cuando `seq` cambia.
struct ChainTransferResult
{
    enum class Kind : std::uint8_t
    {
        None,
        Export, ///< `chain.exportRfx`: `count`, `path` y `warnings`
        Import  ///< `chain.importRfx`: `count` (importados), `missing`, `stateNotImported`, `substituted`, `warnings`
    };
    std::uint64_t seq = 0; ///< sube con cada respuesta (buena o mala)
    Kind kind = Kind::None;
    bool ok = false;
    ChannelId channel;
    std::string path; ///< ruta que se pidió, con `/`
    int count = 0;    ///< exportados o importados
    std::vector<std::string> missing;
    std::vector<std::string> stateNotImported;
    std::vector<std::string> substituted;
    std::vector<std::string> warnings;
    /// WS-334 (4c): la causa de cada aviso (JSON de `{"code","args"}`, vacío = sin forma), del mismo tamaño que
    /// `warnings`; vacía si el motor no la manda o su tamaño no coincide. Sólo compone el texto en el idioma de la
    /// interfaz (`engine.status.chain.warning`).
    std::vector<std::string> warningCauses;
    std::string error;     ///< motivo del motor si !ok (o texto genérico)
    std::string errorCode; ///< código estable del protocolo ("limit.pluginInstances"); vacío si ok
    bool operator==(const ChainTransferResult&) const = default;
};

/// WS-073: la miniatura de un plugin tal como la entrega la fuente (`plugin.thumbnail`). Bytes sin decodificar: la
/// decodificación (JPEG o, en el mock, RGBA crudo) es de la capa JUCE (ThumbnailCache). `none` = el motor dijo que no
/// hay imagen (`plugin.noThumbnail`): se muestra el glifo y no se vuelve a pedir hasta que cambie la revisión.
struct ThumbnailPayload
{
    static constexpr const char* kMimeRgba = "image/x-backlinedsp-rgba"; ///< sólo el mock: ancho x alto x 4 bytes RGBA

    std::uint64_t revision = 0; ///< `thumbnailRevision` de la respuesta
    int width = 0;              ///< de esta imagen (no de la maestra)
    int height = 0;
    int maxWidth = 0; ///< el `maxWidth` con el que se pidió
    bool live = false;
    bool none = false;
    std::string mime; ///< "image/jpeg" o kMimeRgba
    std::vector<std::uint8_t> bytes;
};

// --- WS-260 (e5) ---
/// Módulos del motor (ADR-0015 I2): `active` = `welcome.modules` de la conexión actual; `state` = `modules.<id>` del
/// documento de estado (texto JSON compacto). Vacío con la Free, sin conexión (se vacía al perderla) o con un motor
/// anterior.
/// @thread main @owner valor @blocking no
struct EngineModules
{
    std::vector<std::string> active;
    std::map<std::string, std::string, std::less<>> state;
    bool operator==(const EngineModules&) const = default;
};

/// Respuesta a IRackSource::sendExtensionCommand; llega una vez, en el hilo de mensajes.
/// @thread main @owner valor @blocking no
struct ExtensionReply
{
    bool ok = false;
    std::string errorCode; ///< de un módulo ("test.probe.failed", "license.required"), de core, o "connection.lost"
    std::string message;
    std::string data; ///< `result.data` (texto JSON); vacío si no hay
};
// --- fin WS-260 (e5) ---

/// Fuente de estado y comandos de la vista Rack. La UI no toca el motor ni el modelo directamente.
class IRackSource
{
public:
    virtual ~IRackSource() = default;

    virtual const RackState& state() const = 0;
    virtual ChannelMeters meters(ChannelId channel) const = 0;
    /// WS-075: niveles de las salidas físicas (`meters`, punto `out`); el índice 0 es la salida 1. Vacío = la fuente no
    /// los publica (la sección de salida los enseña a -inf).
    virtual std::vector<MeterLevels> outputMeters() const
    {
        return {};
    }
    /// WS-080: nivel de salida de un plugin (punto `plugins` de `meters`, docs/protocol.md §7). `nullopt` = la fuente
    /// no lo publica (o aún no llegó): la vista no dibuja medidor. Se lee a 30 Hz en el hilo de mensajes.
    virtual std::optional<MeterLevels> pluginMeter(PluginId plugin) const
    {
        (void)plugin;
        return std::nullopt;
    }
    /// WS-252 (c): nivel del bus de escucha (`meters.listen`; el máximo de sus líneas), en dB con caída. `nullopt` = el
    /// motor no lo publica (escucha sin designar o motor anterior): el bloque «Escucha» no dibuja medidor.
    virtual std::optional<MeterLevels> listenMeter() const
    {
        return std::nullopt;
    }
    virtual float cpuPercent() const = 0;
    /// La vista lo llama a 30 Hz con el tiempo en segundos; una fuente simulada anima aquí sus medidores.
    virtual void update(double seconds) = 0;
    /// Un único oyente (la vista). Se llama en el hilo de mensajes.
    virtual void setListener(std::function<void(const RackChange&)> listener) = 0;
    /// WS-123 (UI): un único observador de las órdenes y del latido (ver LinkEvent). Nada por defecto.
    virtual void setLinkObserver(std::function<void(const LinkEvent&)> observer)
    {
        (void)observer;
    }
    /// WS-123 (UI): la conexión es la local (la UI de escritorio con el token de `engine.json`), la única a la que el
    /// motor deja aplicar `ownerWindow`. false por defecto (mock, remotos).
    [[nodiscard]] virtual bool supportsEditorOwner() const noexcept
    {
        return false;
    }

    virtual CommandResult setBypass(PluginId plugin, bool bypass) = 0;
    virtual CommandResult setChainBypass(ChannelId channel, bool bypass) = 0;
    virtual CommandResult setMute(ChannelId channel, bool mute) = 0;
    virtual CommandResult setSolo(ChannelId channel, bool solo) = 0;
    /// WS-252 (b): `listen.set` (designa o ajusta el bus de escucha). Locked si cambia las salidas con el modo SHOW
    /// (punto y nivel valen siempre); Invalid con salidas mal formadas (1 o 2, desde 1, sin repetir) o que sean las de
    /// un canal (el motor responde `routing.listenOverlap` y el resultado llega por el canal habitual de errores);
    /// NoChange si ya vale eso; Unsupported en una fuente o un motor sin escucha.
    virtual CommandResult setListen(const ListenRequest& request)
    {
        (void)request;
        return CommandResult::Unsupported;
    }
    /// WS-252 (b): `listen.clear`. Locked con SHOW; NoChange sin escucha designada; Unsupported sin escucha.
    virtual CommandResult clearListen()
    {
        return CommandResult::Unsupported;
    }
    virtual CommandResult setTrimDb(ChannelId channel, float gainDb) = 0;
    /// WS-211 (c): `channel.set {inputGainDb}`, de −24 a +12 dB (se satura). Es mezcla, como el fader: vale con el
    /// modo SHOW. NoChange si ya vale eso; Unsupported en una fuente sin ella. WS-215 retiró la de salida de la cadena.
    virtual CommandResult setInputGainDb(ChannelId channel, float gainDb)
    {
        (void)channel;
        (void)gainDb;
        return CommandResult::Unsupported;
    }
    /// WS-211 (c): la vista que pinta los medidores de etapa (`channelIn`) los pide mientras está a la
    /// vista y deja de pedirlos al cerrarse: el motor sólo los mide bajo demanda (≈ 5 % de proceso mientras están
    /// encendidos). Idempotente; nada por defecto.
    virtual void setStageMetersWanted(bool wanted)
    {
        (void)wanted;
    }
    /// WS-219 (b3): «Escuchar entrada», orden momentánea (`channel.listenInput`): `true` al pulsar y `false` al soltar;
    /// la pantalla renueva la retención mientras dure repitiendo `true` (cada 500 ms, desde el hilo de mensajes). Nada
    /// la bloquea (control continuo, como el solo): vale con el modo SHOW. Unsupported en una fuente o un motor sin
    /// ella.
    virtual CommandResult setInputListen(ChannelId channel, bool on)
    {
        (void)channel;
        (void)on;
        return CommandResult::Unsupported;
    }
    /// WS-220 (b): «Escuchar sin plugin», orden momentánea (`plugin.listenBypass`) que NO edita la sesión: `true` al
    /// pulsar (repetirlo es la renovación, cada 500 ms desde el hilo de mensajes) y `false` al soltar. Vale con SHOW.
    /// Unsupported en una fuente o un motor sin ella: la pantalla vuelve entonces a `plugin.bypass`.
    virtual CommandResult setPluginListen(PluginId plugin, bool on)
    {
        (void)plugin;
        (void)on;
        return CommandResult::Unsupported;
    }
    /// WS-220 (b): se incrementa cada vez que la fuente abre una conexión nueva (o vuelve a estar conectada tras una
    /// caída). La pantalla de plugin suelta las escuchas momentáneas que empezaron en otra conexión y no las reanuda:
    /// el motor ya las caducó. 0 en una fuente sin conexión.
    [[nodiscard]] virtual std::uint64_t connectionEpoch() const
    {
        return 0;
    }
    /// El motor rechazó la retención de este canal (`channel.inputNotAudible`): la pantalla deja de renovarla.
    [[nodiscard]] virtual bool inputListenRefused(ChannelId channel) const
    {
        (void)channel;
        return false;
    }
    /// `gapIndex` = hueco de inserción 0..n en la cadena destino tal como se ve antes de quitar el slot.
    virtual CommandResult movePlugin(PluginId plugin, ChannelId destination, int gapIndex) = 0;
    virtual CommandResult copyPlugin(PluginId plugin, ChannelId destination, int gapIndex) = 0;
    virtual CommandResult removePlugin(PluginId plugin) = 0;
    virtual CommandResult addPlugin(ChannelId channel, const std::string& label) = 0;
    virtual CommandResult addChannel(const std::string& name) = 0;
    /// WS-039 (c): `channel.remove`. Quita el canal con sus plugins, envíos y cables. Bloqueado por el modo SHOW.
    /// NotFound si no existe. Unsupported en una fuente que no lo implemente.
    virtual CommandResult removeChannel(ChannelId channel)
    {
        (void)channel;
        return CommandResult::Unsupported;
    }
    /// WS-114 (c): `channel.set {name}`. El nombre ya viene normalizado y validado por `ChannelsLogic`; vacío =
    /// Invalid. Operativo con el modo SHOW (el motor sólo bloquea `channel.set` con `in`/`out`). Unsupported si la
    /// fuente no lo implementa.
    virtual CommandResult renameChannel(ChannelId channel, const std::string& name)
    {
        (void)channel;
        (void)name;
        return CommandResult::Unsupported;
    }
    /// WS-114 (c): `channel.set {color}` (`#RRGGBB`; el alfa se ignora, 0 = Invalid porque el motor no admite
    /// quitarlo). Operativo con el modo SHOW. Unsupported si la fuente no lo implementa.
    virtual CommandResult setChannelColour(ChannelId channel, std::uint32_t argb)
    {
        (void)channel;
        (void)argb;
        return CommandResult::Unsupported;
    }
    /// WS-114 (c) / WS-135: ¿la fuente ordena canales (`channel.move`)? Mientras sea false, los controles de orden se
    /// dibujan atenuados con el motivo.
    [[nodiscard]] virtual bool supportsChannelMove() const noexcept
    {
        return false;
    }
    /// WS-114 (c) / WS-135: `channel.move`. Lleva el canal al índice dado (0 = primero; fuera de rango, al final).
    /// Bloqueado por el modo SHOW. Unsupported si `supportsChannelMove()` es false.
    virtual CommandResult moveChannel(ChannelId channel, int index)
    {
        (void)channel;
        (void)index;
        return CommandResult::Unsupported;
    }
    /// Cambia el dispositivo de audio preferido de la sesión (bloqueado por el modo SHOW).
    virtual CommandResult changeDevice(const std::string& deviceName) = 0;
    // I/O y dispositivo (WS-034).
    /// Elige tipo + dispositivo de la lista real del AudioEngine: ajusta nombres de canales físicos, tasa y buffer
    /// ofrecidos y recorta el patch a los canales que existan. Bloqueado por el modo SHOW.
    virtual CommandResult selectAudioDevice(const AudioDeviceInfo& device) = 0;
    /// WS-034 (b): elige tipo + entrada + salida (por separado) tal como las describió `audio.describeDevice`: nombres
    /// de canal, tasas y buffers del par. Bloqueado por el modo SHOW. Invalid si la descripción trae error o no ofrece
    /// tasas ni buffers. Unsupported en una fuente que no lo implemente.
    virtual CommandResult selectAudioDevices(const AudioDeviceDescription& description)
    {
        (void)description;
        return CommandResult::Unsupported;
    }
    /// Bloqueado por el modo SHOW. Invalid si el dispositivo no la ofrece.
    virtual CommandResult setSampleRate(double rate) = 0;
    /// Bloqueado por el modo SHOW. Invalid si el dispositivo no lo ofrece.
    virtual CommandResult setBufferSize(int frames) = 0;
    /// Asigna o quita una entrada física (desde 1) a un canal. Bloqueado por el modo SHOW (es routing).
    virtual CommandResult setPatchInput(ChannelId channel, int physical, bool assigned) = 0;
    /// Asigna o quita una salida física (desde 1) a un canal. Bloqueado por el modo SHOW.
    virtual CommandResult setPatchOutput(ChannelId channel, int physical, bool assigned) = 0;
    /// WS-148: deja la lista de puertos físicos (desde 1) de un lado del canal exactamente en `ports`, en UNA orden
    /// (`channel.set {in|out}` con la lista completa): el estado publicado nunca pasa por la unión de la lista vieja y
    /// la nueva. Invalid con puertos < 1, repetidos o fuera de los que ofrece el dispositivo, o `input` en un bus;
    /// NotFound si el canal no existe; NoChange si ya está así; Locked con SHOW. Unsupported por defecto.
    virtual CommandResult setChannelPatch(ChannelId channel, bool input, const std::vector<int>& ports)
    {
        (void)channel;
        (void)input;
        (void)ports;
        return CommandResult::Unsupported;
    }
    /// WS-166 (a): salida del canal a un grupo, en UNA orden `channel.set {outBus, out}` (WS-165). `bus` válido: el
    /// canal sale sólo por ese grupo (`out` vacío). `bus` inválido: quita la salida a bus y, con `ports`, deja la
    /// salida física exactamente en ellos (volver de un grupo a «Sal 1-2» es una sola orden); sin `ports` no toca
    /// `out`. NotFound si el canal o el bus no existen; Invalid si `bus` no es un bus, es el propio canal o cerraría un
    /// bucle (el motor responde `routing.cycle`/`routing.badEndpoint`); NoChange si ya está así; Locked con SHOW.
    /// Unsupported por defecto.
    virtual CommandResult setChannelOutBus(ChannelId channel, ChannelId bus,
                                           const std::optional<std::vector<int>>& ports = std::nullopt)
    {
        (void)channel;
        (void)bus;
        (void)ports;
        return CommandResult::Unsupported;
    }
    /// WS-166 (a): «+ Nuevo grupo…»: `channel.addBus {name, width: 2, busRole: "group", outFrom: channel}` (WS-165). El
    /// grupo hereda la salida física del canal y el canal pasa a salir sólo por él, todo en una orden. Locked con SHOW,
    /// LimitReached si no cabe otro canal, NotFound si `channel` no existe, Invalid con el nombre vacío. Unsupported
    /// por defecto.
    virtual CommandResult addGroupFrom(ChannelId channel, const std::string& name)
    {
        (void)channel;
        (void)name;
        return CommandResult::Unsupported;
    }
    /// WS-148: quién oye los rechazos tardíos de `setChannelPatch` (lo pone la vista de Canales; `{}` lo quita). Sin
    /// efecto por defecto.
    virtual void setPatchRejectedListener(std::function<void(const PatchRejection&)> listener)
    {
        (void)listener;
    }
    /// Pone a cero el contador de cortes de audio (xruns). Operativo en SHOW.
    virtual CommandResult resetXruns() = 0;
    /// WS-153: `audio.xrunLog {sinceSeq}`: pide el historial de cortes (0 = todo lo que queda). Vale en SHOW. Ok =
    /// enviado; la respuesta se suma a `cutsLog()` y avisa con `RackChange::xrunLog`. `Unsupported` por defecto.
    virtual CommandResult requestXrunLog(std::uint64_t sinceSeq)
    {
        (void)sinceSeq;
        return CommandResult::Unsupported;
    }
    /// WS-153: historial de cortes acumulado (se lee cuando `seq` cambia).
    virtual const CutsLog& cutsLog() const
    {
        static const CutsLog none;
        return none;
    }
    /// WS-159: `system.processes {top, sort}`: pide la lista de procesos por consumo (sólo informa; BacklineDSP no
    /// cierra ni toca procesos ajenos). Vale en SHOW. Ok = enviado; la respuesta se guarda en `processes()` y avisa con
    /// `RackChange::processes`. La repite la vista cada pocos segundos mientras la pestaña está abierta: sin peticiones
    /// el muestreador del motor se para solo. `Unsupported` por defecto.
    virtual CommandResult requestProcesses(int top, ProcessSort sort)
    {
        (void)top;
        (void)sort;
        return CommandResult::Unsupported;
    }
    /// WS-159: última respuesta de `system.processes` (se lee cuando `seq` cambia).
    virtual const ProcessesSnapshot& processes() const
    {
        static const ProcessesSnapshot none;
        return none;
    }
    // Informe de diagnóstico (WS-051 b). Valen en modo SHOW (sólo leen). `Unsupported` por defecto.
    /// `diagnostics.save`: sin ruta escribe en `<datos>/diagnostics/backlinedsp-<fecha>.md`; con ruta (absoluta) la
    /// usa. Ok = enviado; el resultado llega por `diagnostics()` y `RackChange::diagnostics`.
    virtual CommandResult saveDiagnostics(const std::optional<std::string>& path = std::nullopt)
    {
        (void)path;
        return CommandResult::Unsupported;
    }
    /// `diagnostics.report`: pide el texto del informe (Markdown); llega por `diagnostics()` (kind Report).
    virtual CommandResult diagnosticsReport()
    {
        return CommandResult::Unsupported;
    }
    /// Último resultado de los dos anteriores.
    virtual const DiagnosticsState& diagnostics() const
    {
        static const DiagnosticsState none;
        return none;
    }
    /// Lanza la medida de loopback (el resultado llega por RackState::io.loopback). Bloqueado por el modo SHOW:
    /// emite señal por las salidas.
    virtual CommandResult startLoopback() = 0;
    /// WS-054 (b): cancela la medida en curso (nunca lo bloquea el modo SHOW). Por defecto, sin soporte.
    virtual CommandResult cancelLoopback()
    {
        return CommandResult::Unsupported;
    }
    virtual CommandResult stepSnapshot(int delta) = 0;
    // Snapshots (WS-035). Todos devuelven NotFound si el id no existe.
    /// Guardar nuevo: captura el estado actual; nombre vacío = "Snapshot N". El nuevo pasa a ser el activo.
    virtual CommandResult saveSnapshot(const std::string& name) = 0;
    /// Actualizar: vuelve a capturar el estado actual en ese snapshot (conserva nombre, color y disparador).
    virtual CommandResult updateSnapshot(SnapshotId id) = 0;
    /// Recall total: aplica el snapshot (ganancia, mute, bypass). Repetirlo sobre el activo lo vuelve a aplicar.
    virtual CommandResult recallSnapshot(SnapshotId id) = 0;
    virtual CommandResult renameSnapshot(SnapshotId id, const std::string& name) = 0;
    /// `argb` debe ser uno de kSnapshotColours, o 0 para quitar el color (WS-103); si no, Invalid.
    virtual CommandResult setSnapshotColour(SnapshotId id, std::uint32_t argb) = 0;
    /// WS-103: tecla de disparo textual ("F5", "ctrl+1", forma canónica de `formatKeyChord`); vacía = quitarla. La
    /// vista valida reservadas y repetidas antes de llamar. Bloqueado por el modo SHOW. Sin soporte por defecto.
    virtual CommandResult setSnapshotKeyTrigger(SnapshotId id, const std::string& keyTrigger)
    {
        (void)id;
        (void)keyTrigger;
        return CommandResult::Unsupported;
    }
    /// Program Change: canal 1-16, programa 0-127; nullopt lo quita.
    virtual CommandResult setSnapshotTrigger(SnapshotId id, std::optional<MidiProgramChange> trigger) = 0;
    /// Bloqueado por el modo SHOW.
    virtual CommandResult deleteSnapshot(SnapshotId id) = 0;
    virtual CommandResult setShowMode(bool on) = 0;
    // Cadena / grafo (WS-044). Todos devuelven NotFound si el canal o un extremo no existe.
    /// Cadena o grafo de un canal (valid = false si no existe). Pura; la vista Cadena la lee tras cada cambio.
    virtual ChainState chainState(ChannelId channel) const = 0;
    /// Añade un cable en el routing del canal (lo pasa antes a forma libre). Invalid si crearía un ciclo, si el origen
    /// no es una salida o el destino no es una entrada, o si es una key hacia un plugin sin bus de sidechain.
    /// NoChange si ya existe. Bloqueado por el modo SHOW.
    virtual CommandResult connect(ChannelId channel, Endpoint from, Endpoint to, InputPort port) = 0;
    /// Quita un cable del routing (NotFound si no existe). Bloqueado por el modo SHOW.
    virtual CommandResult disconnect(ChannelId channel, Endpoint from, Endpoint to, InputPort port) = 0;
    /// Añade un nodo de suma propio, sin conexiones. Bloqueado por el modo SHOW.
    virtual CommandResult addSumNode(ChannelId channel) = 0;
    /// Quita un nodo propio (suma) y los cables que lo tocan. Bloqueado por el modo SHOW.
    virtual CommandResult removeHostNode(ChannelId channel, NodeId node) = 0;
    /// Crea un envío del canal a un bus o a la key de un plugin (pre = antes del trim). Invalid si el destino no es un
    /// bus, no admite sidechain o crearía un ciclo. Bloqueado por el modo SHOW. WS-162: `gainDb` y `mute` son el nivel
    /// inicial (`send.add {gainDb, mute}`, WS-161): el envío nace ya con ellos; sin valor, 0 dB y abierto como antes.
    virtual CommandResult addSend(ChannelId channel, SendTarget target, bool pre, std::optional<float> gainDb,
                                  std::optional<bool> mute) = 0;
    /// Como la anterior sin nivel inicial (0 dB, abierto).
    CommandResult addSend(ChannelId channel, SendTarget target, bool pre)
    {
        return addSend(channel, target, pre, std::nullopt, std::nullopt);
    }
    /// WS-162: cambia el destino de un envío conservando su `nodeId`, nivel, mute, toma y valores de los snapshots
    /// (`send.set {to}`, WS-161). Invalid si el destino no es un bus, no admite sidechain o cierra un bucle; NoChange
    /// si ya apunta ahí; Locked con SHOW (es estructural). Unsupported en una fuente que no lo implemente.
    virtual CommandResult setSendTarget(ChannelId channel, NodeId send, SendTarget target)
    {
        (void)channel;
        (void)send;
        (void)target;
        return CommandResult::Unsupported;
    }
    /// WS-166 (b): cambia la toma del envío (`send.set {from}`, WS-165) conservando su `nodeId`, nivel, mute y valores
    /// de los snapshots. Una toma clásica (`Trim`/`Pre`) manda `from: null` (vuelve a la que diga `pre`). Invalid si la
    /// toma no es del propio canal, no es una unión o cierra un bucle; NotFound si el envío, el plugin o la unión no
    /// existen; NoChange si ya sale de ahí; Locked con SHOW (es routing). Unsupported en una fuente que no lo
    /// implemente.
    virtual CommandResult setSendTap(ChannelId channel, NodeId send, const SendTap& tap)
    {
        (void)channel;
        (void)send;
        (void)tap;
        return CommandResult::Unsupported;
    }
    /// Quita un envío del canal. Bloqueado por el modo SHOW.
    virtual CommandResult removeSend(ChannelId channel, NodeId send) = 0;
    /// Ganancia y mute de un envío: control continuo, operativo con el modo SHOW activo.
    virtual CommandResult setSendLevel(ChannelId channel, NodeId send, float gainDb, bool mute) = 0;
    /// WS-044 (b): toma pre-fader o post-fader de un envío (`send.set` con `pre`). Cambia el grafo: bloqueado por el
    /// modo SHOW. Unsupported en una fuente que no lo implemente.
    virtual CommandResult setSendPre(ChannelId channel, NodeId send, bool pre)
    {
        (void)channel;
        (void)send;
        (void)pre;
        return CommandResult::Unsupported;
    }
    /// Crea un canal Bus (cuenta como canal en los límites de la edición). Bloqueado por el modo SHOW.
    virtual CommandResult addBus(const std::string& name, int width) = 0;
    /// WS-162: crea el bus, su plugin (si lo hay) y el envío desde `request.from` en UNA orden (`channel.addBus
    /// {plugin, sendFrom}`, WS-161): todo o nada. La salida del bus es la del canal que envía. Locked con SHOW,
    /// LimitReached si no cabe otro canal o plugin (Free), NotFound si `from` no existe, Invalid si el nombre está
    /// vacío o el ancho no es 1 ni 2. Unsupported en una fuente que no lo implemente.
    virtual CommandResult addBusWithPlugin(const BusWithPluginRequest& request)
    {
        (void)request;
        return CommandResult::Unsupported;
    }
    /// "Volver a cadena": pasa el canal a forma lineal si su routing es una cadena; Invalid si no lo es; NoChange si
    /// ya es lineal. Bloqueado por el modo SHOW.
    virtual CommandResult toLinear(ChannelId channel) = 0;

    // Pantalla del plugin (WS-032 a). Los parámetros y el editor no van en RackState: se piden por plugin.
    /// Parámetros y estado del editor de un plugin (known = false si no existe). Barata: la pantalla la llama al
    /// recibir RackChange::plugins.
    virtual PluginDetail pluginDetail(PluginId plugin) const
    {
        (void)plugin;
        return {};
    }
    // Miniaturas (WS-073, WS-086 b). `Unsupported` / nullptr por defecto.
    /// `plugin.thumbnail {nodeId, maxWidth}`: pide la imagen (nunca bloquea; vale en SHOW). Ok = enviado; la imagen
    /// llega por `thumbnailPayload()` y `RackChange::thumbnails`. NotFound si el plugin no existe.
    virtual CommandResult requestThumbnail(PluginId plugin, int maxWidth)
    {
        (void)plugin;
        (void)maxWidth;
        return CommandResult::Unsupported;
    }
    /// Última miniatura recibida de ese plugin; nullptr si no hay ninguna. Barata (comparte el búfer).
    virtual std::shared_ptr<const ThumbnailPayload> thumbnailPayload(PluginId plugin) const
    {
        (void)plugin;
        return nullptr;
    }
    /// `param.set`: valor normalizado 0..1 (se recorta). NotFound si el plugin o el parámetro no existen, NoChange si
    /// ya vale eso. Operativo con el modo SHOW activo.
    virtual CommandResult setParam(ParamAddress address, float normalized)
    {
        (void)address;
        (void)normalized;
        return CommandResult::Unsupported;
    }
    /// `param.gesture`: inicio o fin de un arrastre, para que el motor no mezcle automatización con la mano.
    virtual CommandResult paramGesture(ParamAddress address, GesturePhase phase)
    {
        (void)address;
        (void)phase;
        return CommandResult::Unsupported;
    }
    /// `editor.open`: abre (o recoloca) el editor nativo en la ventana del motor. `focus.bringToFront` sólo vale true
    /// si la orden nace de un toque. NotFound si el plugin no existe; Invalid si no tiene editor.
    virtual CommandResult openEditor(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus)
    {
        (void)plugin;
        (void)placement;
        (void)focus;
        return CommandResult::Unsupported;
    }
    /// `editor.show`: vuelve a mostrar un editor oculto.
    virtual CommandResult showEditor(PluginId plugin, const EditorFocus& focus)
    {
        (void)plugin;
        (void)focus;
        return CommandResult::Unsupported;
    }
    /// `editor.show` con `bounds`, `display` y `fullscreen` (WS-063): recoloca el editor ya visible o lo muestra en su
    /// sitio (WS-092: seguir a la ventana de la app). Misma semántica de foco que `showEditor`.
    virtual CommandResult showEditorAt(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus)
    {
        (void)plugin;
        (void)placement;
        (void)focus;
        return CommandResult::Unsupported;
    }
    /// `editor.hide`: oculta sin destruir.
    virtual CommandResult hideEditor(PluginId plugin)
    {
        (void)plugin;
        return CommandResult::Unsupported;
    }
    /// `editor.close`: destruye la ventana y libera su memoria.
    virtual CommandResult closeEditor(PluginId plugin)
    {
        (void)plugin;
        return CommandResult::Unsupported;
    }
    /// `plugin.replace`: sustituye la instancia por otra del catálogo conservando su hueco. Bloqueado por el modo SHOW.
    virtual CommandResult replacePlugin(PluginId plugin, const PluginRef& with)
    {
        (void)plugin;
        (void)with;
        return CommandResult::Unsupported;
    }

    // Control MIDI (WS-061). Todos con `Unsupported` por defecto: sólo el mock y la fuente del protocolo los
    // implementan.
    /// Dispositivos MIDI de entrada de la última `control.devices` (vacía hasta que el motor responde).
    virtual const std::vector<MidiDeviceInfo>& midiDevices() const
    {
        static const std::vector<MidiDeviceInfo> none;
        return none;
    }
    /// Vuelve a pedir la lista de dispositivos (botón "Buscar dispositivos"). Operativo con el modo SHOW activo.
    virtual CommandResult refreshMidiDevices()
    {
        return CommandResult::Unsupported;
    }
    /// `control.setDevice`: id del dispositivo (`""` = ninguno). Bloqueado por el modo SHOW.
    virtual CommandResult setMidiDevice(const std::string& id)
    {
        (void)id;
        return CommandResult::Unsupported;
    }
    /// `control.learn.start` para "recall de este snapshot": el siguiente Program Change crea el binding y sustituye al
    /// que tuviera el snapshot. NotFound si no existe. Bloqueado por el modo SHOW.
    virtual CommandResult learnSnapshot(SnapshotId id)
    {
        (void)id;
        return CommandResult::Unsupported;
    }
    /// `control.learn.cancel`. Siempre operativo.
    virtual CommandResult cancelLearn()
    {
        return CommandResult::Unsupported;
    }
    /// Quita los bindings de recall de ese snapshot y su `trigger` MIDI. NotFound si el snapshot no existe, NoChange si
    /// no tenía ninguno. Bloqueado por el modo SHOW.
    virtual CommandResult removeSnapshotBinding(SnapshotId id)
    {
        (void)id;
        return CommandResult::Unsupported;
    }

    // Botón de pánico (WS-050 b). Todos con `Unsupported` por defecto.
    /// `panic.set`: bypass global sin clics. Operativo con el modo SHOW activo. NoChange si el estado ya es ese.
    virtual CommandResult setPanic(bool on)
    {
        (void)on;
        return CommandResult::Unsupported;
    }
    /// `control.learn.start` para "pánico": el siguiente mensaje MIDI crea el binding y sustituye al que hubiera.
    /// Bloqueado por el modo SHOW. Se cancela con cancelLearn().
    virtual CommandResult learnPanic()
    {
        return CommandResult::Unsupported;
    }
    /// Quita los bindings de pánico. NoChange si no había ninguno. Bloqueado por el modo SHOW.
    virtual CommandResult removePanicBinding()
    {
        return CommandResult::Unsupported;
    }

    // Asignaciones genéricas del modo Mapping (WS-114 d). Todas con `Unsupported` por defecto. `ControlAction` es la
    // del modelo (`recallSnapshot`, `stepSnapshot`, `setParam`, `setBypass`, `setMute`, `panic`).
    /// `control.learn.start` para cualquier acción: el siguiente mensaje MIDI crea el binding. Con `replaceBinding` se
    /// quita ese binding cuando llega el nuevo (re-aprender una fila); si el learn termina sin binding no se toca nada.
    /// NotFound si el destino de la acción no existe o `replaceBinding` no existe; Invalid si la acción no es válida.
    /// Bloqueado por el modo SHOW (`MidiLearn`). Se cancela con cancelLearn().
    virtual CommandResult learnBinding(const ControlAction& action, const std::string& label,
                                       std::optional<std::uint32_t> replaceBinding = std::nullopt)
    {
        (void)action;
        (void)label;
        (void)replaceBinding;
        return CommandResult::Unsupported;
    }
    /// `control.binding.add`: asignación a mano (CC o nota introducidos). Invalid si el origen o la acción no son
    /// válidos (canal 1-16 o 0 = omni, número 0-127, `min`/`max` en 0..1); NotFound si el destino no existe. Bloqueado
    /// por el modo SHOW (`AddBinding`).
    virtual CommandResult addBinding(const MidiSource& source, const ControlAction& action, const std::string& label)
    {
        (void)source;
        (void)action;
        (void)label;
        return CommandResult::Unsupported;
    }
    /// `control.binding.update`: cambio parcial (origen, acción o etiqueta). NotFound si el binding no existe; NoChange
    /// si nada cambia. Bloqueado por el modo SHOW (`UpdateBinding`).
    virtual CommandResult updateBinding(std::uint32_t bindingId, const std::optional<MidiSource>& source,
                                        const std::optional<ControlAction>& action,
                                        const std::optional<std::string>& label)
    {
        (void)bindingId;
        (void)source;
        (void)action;
        (void)label;
        return CommandResult::Unsupported;
    }
    /// `control.binding.remove`. NotFound si no existe. Bloqueado por el modo SHOW (`RemoveBinding`).
    virtual CommandResult removeBinding(std::uint32_t bindingId)
    {
        (void)bindingId;
        return CommandResult::Unsupported;
    }

    // Plantillas de canal (WS-083). `Unsupported` por defecto.
    /// `chain.exportRfx`: escribe la cadena del canal como `.RfxChain` (con estado si `includeState`). Vale en SHOW
    /// (sólo lee). Ok = enviado; la respuesta llega por `chainTransfer()` y `RackChange::chainTransfer`.
    virtual CommandResult exportChain(ChannelId channel, const std::string& path, bool includeState)
    {
        (void)channel;
        (void)path;
        (void)includeState;
        return CommandResult::Unsupported;
    }
    /// `chain.importRfx`: AÑADE al final de la cadena del canal los plugins del archivo (el motor no sustituye).
    /// Bloqueado por el modo SHOW. NotFound si el canal no existe.
    virtual CommandResult importChain(ChannelId channel, const std::string& path)
    {
        (void)channel;
        (void)path;
        return CommandResult::Unsupported;
    }
    /// Último resultado de los dos anteriores.
    virtual const ChainTransferResult& chainTransfer() const
    {
        static const ChainTransferResult none;
        return none;
    }

    // Presupuesto de latencia (WS-048 b).
    /// `session.set {latencyBudgetMs}`: presupuesto por canal en ms, 0 = sin presupuesto (rango 0 a 1000, si no
    /// Invalid). NoChange si ya vale eso. Bloqueado por el modo SHOW. La UI sólo avisa; el motor no lo aplica.
    virtual CommandResult setLatencyBudgetMs(float ms)
    {
        (void)ms;
        return CommandResult::Unsupported;
    }

    // Sesiones (WS-249 a). La pregunta «¿guardar los cambios?» es de la interfaz: estas órdenes descartan sin
    // preguntar.
    /// `session.new`: sesión vacía «Sin título», sin ruta. Bloqueado por el modo SHOW.
    virtual CommandResult newSession()
    {
        return CommandResult::Unsupported;
    }
    /// `session.load {path}`: abre un `.backline` o `.wstage` (ruta absoluta UTF-8). Invalid si la ruta está vacía.
    /// Bloqueado por el modo SHOW. Si el archivo no se puede leer, el motor responde `session.io`.
    virtual CommandResult loadSession(const std::string& path)
    {
        (void)path;
        return CommandResult::Unsupported;
    }
    /// `session.save {path?}`: guarda la sesión donde está (`path` vacío) o, con ruta, «Guardar como». WS-249 (b): lo
    /// usa `CloseFlow` (Ctrl/Cmd+S, «Guardar y salir»). El resultado llega después como respuesta de `session.save`.
    virtual CommandResult saveSession(const std::string& path = {})
    {
        (void)path;
        return CommandResult::Unsupported;
    }
    /// `session.save {path}`: «Guardar como». Invalid si la ruta está vacía. No lo bloquea el modo SHOW. Con una sesión
    /// de sólo lectura y la misma ruta, el motor responde `session.readOnly`.
    virtual CommandResult saveSessionAs(const std::string& path)
    {
        (void)path;
        return CommandResult::Unsupported;
    }
    /// `session.revert`: vuelve a la versión guardada de una sesión recuperada de un autoguardado. NoChange si la
    /// sesión no viene de uno (`state().sessionRecovered` es false). Bloqueado por el modo SHOW.
    virtual CommandResult revertSession()
    {
        return CommandResult::Unsupported;
    }
    /// `session.recent.remove {path}`: quita una ruta de las recientes. NoChange si no estaba. Vale con SHOW.
    virtual CommandResult removeRecentSession(const std::string& path)
    {
        (void)path;
        return CommandResult::Unsupported;
    }
    /// `session.recent.clear`: vacía las recientes. NoChange si ya estaban vacías. Vale con SHOW.
    virtual CommandResult clearRecentSessions()
    {
        return CommandResult::Unsupported;
    }

    // --- WS-260 (e5) ---
    /// Módulos del motor y su estado. Vacío por defecto. @thread main @blocking no
    [[nodiscard]] virtual const EngineModules& engineModules() const
    {
        static const EngineModules none;
        return none;
    }
    /// Orden `<módulo>.<orden>` con `jsonData` (objeto JSON o vacío). Ok = enviada, y `onReply` se llama UNA vez desde
    /// update() (respuesta, error o `connection.lost`). Cualquier otro resultado = no se envió y `onReply` no se
    /// llama. Precedencia: primero Invalid (sin enlace, tipo mal formado o `jsonData` que no es un objeto) y sólo
    /// después Unsupported (el módulo no está en los activos de la conexión actual, o la fuente no lo admite: por
    /// defecto). El modo SHOW lo decide el motor (cada módulo dice qué órdenes valen).
    /// Vida del callback: `onReply` se llama mientras viva la FUENTE, aunque la vista que lo pidió ya no exista; quien
    /// capture una vista o un componente debe protegerse (`juce::Component::SafePointer` o un token `std::weak_ptr`).
    /// El callback no debe destruir la fuente (update() sigue usándola al volver). Puede mandar otra orden. No hay tope
    /// de órdenes de módulo en vuelo: es responsabilidad de la extensión no inundar al motor.
    /// @thread main @blocking no
    virtual CommandResult sendExtensionCommand(std::string type, std::string jsonData,
                                               std::function<void(const ExtensionReply&)> onReply)
    {
        (void)type;
        (void)jsonData;
        (void)onReply;
        return CommandResult::Unsupported;
    }
    // --- fin WS-260 (e5) ---
};
} // namespace backlinedsp::ui
