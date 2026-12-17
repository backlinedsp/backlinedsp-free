#pragma once

// IRackSource sobre el protocolo del motor real (WS-039 a, ADR-0003). Un hilo de red propio posee el cliente, mantiene
// el documento de estado (state.full + delta), lo proyecta a RackState y lo deja en un buzón; update() (hilo de UI)
// sólo recoge el buzón: ni red ni JSON ni esperas. Los comandos se validan en local con lo que el estado ya sabe (modo
// SHOW, ids, argumentos) y se encolan; devuelven Ok de inmediato y el estado sólo cambia cuando llega el delta. La
// respuesta real del motor (límite, ciclo, sidechain...) llega después por setOutcomeListener, en update(). Sin JUCE.

#include "backlinedsp/audio/AudioDevice.h"
#include "backlinedsp/ui/rack/EngineText.h"
#include "backlinedsp/ui/rack/PluginLibraryState.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace backlinedsp::ui
{
/// Respuesta del motor a un comando enviado por la fuente. @thread UI (se entrega desde update())
struct CommandOutcome
{
    std::uint64_t requestId = 0;
    std::string type; ///< "routing.connect", "plugin.bypass"...
    CommandResult result = CommandResult::Ok;
    std::string errorCode;  ///< código estable del protocolo ("routing.cycle"); vacío si fue bien
    std::string message;    ///< texto del motor para mostrar; vacío si fue bien
    std::string data;       ///< JSON de la respuesta ({"nodeId": "pl3"}); vacío si no hay
    std::string catalogKey; ///< WS-093: clave de `plugin.thumbnail {ref}` (catalogThumbnailKey); vacío = otro comando
    /// WS-032 (b): plugin al que iba un `editor.*` (value 0 = otro comando). WS-257 (b): en un `notice`, el plugin del
    /// que habla el aviso (`notice.nodeId`; 0 = no es de un plugin o el motor es anterior).
    PluginId plugin;
    /// WS-148: canal de un `channel.set {in|out}` (sólo si `patchSide` != 0). WS-257 (b): en un `notice`, el canal del
    /// que habla el aviso (`notice.channelId`; 0 = no es de un canal o el motor es anterior).
    ChannelId channel;
    int patchSide = 0; ///< WS-148: 1 = `channel.set {in}`, 2 = `channel.set {out}`, 0 = otro comando
    std::uint64_t loadId =
        0;              ///< WS-223 (b): carga de sesión de la que es el aviso (`type == "notice"`); 0 = no es de carga
    std::string level;  ///< WS-223 (b): "info" | "warning" | "error" (sólo `type == "notice"`)
    std::string reason; ///< WS-253 (b): `notice.reason` del motor ("listenChanged"…); vacío si no lo trae
    /// WS-260 (e5): orden de sendExtensionCommand (0 = otra). Un resultado con ticket no llega a setOutcomeListener: lo
    /// recoge la respuesta de esa orden. `errorCode` es el `moduleCode` si el motor lo trae, si no el de core.
    std::uint64_t ticket = 0;
    /// WS-334 (1b, 2b): `notice.args` o `error.args` tal como llegó (JSON de texto; vacío = el motor no lo manda, o es
    /// el error de un módulo, que conserva su texto). El hilo de red SÓLO lo copia: compone el hilo de mensajes
    /// (`composeEngineText`, `errorTextOf`), ADR-0019 §2.
    std::string args;
};

/// WS-334 (2b): el texto de un error de orden en el idioma de la interfaz: `message` compuesto con `error.args` y las
/// claves `engine.error.*`. Sin `args`, sin clave en el catálogo o sin error, `message` tal cual (el español del
/// motor). Sólo para MOSTRAR, en el hilo de mensajes: la identidad (deduplicación, claves de fila, comparaciones) sigue
/// con `errorCode` y `message`. @thread message
[[nodiscard]] inline std::string errorTextOf(const CommandOutcome& outcome)
{
    return composeEngineText(EngineTextKind::Error, outcome.errorCode, outcome.args, outcome.message);
}

/// WS-302: niveles fijos para capturas de test. Sólo para capturas de test (WS-302); el producto no lo llama.
struct FrozenLevels
{
    std::function<ChannelMeters(ChannelId)> channel; ///< niveles de cada canal; vacío = `ChannelMeters{}`
    std::vector<MeterLevels> outputs;                ///< salidas físicas
    std::optional<MeterLevels> plugin;               ///< nivel que devuelve `pluginMeter` para cualquier plugin
    float cpuPercent = 0.0f;
};

class ProtocolRackSource final : public IRackSource, public IPluginLibrarySource
{
public:
    ProtocolRackSource();
    ~ProtocolRackSource() override;
    ProtocolRackSource(const ProtocolRackSource&) = delete;
    ProtocolRackSource& operator=(const ProtocolRackSource&) = delete;

    /// Empieza a conectar (no bloquea) con host, puerto y token dados. Si cae, reintenta con los mismos.
    void connect(const std::string& host, std::uint16_t port, const std::string& token);
    /// Como backlinedsp-cli: lee `engine.json` (puerto y token) en cada intento, así que sigue a un motor relanzado.
    void connectToDiscovered();
    /// Se despide (`bye`) y para el hilo de red. Idempotente; el destructor lo llama.
    void disconnect();

    /// Hay conexión viva y ya se recibió el estado del motor. Cualquier hilo.
    bool isConnected() const noexcept;
    /// Se recibió algún estado desde que se creó la fuente (se conserva al caer la conexión).
    bool hasState() const noexcept;
    /// `welcome.product` del último motor conectado ("BacklineDSP Free"); vacío antes de conectar.
    const std::string& product() const noexcept;
    /// WS-061: `welcome.engineVersion` del último motor conectado; vacío antes de conectar.
    const std::string& engineVersion() const noexcept;
    /// Revisión del estado proyectado en state().
    std::uint64_t revision() const noexcept;
    /// Dispositivos de la última `audio.listDevices`. Para la pantalla I/O.
    const std::vector<AudioDeviceInfo>& audioDevices() const noexcept;
    /// WS-034 (b): los tipos de la última `audio.listDevices` con entradas y salidas por separado y los dispositivos
    /// del sistema.
    const std::vector<AudioBackendDevices>& audioBackends() const noexcept;
    /// Un único oyente. Se llama en update(), en el hilo de UI.
    void setOutcomeListener(std::function<void(const CommandOutcome&)> listener);

    /// `session.save` (WS-039 c): sin ruta guarda donde estaba la sesión; con ruta, "guardar como". Ok = enviado; la
    /// respuesta del motor llega por setOutcomeListener con tipo "session.save". No lo bloquea el modo SHOW.
    CommandResult saveSession(const std::string& path = {}) override;

    /// `network.set` (WS-037 b): abre (`true`) o cierra la escucha del motor en la red local. El motor cierra y vuelve
    /// a abrir el puerto, así que **todos los clientes se cortan** (también esta fuente, que reconecta sola). Ok =
    /// enviado; el estado (`state().network.lan`) cambia cuando llega el delta. No lo bloquea el modo SHOW.
    CommandResult setLan(bool allow);

    // IRackSource
    const RackState& state() const override;
    ChannelMeters meters(ChannelId channel) const override;
    std::vector<MeterLevels> outputMeters() const override;                 // WS-075: salidas físicas (punto `out`)
    std::optional<MeterLevels> pluginMeter(PluginId plugin) const override; // WS-080: punto `plugins` de `meters`
    std::optional<MeterLevels> listenMeter() const override;                // WS-252 (c): `meters.listen`
    float cpuPercent() const override;
    /// Sólo para capturas de test (WS-302); el producto no lo llama. Con valor, `meters()`, `outputMeters()`,
    /// `pluginMeter()` y `cpuPercent()` devuelven estos niveles; con `std::nullopt`, lo de siempre. Hilo de mensajes.
    void setFrozenLevels(std::optional<FrozenLevels> levels);
    void update(double seconds) override;
    void setListener(std::function<void(const RackChange&)> listener) override;
    void setLinkObserver(std::function<void(const LinkEvent&)> observer) override; // WS-123 (UI)
    [[nodiscard]] bool supportsEditorOwner() const noexcept override;              // WS-123 (UI)

    CommandResult setBypass(PluginId plugin, bool bypass) override;
    CommandResult setChainBypass(ChannelId channel, bool bypass) override;
    CommandResult setMute(ChannelId channel, bool mute) override;
    CommandResult setSolo(ChannelId channel, bool solo) override;
    // WS-252 (b): `listen.set` y `listen.clear`; Unsupported con un motor que no publica `listen`
    CommandResult setListen(const ListenRequest& request) override;
    CommandResult clearListen() override;
    CommandResult setTrimDb(ChannelId channel, float gainDb) override;
    // WS-211 (c): `channel.set {inputGainDb}` (vale con SHOW) y los medidores de etapa bajo demanda (WS-215: sin la
    // ganancia de salida de la cadena)
    CommandResult setInputGainDb(ChannelId channel, float gainDb) override;
    void setStageMetersWanted(bool wanted) override;
    /// Pruebas: cuántas veces se pidieron (suscripción con `channelIn`) y se soltaron los medidores de etapa.
    [[nodiscard]] int stageMeterSubscriptions() const noexcept;
    [[nodiscard]] int stageMeterReleases() const noexcept;
    [[nodiscard]] bool stageMetersWanted() const noexcept;
    /// WS-219 (b3): «Escuchar entrada». `on: true` manda `channel.listenInput`; repetirla es la renovación, que manda
    /// el temporizador de la pantalla de plugin cada `kInputListenRenewMs` desde el hilo de mensajes (nunca el de red:
    /// una interfaz colgada caduca a los 2 s). `on: false` la suelta una sola vez.
    CommandResult setInputListen(ChannelId channel, bool on) override;
    [[nodiscard]] bool inputListenRefused(ChannelId channel) const override;
    /// Pruebas: renovaciones enviadas (órdenes `on: true` repetidas sobre una retención ya tomada).
    [[nodiscard]] int inputListenRenewals() const noexcept;
    /// WS-220 (b): «Escuchar sin plugin». `on: true` manda `plugin.listenBypass` (repetirla es la renovación, igual que
    /// arriba); `on: false` la suelta una sola vez. Unsupported si el motor no publica `plugins.<id>.listenBypass` o
    /// contestó que no conoce la orden (entonces la pantalla usa `plugin.bypass`, como antes).
    CommandResult setPluginListen(PluginId plugin, bool on) override;
    /// Pruebas: renovaciones de `plugin.listenBypass` enviadas.
    [[nodiscard]] int pluginListenRenewals() const noexcept;
    [[nodiscard]] std::uint64_t connectionEpoch() const override;
    CommandResult movePlugin(PluginId plugin, ChannelId destination, int gapIndex) override;
    CommandResult copyPlugin(PluginId plugin, ChannelId destination, int gapIndex) override;
    CommandResult removePlugin(PluginId plugin) override;
    CommandResult addPlugin(ChannelId channel, const std::string& label) override;
    CommandResult addChannel(const std::string& name) override;
    CommandResult removeChannel(ChannelId channel) override;                          // WS-039 (c): channel.remove
    CommandResult renameChannel(ChannelId channel, const std::string& name) override; // WS-114 (c): channel.set {name}
    CommandResult setChannelColour(ChannelId channel, std::uint32_t argb) override;   // WS-114 (c): channel.set {color}
    [[nodiscard]] bool supportsChannelMove() const noexcept override // WS-114 (c) / WS-135: el motor ya ordena canales
    {
        return true;
    }
    CommandResult moveChannel(ChannelId channel, int index) override; // WS-135: channel.move
    CommandResult changeDevice(const std::string& deviceName) override;
    CommandResult selectAudioDevice(const AudioDeviceInfo& device) override;
    CommandResult selectAudioDevices(const AudioDeviceDescription& description) override; // WS-034 (b)
    CommandResult setSampleRate(double rate) override;
    CommandResult setBufferSize(int frames) override;
    CommandResult setPatchInput(ChannelId channel, int physical, bool assigned) override;
    CommandResult setPatchOutput(ChannelId channel, int physical, bool assigned) override;
    CommandResult setChannelPatch(ChannelId channel, bool input, const std::vector<int>& ports) override; // WS-148
    CommandResult setChannelOutBus(ChannelId channel, ChannelId bus,
                                   const std::optional<std::vector<int>>& ports = std::nullopt) override; // WS-166
    CommandResult addGroupFrom(ChannelId channel, const std::string& name) override;                      // WS-166
    void setPatchRejectedListener(std::function<void(const PatchRejection&)> listener) override;          // WS-148
    CommandResult resetXruns() override;
    // WS-153: audio.xrunLog (vale en SHOW). La respuesta se suma a cutsLog() en update().
    CommandResult requestXrunLog(std::uint64_t sinceSeq) override;
    const CutsLog& cutsLog() const override;
    // WS-159: system.processes (vale en SHOW; sólo informa). La respuesta se guarda en processes() en update().
    CommandResult requestProcesses(int top, ProcessSort sort) override;
    const ProcessesSnapshot& processes() const override;
    // WS-051 (b): diagnostics.save / diagnostics.report (valen en SHOW). El resultado llega en update().
    CommandResult saveDiagnostics(const std::optional<std::string>& path = std::nullopt) override;
    CommandResult diagnosticsReport() override;
    const DiagnosticsState& diagnostics() const override;
    // WS-083: chain.exportRfx / chain.importRfx. El resultado llega en update().
    CommandResult exportChain(ChannelId channel, const std::string& path, bool includeState) override;
    CommandResult importChain(ChannelId channel, const std::string& path) override;
    const ChainTransferResult& chainTransfer() const override;
    CommandResult setLatencyBudgetMs(float ms) override; // WS-048 (b): session.set {latencyBudgetMs}
    // WS-249 (a): sesiones (nueva, abrir, guardar como, volver a lo guardado) y recientes
    CommandResult newSession() override;
    CommandResult loadSession(const std::string& path) override;
    CommandResult saveSessionAs(const std::string& path) override;
    CommandResult revertSession() override;
    CommandResult removeRecentSession(const std::string& path) override;
    CommandResult clearRecentSessions() override;
    CommandResult startLoopback() override;
    CommandResult cancelLoopback() override; // WS-054 (b)
    CommandResult stepSnapshot(int delta) override;
    CommandResult saveSnapshot(const std::string& name) override;
    CommandResult updateSnapshot(SnapshotId id) override;
    CommandResult recallSnapshot(SnapshotId id) override;
    CommandResult renameSnapshot(SnapshotId id, const std::string& name) override;
    CommandResult setSnapshotColour(SnapshotId id, std::uint32_t argb) override;
    /// WS-025 (b): `snapshot.setKeyTrigger`. Texto vacío = quitar la tecla. Bloqueado por el modo SHOW (WS-103).
    CommandResult setSnapshotKeyTrigger(SnapshotId id, const std::string& keyTrigger) override;
    CommandResult setSnapshotTrigger(SnapshotId id, std::optional<MidiProgramChange> trigger) override;
    CommandResult deleteSnapshot(SnapshotId id) override;
    CommandResult setShowMode(bool on) override;
    ChainState chainState(ChannelId channel) const override;
    CommandResult connect(ChannelId channel, Endpoint from, Endpoint to, InputPort port) override;
    CommandResult disconnect(ChannelId channel, Endpoint from, Endpoint to, InputPort port) override;
    CommandResult addSumNode(ChannelId channel) override;
    CommandResult removeHostNode(ChannelId channel, NodeId node) override;
    using IRackSource::addSend; // la sobrecarga de tres argumentos (sin nivel inicial)
    CommandResult addSend(ChannelId channel, SendTarget target, bool pre, std::optional<float> gainDb,
                          std::optional<bool> mute) override;
    CommandResult setSendTarget(ChannelId channel, NodeId send, SendTarget target) override; // WS-162
    CommandResult addBusWithPlugin(const BusWithPluginRequest& request) override;            // WS-162
    CommandResult removeSend(ChannelId channel, NodeId send) override;
    CommandResult setSendLevel(ChannelId channel, NodeId send, float gainDb, bool mute) override;
    CommandResult setSendPre(ChannelId channel, NodeId send, bool pre) override;
    CommandResult setSendTap(ChannelId channel, NodeId send, const SendTap& tap) override; // WS-166 (b)
    CommandResult addBus(const std::string& name, int width) override;
    CommandResult toLinear(ChannelId channel) override;
    // Pantalla del plugin (WS-032 a): param.set, param.gesture, editor.open/show/hide/close y plugin.replace.
    PluginDetail pluginDetail(PluginId plugin) const override;
    CommandResult setParam(ParamAddress address, float normalized) override;
    CommandResult paramGesture(ParamAddress address, GesturePhase phase) override;
    CommandResult openEditor(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus) override;
    CommandResult showEditor(PluginId plugin, const EditorFocus& focus) override;
    CommandResult showEditorAt(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus) override;
    CommandResult hideEditor(PluginId plugin) override;
    CommandResult closeEditor(PluginId plugin) override;
    CommandResult replacePlugin(PluginId plugin, const PluginRef& with) override;
    // Miniaturas (WS-073): plugin.thumbnail. La respuesta no se reenvía como CommandOutcome: llega por
    // thumbnailPayload() y RackChange::thumbnails.
    CommandResult requestThumbnail(PluginId plugin, int maxWidth) override;
    std::shared_ptr<const ThumbnailPayload> thumbnailPayload(PluginId plugin) const override;
    // Control MIDI (WS-061): control.devices al conectar y bajo demanda, control.setDevice, control.learn.* y
    // control.binding.remove (más snapshot.setTrigger para quitar el Program Change de la pantalla Snapshots).
    const std::vector<MidiDeviceInfo>& midiDevices() const override;
    CommandResult refreshMidiDevices() override;
    CommandResult setMidiDevice(const std::string& id) override;
    CommandResult learnSnapshot(SnapshotId id) override;
    CommandResult cancelLearn() override;
    CommandResult removeSnapshotBinding(SnapshotId id) override;
    // Pánico (WS-050 b): panic.set (nunca bloqueado por SHOW) y el MIDI learn del pánico (bloqueado en SHOW).
    CommandResult setPanic(bool on) override;
    CommandResult learnPanic() override;
    CommandResult removePanicBinding() override;
    // Modo Mapping (WS-114 d): control.learn.start genérico (con sustitución del binding re-aprendido),
    // control.binding.add/update/remove.
    CommandResult learnBinding(const ControlAction& action, const std::string& label,
                               std::optional<std::uint32_t> replaceBinding = std::nullopt) override;
    CommandResult addBinding(const MidiSource& source, const ControlAction& action, const std::string& label) override;
    CommandResult updateBinding(std::uint32_t bindingId, const std::optional<MidiSource>& source,
                                const std::optional<ControlAction>& action,
                                const std::optional<std::string>& label) override;
    CommandResult removeBinding(std::uint32_t bindingId) override;

    // WS-260 (e5): módulos del motor (`welcome.modules` y `modules.<id>`) y sus órdenes `<módulo>.<orden>`. La
    // respuesta llega una vez, en update() (hilo de mensajes), nunca desde el hilo de red ni tras destruir la fuente.
    /// @thread main @blocking no. Vacío sin conexión (se vacía al perderla).
    [[nodiscard]] const EngineModules& engineModules() const override;
    /// @thread main @blocking no. Precedencia: Invalid (sin enlace, tipo mal formado, datos que no son un objeto) antes
    /// que Unsupported (módulo que no está en `welcome.modules` de la conexión actual); ver IRackSource.
    CommandResult sendExtensionCommand(std::string type, std::string jsonData,
                                       std::function<void(const ExtensionReply&)> onReply) override;

    // IPluginLibrarySource (WS-039 c): plugins.catalog y scanner.blacklist se piden al conectar y cuando acaba un
    // escaneo; el progreso sale de state.full.scanner. Los comandos viajan por el mismo socket que los del Rack.
    const std::vector<PluginDescription>& catalog() const override;
    const ScannerState& scanner() const override;
    std::vector<BlacklistEntry> blacklist() const override;
    CommandResult startScan(bool rescanAll) override;
    void setExtraScanPaths(std::vector<std::string> paths) override; // WS-087
    CommandResult cancelScan() override;
    CommandResult unblacklist(const std::string& path) override;
    CommandResult addPlugin(ChannelId channel, const PluginRef& plugin, int gapIndex) override;
    CommandResult addPluginPlaced(ChannelId channel, const PluginRef& plugin,
                                  const PluginPlace& place) override; // WS-203
    void setLibraryListener(std::function<void()> listener) override;
    // WS-093: miniaturas de catálogo con el motor real (`plugins.catalog[].thumbnail`, `plugin.thumbnail {ref}`).
    std::uint64_t catalogThumbnailRevision(const PluginRef& plugin) const override;
    CommandResult requestCatalogThumbnail(const PluginRef& plugin, int maxWidth) override;
    std::shared_ptr<const ThumbnailPayload> catalogThumbnail(const PluginRef& plugin) const override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace backlinedsp::ui
