#pragma once

// Motor simulado de WS-031: carga una sesión .backline (el fixture de WS-015), anima medidores y acepta comandos. Sin
// JUCE. Se sustituye por la fuente real (protocolo, WS-017/WS-032) sin cambiar la vista.

#include "backlinedsp/session/SessionModel.h"
#include "backlinedsp/ui/rack/MockPluginLibrary.h"
#include "backlinedsp/ui/rack/PluginLibraryState.h"
#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace backlinedsp::ui
{
/// Cuánto contenido de demostración se añade a la sesión cargada.
enum class MockScenario
{
    FixtureOnly, ///< tal cual el archivo
    Demo,        ///< + 5.º canal, cadenas algo más llenas y 2 snapshots (muestra canal en gris y slot fuera de límite)
    Stress,      ///< 5 canales con 5 slots cada uno (medida de CPU)
    Six,         ///< Demo + 6.º canal (WS-187: seis canales activos en la Free sin tope)
    Big          ///< 16 canales y 40 plugins (WS-187: sesión grande sin tope de la Free)
};

class MockEngine final : public IRackSource, public IPluginLibrarySource
{
public:
    explicit MockEngine(SessionModel session, EditionLimits limits = kFreeEditionLimits);

    /// Carga un .backline; en error devuelve false y deja `error` con el motivo.
    static bool loadFile(const std::filesystem::path& file, MockScenario scenario, EditionLimits limits,
                         std::unique_ptr<MockEngine>& out, std::string& error);

    /// Añade el contenido de demostración a una sesión. Pura.
    static void applyScenario(SessionModel& session, MockScenario scenario);

    // IRackSource
    const RackState& state() const override
    {
        return state_;
    }
    ChannelMeters meters(ChannelId channel) const override;
    std::vector<MeterLevels> outputMeters() const override;                 // WS-075
    std::optional<MeterLevels> pluginMeter(PluginId plugin) const override; // WS-080 (simulado)
    std::optional<MeterLevels> listenMeter() const override;                // WS-252 (c) (simulado)
    float cpuPercent() const override
    {
        return cpu_;
    }
    void update(double seconds) override;
    void setListener(std::function<void(const RackChange&)> listener) override
    {
        listener_ = std::move(listener);
    }

    CommandResult setBypass(PluginId plugin, bool bypass) override;
    CommandResult setChainBypass(ChannelId channel, bool bypass) override;
    CommandResult setMute(ChannelId channel, bool mute) override;
    CommandResult setSolo(ChannelId channel, bool solo) override;
    // WS-252 (b): bus de escucha simulado. Por defecto el «motor» no la publica (uno anterior a WS-252: Unsupported y
    // `RackState::listen.known` falso); `setListenPublished(true)` la activa para las pruebas. Las salidas de escucha
    // son válidas con 1 o 2 (desde 1, sin repetir, dentro de las del dispositivo simulado y sin ser las de un canal);
    // cambiar las salidas con algún solo puesto los quita, como el motor (`solo.cleared`).
    CommandResult setListen(const ListenRequest& request) override;
    CommandResult clearListen() override;
    void setListenPublished(bool published);
    CommandResult setTrimDb(ChannelId channel, float gainDb) override;
    // WS-211 (c): ganancia de entrada (con SHOW vale: es mezcla) y medidores de etapa (WS-215: sin la de salida)
    CommandResult setInputGainDb(ChannelId channel, float gainDb) override;
    void setStageMetersWanted(bool wanted) override;
    // WS-219 (b3): «Escuchar entrada» simulada: una retención propia (y la de «otro cliente» a voluntad), el motor que
    // la publica o no, la entrada que no se oye (`channel.inputNotAudible`) y las órdenes recibidas (true/false, en
    // orden).
    CommandResult setInputListen(ChannelId channel, bool on) override;
    void setInputListenPublished(bool published);
    [[nodiscard]] bool inputListenRefused(ChannelId channel) const override;
    void setOtherClientListening(ChannelId channel, bool on);
    void setInputNotAudible(ChannelId channel, bool notAudible);
    [[nodiscard]] const std::vector<std::pair<ChannelId, bool>>& inputListenOrders() const noexcept
    {
        return inputListenOrders_;
    }
    [[nodiscard]] bool inputListenHeld(ChannelId channel) const;
    // WS-220 (b): «Escuchar sin plugin» simulada (`plugin.listenBypass`): no toca el `bypass` guardado. Sin
    // `setPluginListenPublished(true)` es un motor anterior (Unsupported, la pantalla usa `plugin.bypass`).
    CommandResult setPluginListen(PluginId plugin, bool on) override;
    void setPluginListenPublished(bool published);
    void setOtherClientListeningPlugin(PluginId plugin, bool on);
    /// Como la caducidad del motor (2 s sin renovar): suelta la retención propia sin que la pantalla lo pida.
    void expirePluginListen(PluginId plugin);
    [[nodiscard]] bool pluginListenHeld(PluginId plugin) const;
    /// Simula una caída y recuperación de la conexión: el motor suelta las retenciones y la época cambia.
    void simulateReconnect();
    /// Sólo pruebas (WS-229): al reasignar el estado publicado, los canales ANTIGUOS se conservan «envenenados» (id y
    /// nombre inválidos) en vez de liberarse o reutilizarse: quien siga usando una referencia a `state().channels[i]`
    /// tomada antes de una orden que reasigna el estado lee veneno siempre (no «1 de cada 6 veces»).
    void setPoisonReplacedState(bool on)
    {
        poisonReplaced_ = on;
    }
    [[nodiscard]] std::uint64_t connectionEpoch() const override
    {
        return epoch_;
    }
    /// Sólo para pruebas: las órdenes `setBypass` recibidas (plugin, valor), aceptadas o no, en orden.
    [[nodiscard]] const std::vector<std::pair<PluginId, bool>>& bypassOrders() const noexcept
    {
        return bypassOrders_;
    }
    [[nodiscard]] const std::vector<std::pair<PluginId, bool>>& pluginListenOrders() const noexcept
    {
        return pluginListenOrders_;
    }
    /// Sólo para pruebas: cuántas órdenes de ganancia de etapa aceptó (Ok) y cuántas veces se pidieron y se soltaron
    /// los medidores de etapa.
    [[nodiscard]] int stageGainOrders() const noexcept
    {
        return stageGainOrders_;
    }
    [[nodiscard]] bool stageMetersWanted() const noexcept
    {
        return stageMetersWanted_;
    }
    [[nodiscard]] int stageMeterSubscriptions() const noexcept
    {
        return stageSubscriptions_;
    }
    [[nodiscard]] int stageMeterReleases() const noexcept
    {
        return stageReleases_;
    }
    /// El motor simulado publica la clave de ganancia de entrada (`inputGainDb`) sólo si se le pide:
    /// por defecto se comporta como un motor anterior (las celdas no salen y la Cadena y la pantalla de plugin son las
    /// de siempre), así que las pruebas que no son de WS-211 no cambian. La demo y las pruebas de WS-211 lo encienden.
    void setStageGainsPublished(bool published);
    CommandResult movePlugin(PluginId plugin, ChannelId destination, int gapIndex) override;
    CommandResult copyPlugin(PluginId plugin, ChannelId destination, int gapIndex) override;
    CommandResult removePlugin(PluginId plugin) override;
    CommandResult addPlugin(ChannelId channel, const std::string& label) override;
    /// Sólo pruebas (WS-225 b): sustituye la sesión entera, como cargar otra (`session.id` y ids de canal pueden
    /// repetirse o no) y avisa a la vista de que todo cambió.
    /// Con `notify` false el estado cambia sin avisar al oyente (como `session.new` en el motor real, cuyo cambio de
    /// `sessionId` no genera ningún `RackChange` por sí solo).
    void replaceSession(SessionModel session, bool notify = true);
    CommandResult addChannel(const std::string& name) override;
    CommandResult removeChannel(ChannelId channel) override;                          // WS-039 (c)
    CommandResult renameChannel(ChannelId channel, const std::string& name) override; // WS-114 (c)
    CommandResult setChannelColour(ChannelId channel, std::uint32_t argb) override;   // WS-114 (c)
    [[nodiscard]] bool supportsChannelMove() const noexcept override                  // WS-114 (c) / WS-135
    {
        return moveSupported_;
    }
    CommandResult moveChannel(ChannelId channel, int index) override; // WS-114 (c) / WS-135
    /// Sólo para pruebas: simula un motor sin `channel.move` (los controles de orden salen atenuados).
    void setSupportsChannelMove(bool supported) noexcept
    {
        moveSupported_ = supported;
    }
    /// Sólo para pruebas (como `setDeferEditorShow`): el trim (`channel.set {gainDb}`) responde Ok pero no se aplica
    /// hasta `completeDeferredChannelSets()`, como el motor real, cuyo estado llega con el delta.
    void setDeferChannelSet(bool defer) noexcept
    {
        deferChannelSet_ = defer;
    }
    void completeDeferredChannelSets();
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
    void setPatchRejectedListener(std::function<void(const PatchRejection&)> listener) override
    {
        patchRejected_ = std::move(listener);
    }
    /// Sólo para pruebas (WS-148): `setChannelPatch` responde Ok pero no se aplica hasta `completeDeferredPatches()`
    /// (o se rechaza con `rejectDeferredPatches`), como el motor real, cuyo estado llega con el delta.
    void setDeferPatch(bool defer) noexcept
    {
        deferPatch_ = defer;
    }
    /// Aplica en orden las órdenes de patch aplazadas; las que ya no valen se descartan sin avisar.
    void completeDeferredPatches();
    /// El motor rechaza las aplazadas: no cambia nada y se avisa al oyente por cada una.
    void rejectDeferredPatches(CommandResult result = CommandResult::Invalid, const std::string& message = {});
    CommandResult resetXruns() override;
    CommandResult cancelLoopback() override; // WS-054 (b)
    // Informe de diagnóstico simulado (WS-051 b): responde al instante y no toca el disco.
    CommandResult saveDiagnostics(const std::optional<std::string>& path = std::nullopt) override;
    CommandResult diagnosticsReport() override;
    const DiagnosticsState& diagnostics() const override
    {
        return diagnostics_;
    }
    /// Sólo para pruebas y capturas (WS-051 b): la carpeta "por defecto" donde dice haber guardado.
    void setDiagnosticsFolder(const std::string& folder)
    {
        diagnosticsFolder_ = folder;
    }
    /// Sólo para pruebas: el próximo guardado falla con este motivo (como `session.io`); "" lo desactiva.
    void failNextDiagnostics(const std::string& reason)
    {
        diagnosticsFailure_ = reason;
    }
    /// Sólo para pruebas: rutas explícitas recibidas (una cadena vacía = ruta por defecto).
    const std::vector<std::string>& diagnosticsSaveCalls() const noexcept
    {
        return diagnosticsSaves_;
    }
    // Plantillas de canal simuladas (WS-083): usan el mismo escritor y lector de `.RfxChain` que el motor, sin catálogo
    // (todo lo que se importa queda como `missing`). Responden al instante.
    CommandResult exportChain(ChannelId channel, const std::string& path, bool includeState) override;
    CommandResult importChain(ChannelId channel, const std::string& path) override;
    const ChainTransferResult& chainTransfer() const override
    {
        return chainTransfer_;
    }
    // Sólo para pruebas (WS-320): fallos del flujo de plantillas y de copiar cadena.
    /// `removePlugin` responde Ok pero no quita nada (el motor tarda): el paso «Quitando» no avanza.
    void setDeferPluginRemoval(bool defer) noexcept
    {
        deferPluginRemoval_ = defer;
    }
    /// `importChain` responde Ok pero no publica resultado (el motor no contesta).
    void setDeferChainImport(bool defer) noexcept
    {
        deferChainImport_ = defer;
    }
    /// El siguiente `importChain` publica un fallo con ese código y texto (código vacío = sin código).
    void failNextImport(std::string code, std::string error)
    {
        failImport_ = true;
        failImportCode_ = std::move(code);
        failImportError_ = std::move(error);
    }
    /// `copyPlugin` responde `result` desde la copia número `afterOk` + 1 (0 = desde la primera).
    void failCopyPluginAfter(int afterOk, CommandResult result) noexcept
    {
        copyOkBudget_ = afterOk;
        copyFailure_ = result;
    }
    CommandResult setLatencyBudgetMs(float ms) override; // WS-048 (b)
    CommandResult startLoopback() override;
    CommandResult stepSnapshot(int delta) override;
    CommandResult saveSnapshot(const std::string& name) override;
    CommandResult updateSnapshot(SnapshotId id) override;
    CommandResult recallSnapshot(SnapshotId id) override;
    CommandResult renameSnapshot(SnapshotId id, const std::string& name) override;
    CommandResult setSnapshotColour(SnapshotId id, std::uint32_t argb) override;
    CommandResult setSnapshotTrigger(SnapshotId id, std::optional<MidiProgramChange> trigger) override;
    CommandResult deleteSnapshot(SnapshotId id) override;
    CommandResult setShowMode(bool on) override;
    // Control MIDI simulado (WS-061): dos dispositivos de ejemplo; el learn "recibe" un Program Change en el segundo
    // update() tras armarse (canal 1, el primer programa libre) y sustituye al que tuviera el snapshot.
    const std::vector<MidiDeviceInfo>& midiDevices() const override
    {
        return midiDevices_;
    }
    CommandResult refreshMidiDevices() override;
    CommandResult setMidiDevice(const std::string& id) override;
    CommandResult learnSnapshot(SnapshotId id) override;
    CommandResult cancelLearn() override;
    CommandResult removeSnapshotBinding(SnapshotId id) override;
    // Pánico simulado (WS-050 b): nunca lo bloquea el modo SHOW; "aprender" crea un binding Nota en el segundo
    // update().
    CommandResult setPanic(bool on) override;
    CommandResult learnPanic() override;
    CommandResult removePanicBinding() override;
    // Modo Mapping (WS-114 d): asignaciones genéricas simuladas. El learn "recibe" en el segundo update() un mensaje
    // que depende de la acción (Recuperar: Program Change; parámetro, bypass y mute: CC desde el 20; paso y pánico:
    // nota) y, con `replaceBinding`, quita el binding re-aprendido.
    CommandResult learnBinding(const ControlAction& action, const std::string& label,
                               std::optional<std::uint32_t> replaceBinding = std::nullopt) override;
    CommandResult addBinding(const MidiSource& source, const ControlAction& action, const std::string& label) override;
    CommandResult updateBinding(std::uint32_t bindingId, const std::optional<MidiSource>& source,
                                const std::optional<ControlAction>& action,
                                const std::optional<std::string>& label) override;
    CommandResult removeBinding(std::uint32_t bindingId) override;
    /// Sólo pruebas y capturas: "llega" un mensaje MIDI. Lo anota como `control.lastMessage` y lo aplica a los bindings
    /// que coincidan (CC o nota sobre parámetro, bypass y mute), como haría el motor.
    void simulateMidi(const MidiActivity& message);
    /// WS-037 (b): red local simulada para el panel de emparejamiento (el mock no escucha en ninguna red).
    void setNetwork(const NetworkInfo& network)
    {
        network_ = network;
        state_.network = network;
    }
    // Cadena / grafo (WS-044)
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
    // Pantalla del plugin (WS-032 a): parámetros simulados (con grupos, un booleano, uno por pasos, uno oculto y un
    // medidor de sólo lectura) y un editor "abierto/oculto/cerrado" como estado.
    PluginDetail pluginDetail(PluginId plugin) const override;
    CommandResult setParam(ParamAddress address, float normalized) override;
    CommandResult paramGesture(ParamAddress address, GesturePhase phase) override;
    CommandResult openEditor(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus) override;
    CommandResult showEditor(PluginId plugin, const EditorFocus& focus) override;
    CommandResult showEditorAt(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus) override;
    CommandResult hideEditor(PluginId plugin) override;
    CommandResult closeEditor(PluginId plugin) override;
    CommandResult replacePlugin(PluginId plugin, const PluginRef& with) override;
    // Miniaturas (WS-073): `plugin.thumbnail` simulado. Responde en el acto con RGBA crudo (kMimeRgba) generado a
    // partir del id y la revisión; sin miniatura publicada (`setThumbnail(id, false)`) responde `none`.
    CommandResult requestThumbnail(PluginId plugin, int maxWidth) override;
    std::shared_ptr<const ThumbnailPayload> thumbnailPayload(PluginId plugin) const override;
    /// Sólo para pruebas y capturas (WS-073): publica (o quita) la miniatura del plugin; cada llamada con `true` sube
    /// la revisión (el motor real lo hace al recapturar).
    void setThumbnail(PluginId plugin, bool present);
    /// Sólo para pruebas y capturas (WS-073): estado de la instancia y bloques saneados que publica el plugin.
    void setSlotInstance(PluginId plugin, SlotInstance instance);
    /// Sólo para pruebas (WS-271 c): marca o desmarca que el plugin «falta» en esta máquina (`SlotView.missing`).
    void setSlotMissing(PluginId plugin, bool missing);
    void setNonFiniteBlocks(PluginId plugin, int blocks);
    /// Sólo para pruebas (WS-073): cuántas `requestThumbnail` llegaron y la última.
    /// WS-209 (c): los plugins para los que se pidió miniatura, en orden de petición (una entrada por petición).
    [[nodiscard]] const std::vector<PluginId>& thumbnailRequestedPlugins() const noexcept
    {
        return thumbnailRequestedPlugins_;
    }
    int thumbnailRequestCount() const noexcept
    {
        return thumbnailRequests_;
    }
    int lastThumbnailWidth() const noexcept
    {
        return lastThumbnailWidth_;
    }

    /// Sólo para pruebas: una orden de editor tal como llegó al motor simulado.
    struct EditorCall
    {
        enum class Kind
        {
            Open,
            Show,
            Hide,
            Close
        };
        Kind kind = Kind::Open;
        PluginId plugin;
        EditorPlacement placement;  ///< en Open y en Show con colocación (`showEditorAt`)
        EditorFocus focus;          ///< en Open y Show
        bool withPlacement = false; ///< WS-092: el Show llevaba `placement`
    };
    const std::vector<EditorCall>& editorCalls() const noexcept
    {
        return editorCalls_;
    }
    /// Sólo para pruebas: fuerza que un plugin tenga o no editor nativo (por defecto, el del catálogo o, si no está,
    /// los de id impar).
    void setHasEditor(PluginId plugin, bool hasEditor);
    // --- WS-123 (UI): dueño de la ventana del editor y avisos del enlace, sólo para pruebas ---
    /// Activa (true) que el mock se comporte como la conexión local del motor real: aplica `focus.ownerWindow` al crear
    /// o mostrar una ventana oculta y lo publica en `placement.owner`. Por defecto false (sin dueños, como un remoto).
    void setEditorOwnerSupport(bool on) noexcept
    {
        ownerSupport_ = on;
    }
    [[nodiscard]] bool supportsEditorOwner() const noexcept override
    {
        return ownerSupport_;
    }
    /// Fuerza el `owner` publicado de un editor (0 = lo soltó la app o el SO).
    void setEditorOwner(PluginId plugin, std::uint64_t owner);
    /// Estado del enlace que publica `state().connection`.
    void simulateConnection(ConnectionStatus status);
    void setLinkObserver(std::function<void(const LinkEvent&)> observer) override
    {
        linkObserver_ = std::move(observer);
    }
    /// Dispara un aviso del enlace (lo que haría ProtocolRackSource al enviar una orden, recibir su respuesta o un
    /// pong).
    void simulateLinkEvent(LinkEvent event);
    void simulateCommandSending(const std::string& type)
    {
        LinkEvent e;
        e.kind = LinkEvent::Kind::CommandSending;
        e.type = type;
        simulateLinkEvent(e);
    }
    void simulateCommandFinished(const std::string& type)
    {
        LinkEvent e;
        e.kind = LinkEvent::Kind::CommandFinished;
        e.type = type;
        simulateLinkEvent(e);
    }
    void simulatePong(bool busy, std::int64_t atMs = 0)
    {
        LinkEvent e;
        e.kind = LinkEvent::Kind::Pong;
        e.busy = busy;
        e.atMs = atMs;
        simulateLinkEvent(e);
    }

    /// Sólo para pruebas (WS-092): el HWND que el motor devolverá en `result.window` de los próximos `openEditor` y
    /// `showEditorAt` (0 = no lo devuelve). Sale por `pluginDetail().editorWindow`.
    void setEditorHandleOnOpen(std::int64_t handle) noexcept
    {
        handleOnOpen_ = handle;
    }
    /// Sólo para pruebas (WS-113, simula WS-115): tamaño natural del editor (se publica como `editorSize`). Con él,
    /// `editor.open`/`show` con `width`/`height` mayores que 0 y `fit` auto escalan (0,05 de paso, mínimo 0,5) o
    /// recortan, con 0 la ventana toma su tamaño natural, y el `placement` publicado lleva `scale` y `clipped`.
    void setEditorNaturalSize(PluginId plugin, int width, int height, bool resizable = false, bool scalable = true);
    /// Sólo para pruebas (WS-209 c): con `false` el detalle del plugin NO publica `editorSize` (`known = false`) aunque
    /// el motor simulado lo conozca y ajuste el editor con él: es el primer uso de ese tipo de plugin en la máquina.
    void setEditorSizePublished(PluginId plugin, bool published);
    /// Sólo para pruebas (WS-209 c): el ancho de la ventana del editor que se publica (`editors[id].bounds`) aunque se
    /// haya pedido otro; con él se simula un editor escalado por el ALTO (contenido que llena el alto y deja ancho
    /// libre). 0 = el pedido.
    void setEditorPublishedWidth(PluginId plugin, int width);
    /// Sólo para pruebas (WS-128): con `true`, `editor.show` se registra y responde Ok pero la ventana sigue oculta
    /// hasta `completeDeferredEditorShows()` (el motor real responde de forma asíncrona).
    void setDeferEditorShow(bool defer) noexcept
    {
        deferEditorShow_ = defer;
    }
    /// Aplica los `editor.show` diferidos (las ventanas pasan a visibles).
    void completeDeferredEditorShows();
    /// Sólo para pruebas (WS-113): el usuario arrastra la ventana del editor a otra posición (el motor real publica
    /// `editors[id].bounds` al moverla).
    void simulateEditorMoved(PluginId plugin, int x, int y);
    /// Sólo para pruebas (WS-179 b): el usuario redimensiona la ventana del editor (bounds publicados).
    void simulateEditorResized(PluginId plugin, int width, int height);
    /// Sólo para pruebas (WS-113): el usuario cierra la ventana del editor con el botón de su marco (`close` = la
    /// destruye; si no, queda oculta).
    void simulateEditorClosedByUser(PluginId plugin, bool close);
    /// Sólo para pruebas (WS-092): el motor rechaza los `editor.open` de ese plugin con ese texto ("" = deja de
    /// rechazar). El rechazo queda como `editorError` del detalle, igual que con el motor real.
    void setRejectEditorOpen(PluginId plugin, const std::string& text, const std::string& code = {});
    /// Sólo para pruebas (WS-155): el motor rechaza `editor.close` de ese plugin (responde Invalid y la ventana sigue
    /// como estaba). `false` deja de rechazar.
    void setRejectEditorClose(PluginId plugin, bool reject);
    /// Sólo para pruebas (WS-179 b): el motor responde Ok a `editor.show {bounds}` de ese plugin pero no mueve la
    /// ventana (un motor que no hace caso o la recoloca en otro sitio). `false` deja de ignorar.
    void setIgnoreEditorPlacement(PluginId plugin, bool ignore);
    /// Sólo para pruebas (WS-179 b, ronda 4): el motor RECHAZA `editor.hide` de ese plugin (responde Invalid y la
    /// ventana sigue a la vista) o lo ACEPTA sin ocultar nada (responde Ok y la ventana sigue `Visible`).
    void setRejectEditorHide(PluginId plugin, bool reject);
    void setIgnoreEditorHide(PluginId plugin, bool ignore);
    /// Sólo para pruebas (WS-179 b): el motor acepta `editor.hide` (Ok) pero publica `Hidden` más tarde (el motor real
    /// responde de forma asíncrona): la ventana sigue `Visible` hasta `completeDeferredEditorHides()`.
    void setDeferEditorHide(bool defer)
    {
        deferEditorHide_ = defer;
    }
    void completeDeferredEditorHides();
    /// Sólo para pruebas (WS-032 b): el motor "rechazó" el último editor.* de ese plugin con ese texto ("" = lo quita).
    void setEditorError(PluginId plugin, const std::string& text, const std::string& code = {});
    /// Sólo para pruebas (WS-032 b): `engine.audio.lastError` con el motor en marcha (un audio.setDevice fallido que
    /// restauró el dispositivo anterior). "" lo quita.
    /// `cause` (WS-334 3b) = JSON de la causa `{"code","args"}` que el motor real publica junto al texto; vacío = sin
    /// forma.
    void setIoLastError(const std::string& text, const std::string& cause = {});
    /// Sólo para pruebas y capturas (WS-334 3b): `control.lastError` (+ su causa, como en `setIoLastError`). "" lo
    /// quita.
    void setControlLastError(const std::string& text, const std::string& cause = {});
    /// Sólo para capturas (WS-347): OSC activo y escuchando en `port` (`control.map.osc.enabled`), para ver las filas
    /// OSC de Mapping. El mock no lo abre de verdad.
    void simulateOscEnabled(bool enabled, int port = 9000);
    /// Sólo para pruebas y capturas (WS-334 4c): con `false` el motor simulado no publica `warningCauses` en los
    /// resultados de `chain.exportRfx`/`chain.importRfx` (un motor anterior a la fase 4: sólo los textos).
    void setChainWarningCausesPublished(bool published)
    {
        chainWarningCausesPublished_ = published;
    }
    /// Sólo para pruebas y capturas (WS-196): el dispositivo pasa a ofrecer `inputs` entradas y `outputs` salidas
    /// («Entrada n», «Salida n») SIN recortar el patch de la sesión, como hace el motor real al abrir una sesión hecha
    /// con otra interfaz o al desenchufar un ampliador (`selectAudioDevices` del simulado, en cambio, sí lo recorta).
    void simulateDevicePorts(int inputs, int outputs);
    /// Sólo para pruebas: parámetros con gesto abierto.
    const std::vector<ParamAddress>& openGestures() const noexcept
    {
        return gestures_;
    }

    // Biblioteca de plugins (WS-033)
    const std::vector<PluginDescription>& catalog() const override
    {
        return library_.catalog();
    }
    const ScannerState& scanner() const override
    {
        return library_.scanner();
    }
    std::vector<BlacklistEntry> blacklist() const override
    {
        return library_.blacklist();
    }
    CommandResult startScan(bool rescanAll) override
    {
        return library_.startScan(rescanAll);
    }
    CommandResult cancelScan() override
    {
        return library_.cancelScan();
    }
    CommandResult unblacklist(const std::string& path) override
    {
        return library_.unblacklist(path);
    }
    CommandResult addPlugin(ChannelId channel, const PluginRef& plugin, int gapIndex) override;
    CommandResult addPluginPlaced(ChannelId channel, const PluginRef& plugin,
                                  const PluginPlace& place) override; // WS-203
    void setLibraryListener(std::function<void()> listener) override
    {
        library_.setListener(std::move(listener));
    }
    // Miniaturas de catálogo (WS-078): simuladas como las del rack. Sin `setCatalogThumbnail(..., true)` el motor
    // responde `none`.
    std::uint64_t catalogThumbnailRevision(const PluginRef& plugin) const override;
    CommandResult requestCatalogThumbnail(const PluginRef& plugin, int maxWidth) override;
    std::shared_ptr<const ThumbnailPayload> catalogThumbnail(const PluginRef& plugin) const override;
    /// Sólo para pruebas y capturas (WS-078): publica (o quita) la miniatura de catálogo de ese tipo de plugin.
    void setCatalogThumbnail(const PluginRef& plugin, bool present);
    /// Sólo para pruebas (WS-078): cuántas `requestCatalogThumbnail` llegaron en total y para ese plugin.
    int catalogThumbnailRequestCount() const noexcept
    {
        return catalogThumbRequests_;
    }
    int catalogThumbnailRequestsFor(const PluginRef& plugin) const;
    /// Sólo para pruebas: acceso al catálogo simulado.
    MockPluginLibrary& library() noexcept
    {
        return library_;
    }

    const SessionModel& session() const noexcept
    {
        return session_;
    }
    const std::vector<ChannelId>& soloed() const noexcept
    {
        return soloed_;
    }
    /// Sólo para pruebas y capturas (WS-054 b): fija el estado de la medida de loopback (p. ej. "sin señal").
    void injectLoopback(const LoopbackResult& result)
    {
        io_.loopback = result;
        refresh(false);
    }
    /// Sólo para pruebas y capturas (WS-198 c2): lo que el motor publica en `engine.role` y `engine.uiLoss`.
    void setEngineLifecycle(EngineLifecycle lifecycle)
    {
        lifecycle_ = std::move(lifecycle);
        refresh(false);
    }
    /// Sólo para pruebas y capturas (WS-198 c2): lo que el motor publica en `session.dirty`, `.path` y `.readOnly`.
    void setSessionInfo(bool dirty, std::string path, bool readOnly)
    {
        sessionInfoSet_ = true;
        sessionDirty_ = dirty;
        sessionPath_ = std::move(path);
        sessionReadOnly_ = readOnly;
        refresh(false);
    }
    /// Sólo para pruebas y capturas (WS-230 d): `session.importedFrom.path` (sesión `.wstage` abierta como
    /// importación).
    void setSessionImportedFrom(std::string path)
    {
        sessionImportedFrom_ = std::move(path);
        refresh(false);
    }
    // --- WS-249 (a): sesiones simuladas ---
    CommandResult newSession() override;
    CommandResult loadSession(const std::string& path) override;
    CommandResult saveSessionAs(const std::string& path) override;
    CommandResult saveSession(const std::string& path = {}) override; // WS-249 (b)
    CommandResult revertSession() override;
    CommandResult removeRecentSession(const std::string& path) override;
    CommandResult clearRecentSessions() override;
    // --- WS-269 (d2a): módulos del motor simulados ---
    /// Módulos del motor simulados; avisa `RackChange::modules` si cambian (el mismo valor otra vez, no).
    void setEngineModules(EngineModules modules);
    const EngineModules& engineModules() const override;
    /// Ok si el módulo está en `active` (si no, Unsupported; tipo mal formado o datos que no son un objeto: Invalid,
    /// como `ProtocolRackSource`); la orden queda en `extensionCommands()` y la respuesta se entrega UNA vez en
    /// `update()` con lo fijado en `setExtensionReply` (por defecto, ok y `data` vacío).
    CommandResult sendExtensionCommand(std::string type, std::string jsonData,
                                       std::function<void(const ExtensionReply&)> onReply) override;
    void setExtensionReply(std::string type, ExtensionReply reply);
    /// Las órdenes de módulo aceptadas, en orden: (tipo, datos).
    [[nodiscard]] const std::vector<std::pair<std::string, std::string>>& extensionCommands() const noexcept
    {
        return extensionCommands_;
    }
    // --- fin WS-269 (d2a) ---
    /// Sólo para pruebas y capturas (WS-249 a): la sesión «viene de un autoguardado» (`session.recovered`), con el
    /// archivo guardado al que corresponde (vacío = nunca se guardó).
    void simulateRecovered(std::string originalPath, std::int64_t atUnixMs);
    /// Sólo para pruebas y capturas (WS-249 a): las recientes tal como las publicaría el motor.
    void setRecentSessions(std::vector<RecentSession> recent);
    /// Sólo para pruebas (WS-249 a): rutas que el simulador da por guardadas (existen sin tocar el disco).
    void setExistingSessionFiles(std::vector<std::string> files);
    /// Sólo para pruebas (WS-249 b): cuántas veces se guardó la sesión donde estaba (`saveSession` sin ruta).
    [[nodiscard]] int saveCount() const noexcept
    {
        return saveCount_;
    }
    /// Sólo para pruebas (WS-249 a): última ruta de `saveSessionAs` aceptada ("" = ninguna).
    [[nodiscard]] const std::string& lastSavedAs() const noexcept
    {
        return lastSavedAs_;
    }
    /// Sólo para pruebas: simula xruns acumulados en el dispositivo simulado (un motor anterior a WS-153: sólo total).
    void injectXruns(std::uint64_t count)
    {
        io_.xruns = count;
        io_.cuts.total = count;
        refresh(false);
    }
    /// Sólo para pruebas y capturas (WS-153 fase c): los cortes de audio tal como los publica `engine.audio.xruns`
    /// (con `known = true` desglosa por causa y trae «desde» y el último corte).
    void injectCuts(const CutsSummary& cuts)
    {
        io_.cuts = cuts;
        io_.xruns = cuts.total;
        refresh(false);
    }
    /// Sólo para pruebas (WS-159 b): el estado del audio (`Closed` = sin dispositivo: el contador de cortes no se
    /// pinta).
    void injectEngineState(EngineState state)
    {
        io_.engine = state;
        refresh(true);
    }
    /// Sólo para pruebas: la tasa y el búfer que el motor tiene abiertos (`engine.audio`), distintos de los de la
    /// sesión.
    void injectEngineAudio(double sampleRate, int bufferSize)
    {
        io_.engineSampleRate = sampleRate;
        io_.engineBufferSize = bufferSize;
        refresh(false);
    }
    /// Sólo para pruebas y capturas: el historial que contestaría `audio.xrunLog` (ascendente por `seq`).
    void injectCutsLog(std::vector<CutEntry> entries)
    {
        cutsServer_ = std::move(entries);
    }
    /// Sólo para pruebas: la hora de pared que el simulado pone en el «desde» y la marca de un reinicio.
    void setCutsNow(std::int64_t wallTimeMs, std::string wallTime)
    {
        cutsNowMs_ = wallTimeMs;
        cutsNowText_ = std::move(wallTime);
    }
    /// Sólo para pruebas: la siguiente `audio.xrunLog` falla (motor anterior, desconexión).
    void failNextXrunLog(bool fail = true) noexcept
    {
        failXrunLog_ = fail;
    }
    /// Sólo para pruebas (WS-239): el siguiente `setSolo` responde `result` sin tocar nada (Ok = sin fallo forzado).
    void failNextSolo(CommandResult result) noexcept
    {
        failSolo_ = result;
    }
    [[nodiscard]] int xrunLogRequests() const noexcept
    {
        return xrunLogRequests_;
    }
    [[nodiscard]] std::uint64_t lastXrunLogSince() const noexcept
    {
        return lastXrunLogSince_;
    }
    CommandResult requestXrunLog(std::uint64_t sinceSeq) override;
    const CutsLog& cutsLog() const override
    {
        return cutsLog_;
    }
    // ---- WS-159 (fase b): monitor de procesos simulado. Nunca lee los procesos reales del equipo: la lista la pone la
    // prueba (nombres inventados) y el simulado la ordena y recorta como el motor (`sort` + `top`).
    /// Sólo para pruebas y capturas: la lista «del motor» (CPU en puntos sobre el total de la máquina, memoria en MB).
    void injectProcessList(std::vector<ProcessInfo> list, double cpuTotalPercent, std::string wallTime)
    {
        processList_ = std::move(list);
        processCpuTotal_ = cpuTotalPercent;
        processWallTime_ = std::move(wallTime);
    }
    /// Sólo para pruebas: las N primeras respuestas dicen `warmingUp` (sin lista ni total), como el motor al arrancar.
    void setProcessWarmUp(int requests) noexcept
    {
        processWarmUp_ = requests;
    }
    /// Sólo para pruebas: el sistema no permite ver los procesos (macOS por ahora): `supported: false`.
    void setProcessesSupported(bool supported) noexcept
    {
        processesSupported_ = supported;
    }
    /// Sólo para pruebas: la siguiente petición falla (motor anterior, desconexión).
    void failNextProcesses(bool fail = true) noexcept
    {
        failProcesses_ = fail;
    }
    [[nodiscard]] int processRequests() const noexcept
    {
        return processRequests_;
    }
    [[nodiscard]] int lastProcessTop() const noexcept
    {
        return lastProcessTop_;
    }
    [[nodiscard]] ProcessSort lastProcessSort() const noexcept
    {
        return lastProcessSort_;
    }
    CommandResult requestProcesses(int top, ProcessSort sort) override;
    const ProcessesSnapshot& processes() const override
    {
        return processesReply_;
    }
    /// Tecla textual de un snapshot (WS-103: ya forma parte de IRackSource; bloqueada por el modo SHOW).
    CommandResult setSnapshotKeyTrigger(SnapshotId id, const std::string& keyTrigger) override;
    int commandCount() const noexcept
    {
        return commandCount_;
    }

private:
    /// Reconstruye el estado y notifica sólo los canales cuya vista cambió (o todos si cambió el reparto de activos).
    void refresh(bool top);
    void notify(const RackChange& change);
    CommandResult setPatch(ChannelId channel, int physical, bool assigned, bool input);
    void applySnapshotAt(std::size_t index);
    void captureInto(Snapshot& snapshot) const;
    std::uint32_t nextSnapshotColour() const;
    Snapshot* findSnapshot(SnapshotId id);
    /// Política del modo SHOW (WS-036): true = el comando se rechaza con CommandResult::Locked.
    bool blocked(RackCommand command) const noexcept
    {
        return !ShowModePolicy{showMode_}.isAllowed(command);
    }

    /// WS-044: deja el canal listo para que el Rack edite su cadena. true si es lineal (lo normaliza si hacía falta);
    /// false si es un grafo, que el Rack sólo muestra.
    bool prepareForRack(ChannelId channel);
    void markChain(ChannelId channel);

    struct MockParam
    {
        ParamView view;
        int kind = 0; ///< cómo se convierte el valor normalizado en texto
    };
    std::vector<MockParam>& paramsOf(PluginId plugin) const;
    bool hasEditorFor(const PluginModel& plugin) const;
    EditorStatus editorStatus(PluginId plugin) const;
    void notifyPlugin(PluginId plugin);

    SessionModel session_;
    MockPluginLibrary library_;
    mutable std::unordered_map<std::uint32_t, std::vector<MockParam>> params_; ///< se generan al pedirlos
    std::unordered_map<std::uint32_t, EditorStatus> editors_;
    std::unordered_map<std::uint32_t, EditorPlacement> editorPlacements_; ///< WS-032 (b): el último `openEditor`
    std::unordered_map<std::uint32_t, bool> editorOverride_;
    std::unordered_map<std::uint32_t, std::int64_t> editorHandles_; ///< WS-092
    std::unordered_map<std::uint32_t, EditorSizeInfo> editorSizes_; ///< WS-113 (simula WS-115)
    std::unordered_map<std::uint32_t, int> publishedWidths_;        ///< WS-209 (c)
    std::vector<PluginId> thumbnailRequestedPlugins_;               ///< WS-209 (c)
    std::unordered_map<std::uint32_t, bool> hiddenEditorSizes_; ///< WS-209 (c): plugins cuyo `editorSize` no se publica
    EditorPlacement fitted(PluginId plugin, const EditorPlacement& asked) const;
    void applyOwner(PluginId plugin, const EditorFocus& focus); ///< WS-123
    bool ownerSupport_ = false;
    bool deferEditorShow_ = false;        ///< WS-128
    std::vector<PluginId> deferredShows_; ///< WS-128                                     ///< WS-123
    std::unordered_map<std::uint32_t, std::uint64_t> editorOwners_;    ///< WS-123: `owner` publicado
    std::function<void(const LinkEvent&)> linkObserver_;               ///< WS-123
    std::int64_t handleOnOpen_ = 0;                                    ///< WS-092
    std::unordered_map<std::uint32_t, std::string> editorRejects_;     ///< WS-092
    std::set<std::uint32_t> closeRejects_;                             ///< WS-155
    bool deferEditorHide_ = false;                                     ///< WS-179 (b)
    std::vector<PluginId> deferredHides_;                              ///< WS-179 (b)
    std::set<std::uint32_t> rejectHide_;                               ///< WS-179 (b)
    std::set<std::uint32_t> ignoreHide_;                               ///< WS-179 (b)
    std::set<std::uint32_t> ignorePlacement_;                          ///< WS-179 (b)
    std::unordered_map<std::uint32_t, std::string> editorErrors_;      ///< WS-032 (b)
    std::unordered_map<std::uint32_t, std::string> editorErrorCodes_;  ///< WS-347: código del rechazo (puede faltar)
    std::unordered_map<std::uint32_t, std::string> editorRejectCodes_; ///< WS-347
    std::vector<EditorCall> editorCalls_;
    std::vector<ParamAddress> gestures_;
    std::unordered_map<std::uint32_t, std::uint64_t> thumbRevisions_; // WS-073: id -> revisión publicada (0 = ninguna)
    std::unordered_map<std::uint32_t, SlotInstance> instances_;       // WS-073
    std::unordered_map<std::uint32_t, int> nonFinite_;                // WS-073
    std::unordered_map<std::uint32_t, std::shared_ptr<const ThumbnailPayload>> thumbPayloads_; // WS-073
    std::uint64_t nextThumbRevision_ = 1000;
    std::unordered_map<std::string, std::uint64_t> catalogThumbRevisions_; ///< WS-078: «FORMATO:uid» -> revisión
    std::unordered_map<std::string, std::shared_ptr<const ThumbnailPayload>> catalogThumbPayloads_; ///< WS-078
    std::unordered_map<std::string, int> catalogThumbRequestsByKey_;                                ///< WS-078
    int catalogThumbRequests_ = 0;                                                                  ///< WS-078
    int thumbnailRequests_ = 0;
    int lastThumbnailWidth_ = 0;
    EditionLimits limits_;
    std::vector<ChannelId> pendingChains_;
    std::vector<ChannelId> soloed_;
    bool listenPublished_ = false;           ///< WS-252 (b): el motor simulado publica la escucha
    ListenModel listen_;                     ///< WS-252 (b): la escucha designada (la misma forma que la sesión)
    void fillListen(RackState& state) const; ///< WS-252 (b): `RackState::listen` desde `listen_` y `soloed_`
    bool deferChannelSet_ = false;
    int stageGainOrders_ = 0; ///< WS-211 (c)
    bool stageMetersWanted_ = false;
    int stageSubscriptions_ = 0;
    int stageReleases_ = 0;
    bool inputListenPublished_ = false; ///< WS-219 (b3): como un motor anterior; las pruebas lo encienden
    std::vector<ChannelId> inputListenMine_, inputListenOther_, inputNotAudible_;
    std::vector<std::pair<ChannelId, bool>> inputListenOrders_;
    std::uint64_t epoch_ = 0;
    bool pluginListenPublished_ = false; ///< WS-220 (b): como un motor anterior; las pruebas lo encienden
    std::vector<PluginId> pluginListenMine_, pluginListenOther_;
    std::vector<std::pair<PluginId, bool>> pluginListenOrders_, bypassOrders_;
    bool stageGainsPublished_ = false; ///< como un motor anterior; las pruebas y la demo de WS-211 (c) lo encienden
    bool deferPatch_ = false;          ///< WS-148
    struct DeferredPatch
    {
        ChannelId channel;
        bool input = true;
        std::vector<int> ports;
        std::optional<ChannelId>
            outBus; ///< QA de WS-166 (a): `setChannelOutBus` diferido (con `ports` = la salida física)
    };
    std::vector<DeferredPatch> deferredPatches_;               ///< WS-148
    std::function<void(const PatchRejection&)> patchRejected_; ///< WS-148
    std::vector<std::pair<ChannelId, float>> deferredTrims_;
    bool moveSupported_ = true; ///< WS-114 (c): el mock ordena canales salvo que la prueba diga lo contrario
    std::unordered_map<std::uint32_t, std::uint32_t>
        snapshotColours_; ///< id de snapshot -> ARGB (no está en el modelo v1)
    bool showMode_ = false;
    IoState io_;                       ///< dispositivo simulado; se conserva entre reconstrucciones del RackState
    std::vector<CutEntry> cutsServer_; ///< WS-153: historial «del motor»
    CutsLog cutsLog_;                  ///< WS-153: lo acumulado en la interfaz
    bool chainWarningCausesPublished_ = true; ///< WS-334 (4c): ver `setChainWarningCausesPublished`
    std::int64_t cutsNowMs_ = 0;
    std::string cutsNowText_;
    bool failXrunLog_ = false;
    CommandResult failSolo_ = CommandResult::Ok; ///< WS-239: resultado forzado del siguiente `setSolo`
    int xrunLogRequests_ = 0;
    // WS-159
    std::vector<ProcessInfo> processList_;
    double processCpuTotal_ = -1.0;
    std::string processWallTime_;
    int processWarmUp_ = 0;
    bool processesSupported_ = true;
    bool failProcesses_ = false;
    int processRequests_ = 0;
    int lastProcessTop_ = 0;
    ProcessSort lastProcessSort_ = ProcessSort::Cpu;
    ProcessesSnapshot processesReply_;
    std::uint64_t lastXrunLogSince_ = 0;
    NetworkInfo network_; ///< WS-037 (b): se conserva igual que `io_`
    ControlInfo control_; ///< WS-061: MIDI simulado, se conserva igual que `io_`
    std::vector<MidiDeviceInfo> midiDevices_{{"mock-midi-1", "Controlador MIDI de ejemplo"},
                                             {"mock-midi-2", "Pedalera USB"}};
    std::optional<SnapshotId> learnTarget_;
    bool learnPanic_ = false;                  ///< WS-050 (b): el learn armado es el del pánico
    std::optional<ControlAction> learnAction_; ///< WS-114 (d): el learn armado es genérico
    std::string learnLabel_;
    std::optional<std::uint32_t> learnReplace_;
    void finishGenericLearn();
    PanicInfo panic_; ///< WS-050 (b): se conserva igual que `io_`
    int learnTicks_ = 0;
    bool deferPluginRemoval_ = false; ///< WS-320
    bool deferChainImport_ = false;   ///< WS-320
    bool failImport_ = false;         ///< WS-320
    std::string failImportCode_, failImportError_;
    int copyOkBudget_ = 0;                          ///< WS-320
    CommandResult copyFailure_ = CommandResult::Ok; ///< WS-320: Ok = sin fallo forzado
    ChainTransferResult chainTransfer_;             ///< WS-083
    DiagnosticsState diagnostics_;                  ///< WS-051 (b)
    std::string diagnosticsFolder_ = "C:/Users/tecnico/AppData/Local/BacklineDSP/diagnostics"; ///< WS-051 (b)
    std::string diagnosticsFailure_;
    std::vector<std::string> diagnosticsSaves_;
    std::uint32_t nextBindingId_ = 1;
    RackState state_;
    bool poisonReplaced_ = false;
    std::vector<std::vector<ChannelView>> retiredChannels_; ///< WS-229: canales antiguos envenenados
    std::function<void(const RackChange&)> listener_;
    // --- WS-269 (d2a) ---
    EngineModules engineModules_;
    std::vector<std::pair<std::string, std::string>> extensionCommands_;
    std::map<std::string, ExtensionReply> extensionReplies_;
    std::vector<std::pair<ExtensionReply, std::function<void(const ExtensionReply&)>>> pendingReplies_;
    std::unordered_map<std::uint32_t, ChannelMeters> meters_;
    std::vector<MeterLevels> outMeters_; ///< WS-075: salidas físicas (índice 0 = salida 1)
    std::unordered_map<std::uint32_t, float> peakHold_;
    double lastSeconds_ = 0.0;
    float cpu_ = 0.0f;
    int commandCount_ = 0;
    EngineLifecycle lifecycle_; ///< WS-198 (c2)
    bool sessionInfoSet_ = false;
    bool sessionDirty_ = false;
    bool sessionReadOnly_ = false;
    std::string sessionImportedFrom_; ///< WS-230 (d)
    std::string sessionPath_;
    // --- WS-249 (a) ---
    std::vector<RecentSession> recent_;
    std::vector<std::string> existingFiles_; ///< archivos «guardados» sin disco
    bool sessionRecovered_ = false;
    std::int64_t sessionRecoveredAtMs_ = 0;
    std::string sessionRecoveredOriginal_;
    std::string lastSavedAs_;
    int saveCount_ = 0; ///< WS-249 (b): veces que se guardó en su sitio
    bool fileExists(const std::string& path) const;
    void noteRecent(const std::string& path);
    void adoptSessionFile(const std::string& path);
};
} // namespace backlinedsp::ui
