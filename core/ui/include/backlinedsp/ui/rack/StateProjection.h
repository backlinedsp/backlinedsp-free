#pragma once

// Proyección del documento de estado del protocolo (docs/protocol.md, "Documento de estado") a los modelos de vista de
// la UI (WS-039 a). Todo es puro y sin red: StateMirror mantiene el documento JSON al día con `state.full` y `delta`
// (JSON Patch) y project() lo convierte en un SessionModel mínimo; después se reutilizan buildRackState() y
// buildChainState() del mock y se sobrescribe con datos reales lo que el mock estimaba. nlohmann/json queda dentro del
// .cpp. Lo usa el hilo de red de ProtocolRackSource; se prueba sin motor.
//
// WS-317 · HILOS. `StateMirror`, `project()`, los `parse*`, `projectRackState` y `projectedXruns` son DE CUALQUIER HILO
// y NO llaman a la biblioteca de textos (`i18n::tr`, `numberStyle`, `DesignText.h`): el hilo de red sólo entrega datos.
// El texto traducido del Rack (`ChannelView::shapeReason`, `SendLine::text`, `SlotView::scBadge`) lo añade
// `composeRackTexts()` (RackLogic.h) en el hilo de la interfaz, y las líneas de un snapshot `snapshotLines()`.
// `projectChainState` compone textos (ChainText::Compose): SÓLO EL HILO DE LA INTERFAZ.

#include "backlinedsp/audio/AudioDevice.h"
#include "backlinedsp/edition/EditionLimits.h"
#include "backlinedsp/protocol/Messages.h"
#include "backlinedsp/session/SessionModel.h"
#include "backlinedsp/ui/rack/ChainState.h"
#include "backlinedsp/ui/rack/PluginLibraryState.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace backlinedsp::ui
{
/// Latencia de un nodo del grafo vivo en muestras (WS-060 a): llegada a sus puertos ya alineados y tras el plugin.
struct LatencyNodeSamples
{
    int in = 0;
    int out = 0;
    friend bool operator==(const LatencyNodeSamples&, const LatencyNodeSamples&) = default;
};

/// Una conexión en la que el PDC del motor inserta retardo (`latency.delays`, WS-060 a).
struct LatencyDelayEntry
{
    std::string from;
    std::string to;
    bool sidechain = false; ///< `port: "sidechain"`
    int samples = 0;
    friend bool operator==(const LatencyDelayEntry&, const LatencyDelayEntry&) = default;
};

/// El informe `latency` del documento de estado. `known` = el motor lo publica con al menos un nodo (audio real o
/// simulado); con `--audio=off` no hay informe y la UI no enseña latencia por ruta.
struct LatencyReport
{
    bool known = false;
    std::uint64_t generation = 0;
    int maxOutputSamples = 0;
    std::unordered_map<std::string, LatencyNodeSamples> nodes; ///< claves del motor: chN.in|pre|trim|out, plN, ndN
    std::vector<LatencyDelayEntry> delays;
};

/// Clave con la que el motor nombra un nodo en `latency` ("ch1.trim", "pl2", "nd7"). Vacía si el id no es de ningún
/// espacio conocido.
[[nodiscard]] std::string latencyNodeKey(NodeId node);

/// WS-073: lo que el documento dice de cada plugin además de lo que pinta el SessionModel: estado de la instancia,
/// bloques saneados y metadatos de la miniatura.
struct PluginStatus
{
    SlotInstance instance = SlotInstance::Ready;
    int nonFiniteBlocks = 0;
    SlotThumbnail thumbnail;
    bool listenBypassKnown = false; ///< WS-220 (b): el documento trae `listenBypass` del plugin
    bool listenBypass = false;      ///< y algún cliente mantiene «Escuchar sin plugin»
    friend bool operator==(const PluginStatus&, const PluginStatus&) = default;
};

/// Lo que la UI necesita del documento de estado, ya en tipos de C++. El SessionModel sólo trae lo que publica el
/// protocolo: canales, plugins (etiqueta, bypass, ref, missing) y snapshots sin valores.
struct ProjectedState
{
    bool valid = false;
    std::uint64_t revision = 0;
    SessionModel session;
    EditionLimits limits;
    EditionUsage usage;
    bool hasUsage = false;
    bool showLocked = false;
    AudioEngineStatus audio;
    /// WS-153: `engine.audio.xruns.total` (cortes de audio que cuentan); nullopt si el motor no lo publica (anterior a
    /// WS-153): entonces se usa overruns + max(driverXruns, callbackGaps), ver projectedXruns().
    std::optional<std::uint64_t> xrunTotal;
    /// WS-153 (fase c): `engine.audio.xruns.since` (desde cuándo cuenta), `last` (el último corte, con su hora) y
    /// `lastSeq` (el historial de `audio.xrunLog` tiene entradas nuevas si cambia). Vacíos con un motor anterior.
    std::optional<CutsSince> xrunSince;
    std::optional<CutEntry> xrunLast;
    std::uint64_t xrunLastSeq = 0;
    LoopbackResult loopback;       ///< WS-054 (b): `engine.audio.loopback` (reposo si el motor no lo publica)
    std::string audioInputDevice;  ///< WS-034 (b): `engine.audio.inputDevice`; vacío = ninguna
    std::string audioOutputDevice; ///< `engine.audio.outputDevice`
    std::optional<AudioDeviceDescription>
        audioDevice; ///< `engine.audio.device` (null = el motor aún no tiene dispositivo)
    std::unordered_map<std::uint32_t, int> pluginLatencySamples;  ///< PluginId::value -> muestras
    std::unordered_map<std::uint32_t, int> channelLatencySamples; ///< ChannelId::value -> muestras
    std::unordered_map<std::uint32_t, int>
        channelCompensationSamples; ///< WS-060 (a): parte de la latencia que añade el PDC al canal
    LatencyReport latency;          ///< WS-060 (a): `latency` (nodos y retardos PDC por conexión)
    std::unordered_map<std::uint32_t, PluginDetail> details;      ///< WS-032: PluginId::value -> parámetros y editor
    std::unordered_map<std::uint32_t, PluginStatus> pluginStatus; ///< WS-073: PluginId::value -> instancia y miniatura
    bool dirty = false;                                           ///< WS-039 (c): `session.dirty`
    std::string sessionPath;                                      ///< WS-039 (c): `session.path`; vacío = sin ruta
    std::string
        sessionImportedFrom; ///< WS-230 (d): `session.importedFrom.path` (archivo antiguo abierto como importación)
    bool sessionReadOnly = false;              ///< WS-198 (c2): `session.readOnly` (sesión de una versión más nueva)
    std::vector<RecentSession> recentSessions; ///< WS-249 (a): `session.recent`
    bool sessionRecovered = false;             ///< WS-249 (a): `session.recovered` no es null
    std::int64_t sessionRecoveredAtMs = 0;     ///< WS-249 (a): `session.recovered.at`
    std::string sessionRecoveredOriginal;      ///< WS-249 (a): `session.recovered.original`; vacío = null
    std::vector<ChannelId> soloed;             ///< WS-025 (b): canales con `channels.<id>.solo`
    EngineLifecycle lifecycle;                 ///< WS-198 (c2): `engine.role` y `engine.uiLoss`
    ScannerState scanner; ///< WS-039 (c): `scanner` (progreso y último resumen del escaneo de plugins)
    NetworkInfo network;  ///< WS-037 (b): `network` (LAN abierta, puerto y direcciones)
    ControlInfo control;  ///< WS-061: `control` (dispositivo MIDI, learn y bindings)
    bool panicOn = false; ///< WS-050 (b): `engine.panic.on`
    std::optional<std::uint64_t> panicSinceMs; ///< `engine.panic.since` (reloj del motor); null = apagado
    /// WS-211 (c): canales cuyo documento trae `inputGainDb` (un motor anterior no la publica; WS-215: basta ésa).
    std::vector<ChannelId> stageGainChannels;
    /// WS-219 (b3): canales cuyo documento trae `listenInput` y, de ésos, los que alguien está escuchando ahora.
    std::vector<ChannelId> listenInputChannels, listeningChannels;
    ListenInfo listen; ///< WS-252 (b): `listen` y `solo` del documento (`known` = el motor los publica)
    /// WS-260 (e5): `modules.<id>` del documento (texto JSON compacto). Vacío si ningún módulo publicó.
    std::map<std::string, std::string, std::less<>> modules;
};

/// Resultado de aplicar un delta.
struct DeltaApplied
{
    enum class Kind : std::uint8_t
    {
        Applied, ///< el documento cambió
        Stale,   ///< revisión ya vista (llegó tarde): se ignora
        Gap,     ///< salto de revisión: hay que pedir `state.get`
        Invalid  ///< una operación no cabe en el documento: hay que pedir `state.get`
    };
    Kind kind = Kind::Applied;
    /// false si el delta sólo toca parámetros, editores, escáner, control o clientes: la vista Rack no cambia.
    bool relevant = true;
    /// El delta toca parámetros, editores o `hasEditor`: la pantalla del plugin cambia aunque el Rack no (WS-032).
    bool details = false;
    /// WS-039 (c): el delta toca `/scanner`: el progreso o el resumen del escaneo cambiaron.
    bool scanner = false;
    /// WS-061: el delta toca `/control`: dispositivo MIDI, learn o bindings (pantalla Ajustes).
    bool control = false;
    /// WS-260 (e5): el delta toca `/modules`: el estado de un módulo cambió (no es relevante para el Rack: no marca
    /// `top`/`channels`/`snapshots`/`chains`).
    bool modules = false;
};

/// Documento de estado en memoria. @thread el que lo use (no es seguro entre hilos) @owner valor
class StateMirror
{
public:
    StateMirror();
    ~StateMirror();
    StateMirror(const StateMirror&) = delete;
    StateMirror& operator=(const StateMirror&) = delete;

    /// Sustituye el documento. false (y se queda sin estado) si el texto no es un objeto JSON.
    bool applyFull(const StateFull& full);
    DeltaApplied applyDelta(const Delta& delta);
    bool hasState() const noexcept;
    std::uint64_t revision() const noexcept;
    /// Convierte el documento actual. `fallbackLimits` se usa si el documento no trae `limits`.
    ProjectedState project(const EditionLimits& fallbackLimits) const;
    /// Sólo `scanner` del documento, barato: el hilo de red lo consulta con cada delta de progreso (WS-039 c).
    ScannerState scanner() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Lista de dispositivos de la respuesta de `audio.listDevices` ({"backends":[{"name","devices":[...]}]}). Ilegible =
/// lista vacía. WS-034 (b): lee también `isInput`, `isOutput` y `error` (null = descrito) de cada dispositivo.
[[nodiscard]] std::vector<AudioDeviceInfo> parseAudioDevices(std::string_view json);

/// Los tipos de la respuesta de `audio.listDevices` con entradas y salidas por separado (WS-022): `name`,
/// `separateInputsAndOutputs`, `inputs`, `outputs`, `defaultInput` y `defaultOutput` (null = ninguno). Ilegible =
/// vacío.
[[nodiscard]] std::vector<AudioBackendDevices> parseAudioBackends(std::string_view json);

/// Respuesta de `audio.describeDevice` o `engine.audio.device` (la misma forma, WS-022). Ilegible = `error` rellena.
[[nodiscard]] AudioDeviceDescription parseAudioDescription(std::string_view json);

/// WS-153 (fase c): respuesta de `audio.xrunLog` ({"entries":[...],"lastSeq","dropped","droppedEvents","since",
/// "capacity"}). false si no es un objeto con `entries`; las entradas de un tipo desconocido se saltan y el resto sale
/// ordenado por `seq`.
[[nodiscard]] bool parseCutsLogReply(std::string_view json, CutsLogReply& out);

/// WS-159 (fase b): respuesta de `system.processes` ({"supported","warmingUp","sort","intervalMs","cpuTotalPercent",
/// "wallTime","processes":[{"name","pid","cpuPercent","memoryMb","self"}]}). false si no es un objeto con `processes`;
/// los procesos sin nombre se saltan. `cpuTotalPercent` null = -1 (no se sabe). El orden es el del motor.
[[nodiscard]] bool parseProcessesReply(std::string_view json, ProcessesSnapshot& out);

/// Respuesta de `plugins.catalog` ({"plugins":[PluginDescription...]}). Entradas ilegibles se saltan; ilegible = vacío.
[[nodiscard]] std::vector<PluginDescription> parsePluginCatalog(std::string_view json);

/// WS-093: clave estable de un tipo de plugin para las miniaturas de catálogo ("FORMATO|uid").
[[nodiscard]] std::string catalogThumbnailKey(const PluginRef& ref);

/// WS-093: `plugins.catalog[].thumbnail.revision` por tipo de plugin (clave de `catalogThumbnailKey`). Sólo entran los
/// tipos con miniatura publicada (`thumbnail` no nulo y revisión > 0). Ilegible = vacío.
[[nodiscard]] std::unordered_map<std::string, std::uint64_t> parseCatalogThumbnailRevisions(std::string_view json);

/// Respuesta de `control.devices` ({"devices":[{"id","name"}]}). Entradas sin id se saltan; ilegible = vacío (WS-061).
[[nodiscard]] std::vector<MidiDeviceInfo> parseMidiDevices(std::string_view json);

/// Respuesta de `scanner.blacklist` ({"files":[{"path","reason","when"}]}). Ilegible = vacío.
[[nodiscard]] std::vector<BlacklistEntry> parseBlacklist(std::string_view json);

/// `removed` de la respuesta de `scanner.unblacklist`; `fallback` si no se puede leer.
[[nodiscard]] bool parseRemovedFlag(std::string_view json, bool fallback);

/// RackState con datos reales: límites y uso del motor, modo SHOW, audio/I/O (con las listas del dispositivo activo
/// sacadas de `devices`) y latencias informadas. connection = Connected. DE CUALQUIER HILO, sin i18n (WS-317): los
/// textos traducidos del Rack quedan vacíos hasta `composeRackTexts()`.
[[nodiscard]] RackState projectRackState(const ProjectedState& state, const std::vector<AudioDeviceInfo>& devices);

/// WS-153: número de cortes de audio que enseña la UI (el mismo que el remoto): `engine.audio.xruns.total` (sobrecargas
/// + llamadas tardías + xruns del driver no fundidos); con un motor anterior a WS-153, overruns + max(driverXruns,
/// callbackGaps) (el máximo evita contar dos veces un hueco que el driver también avisa).
[[nodiscard]] std::uint64_t projectedXruns(const ProjectedState& state) noexcept;

/// Cadena o grafo de un canal con las latencias reportadas por el motor en lugar de las estimadas del mock (las
/// acumuladas por ruta y los retardos de PDC por cable valen 0: el protocolo aún no las publica).
[[nodiscard]] ChainState projectChainState(const ProjectedState& state, ChannelId channel);

/// Código de error del protocolo -> resultado de la UI: show.locked -> Locked, notFound.* y control.notFoundBinding ->
/// NotFound, limit.* -> LimitReached, el resto Invalid.
[[nodiscard]] CommandResult commandResultFor(ErrorCode code) noexcept;

/// Pico lineal (1.0 = 0 dBFS) a dB limitados al rango del medidor.
[[nodiscard]] float linearToMeterDb(float linear) noexcept;
} // namespace backlinedsp::ui
