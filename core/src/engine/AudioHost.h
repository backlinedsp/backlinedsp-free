#pragma once

// Composition root de audio del rol motor (WS-056, ADR-0005 anexo A): posee el AudioEngine (uno por proceso), el
// AudioGraph (su AudioRenderer), los formatos de plugin, el host de editores y la tabla de instancias de la sesión, y
// mantiene el grafo al día con el modelo de sesión que edita EngineImpl. Todo en main; los avisos del motor de audio,
// de las instancias y de los editores se apuntan al llegar y se atienden en pump(), con la sesión a mano.
//
// Reglas (diseño de WS-056):
//  - Los comandos de control (parámetros, bypass, ganancia/mute, niveles de envío, recall, solo) se aplican al modelo
//  en
//    el sitio y al grafo por controles, sin recompilar.
//  - Los estructurales se aplican a una copia de la sesión; se instancia lo necesario y se hace commit. Si el commit (o
//    la carga de un plugin) falla, la copia se descarta y la sesión y el audio no cambian.
//  - Arranque diferido: plugins de uno en uno en pump() y después el dispositivo (sonda en el hilo de dispositivos y
//    open() en el hilo de dispositivos del host, WS-060 b).
//  - WS-060 (b): open() y close() del AudioEngine corren en un hilo de dispositivos del host (COM STA y bombeo
//    de mensajes en Windows, el DeviceProber de WS-022) con el candado de enumeración tomado; main suelta antes
//    el renderer y el listener del motor (el grafo y los plugins se preparan siempre en main) y no toca el
//    AudioEngine hasta que el trabajo vuelve (lo recoge pump()). Si el dispositivo nuevo falla y había uno
//    abierto, se reabre el anterior en el mismo trabajo y el error lleva `details.restored`.
// No es API pública.

#include "backlinedsp/audio/AudioEngine.h"
#include "backlinedsp/audio/UrgentPanic.h" // WS-179 (c)
#include "backlinedsp/edition/EditionLimits.h"
#include "backlinedsp/graph/AudioGraph.h"
#include "backlinedsp/plugins/EditorDisplay.h"
#include "backlinedsp/plugins/PluginEditor.h"
#include "backlinedsp/plugins/PluginFormat.h"
#include "backlinedsp/plugins/PluginScanner.h"
#include "backlinedsp/protocol/Commands.h"
#include "backlinedsp/protocol/Messages.h"
#include "backlinedsp/session/SessionModel.h"
#include "engine/Listen.h" // WS-252 (a): bus de escucha
#include "engine/SessionEditor.h"
#include "engine/XrunHistory.h"           // WS-153: historial de cortes de audio
#include "plugins/HostedPluginInstance.h" // WS-115: EditorMeasureStats (sin JUCE)
#include "plugins/ThumbnailStore.h"       // WS-086 (b): metadatos de miniaturas (sin JUCE)

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp
{
namespace plugins_detail
{
class JucePluginEditorHost;
}

/// Estado de la instancia de un plugin de la sesión. @thread main @owner valor @blocking rt
enum class InstanceStatus : std::uint8_t
{
    None,              ///< sin instancia: inactivo (límite de edición, canal inactivo) o aún no cargado
    Ready,             ///< adoptada por el grafo
    Pending,           ///< instanciación en curso (AU es asíncrono): suena en seco hasta que llegue
    NotInCatalog,      ///< el catálogo no lo conoce: `missing`, en seco
    LoadFailed,        ///< el formato no pudo crearlo o rechazó el estado
    LayoutUnsupported, ///< no acepta el ancho del canal
    FormatUnavailable  ///< formato no registrado en este SO (p. ej. AU fuera de macOS)
};

/// Texto de InstanceStatus para `plugins.<id>.instance`. @thread any @owner valor @blocking rt
const char* toString(InstanceStatus status) noexcept;

/// WS-054: fase de la medida de loopback para `engine.audio.loopback.phase` (las cuatro de la pantalla I/O).
/// @thread any @owner valor @blocking rt
enum class LoopbackPhase : std::uint8_t
{
    Idle,      ///< sin medir, o la última se canceló o se perdió (`error` dice por qué)
    Measuring, ///< en curso
    Done,      ///< hay resultado
    NoSignal   ///< no volvió el impulso: falta el cable salida -> entrada o la entrada es otra
};

/// Texto de LoopbackPhase ("idle", "measuring", "done", "noSignal"). @thread any @owner valor @blocking rt
const char* toString(LoopbackPhase phase) noexcept;

/// WS-054: última medida de loopback para `engine.audio.loopback`. Los campos de latencia sólo valen en Done; el fondo
/// y el pico, en Done y NoSignal. @thread main @owner valor @blocking no
struct LoopbackRuntime
{
    LoopbackPhase phase = LoopbackPhase::Idle;
    std::uint32_t id = 0; ///< número de la medida (0 = nunca se midió)
    int output = 0;       ///< salida física desde 1
    int input = 0;        ///< entrada física desde 1
    double sampleRate = 0.0;
    int latencySamples = 0;        ///< vuelta completa medida (mediana)
    int reportedInputSamples = 0;  ///< lo que informa el driver por la entrada (en JUCE incluye un buffer)
    int reportedOutputSamples = 0; ///< ídem por la salida
    int bufferSamples = 0;         ///< buffer efectivo (ya incluido en lo informado)
    int hostAddedSamples = 0;      ///< medido - (informado entrada + salida): lo que nadie declara
    float confidenceDb = 0.0f;     ///< pico de llegada sobre el fondo (la peor repetición)
    float peakDb = 0.0f;           ///< Done: pico de llegada más bajo; NoSignal: máximo recibido
    float noiseFloorDb = 0.0f;     ///< pico del fondo sin DC, en dBFS
    int repetitions = 0;
    std::vector<int> measurementsSamples; ///< retardo de cada repetición
    int spreadSamples = 0;                ///< máximo - mínimo de las repeticiones
    std::string error;                    ///< por qué la última no terminó (cancelada, dispositivo cerrado…)
    std::string errorCause;               ///< WS-334 (3a): `error` con forma (JSON de la causa); vacío = sin forma
};

/// Lo que el documento de estado necesita del audio. @thread main @owner valor @blocking no
struct AudioRuntime
{
    struct Plugin
    {
        PluginId id;
        InstanceStatus status = InstanceStatus::None;
        int latencySamples = 0;
        bool hasEditor = false;
        std::uint64_t nonFiniteBlocks = 0;
        std::optional<plugins_detail::ThumbnailMeta> thumbnail; ///< WS-086 (b): imagen viva publicada
        std::optional<EditorSize> editorSize;                   ///< WS-115: tamaño del editor (null si no se sabe)
    };
    struct Editor
    {
        PluginId id;
        EditorVisibility visibility = EditorVisibility::Closed;
        EditorPlacement placement;
    };
    AudioEngineStatus status;         ///< refrescado como mucho a kAudioStatusRefreshHz (cpuLoad cambia sin parar)
    bool starting = false;            ///< cargando plugins o abriendo el dispositivo: se publica `starting`
    bool opening = false;             ///< WS-060 (b): sondando o abriendo un dispositivo: se publica `opening`
    std::optional<double> lastOpenMs; ///< WS-060 (b): lo que tardó el último trabajo del hilo de dispositivos
    bool deviceRequested = false;     ///< el motor intenta abrir dispositivo (false con audio sin dispositivo)
    std::optional<AudioDeviceDescription> device;
    LatencyReport latency;
    RenderDiagnostics render;
    std::uint64_t recallRetries = 0;
    std::uint64_t graphGeneration = 0;
    std::vector<Plugin> plugins; ///< ordenados por id
    std::vector<Editor> editors; ///< los que existen (visibles u ocultos)
    LoopbackRuntime loopback;    ///< WS-054: `engine.audio.loopback`
    /// WS-086 (b): miniaturas de catálogo publicadas, por thumbnailFileStem() (copia inmutable compartida); nullptr =
    /// ninguna.
    std::shared_ptr<const plugins_detail::ThumbnailStore::CatalogIndex> catalogThumbnails;
    // --- WS-153: `engine.audio.xruns` (los contadores van en `status`) ---
    std::optional<XrunSince> xrunSince; ///< desde cuándo cuentan; nullopt = aún no se abrió ningún dispositivo
    std::optional<XrunEntry> xrunLast;  ///< el corte más reciente del historial
    std::uint64_t xrunLastSeq = 0;      ///< seq de la última entrada del historial (cortes y marcas)
};

/// WS-115: una medida del editor de un plugin: en frío (sin ventana) o leída de la caché del catálogo.
/// @thread main @owner valor @blocking no
struct EditorMeasureRecord
{
    PluginId plugin;
    PluginFormatId format = PluginFormatId::Vst3;
    std::string uid;
    bool fromCache = false;                   ///< del catálogo: no se creó ningún editor
    plugins_detail::EditorMeasureStats stats; ///< coste en frío (vacío si fromCache)
    std::optional<EditorSize> size;           ///< nullopt si no se pudo medir (stats.error)
};

/// WS-115: crear el editor sólo para medirlo no debería bloquear main más que esto. Los plugins reales lo pasan (TDR
/// Nova: 267 ms la primera vez), así que por defecto no se mide en frío: el tamaño lo da la ventana al primer
/// editor.open (sin coste extra) y queda en la caché del catálogo (formato + uid + versión), de donde se publica en las
/// cargas siguientes. Con AudioHostOptions::coldEditorMeasure se mide en frío una vez por tipo y máquina, en un
/// mantenimiento posterior a la carga y nunca con su editor abierto.
inline constexpr double kEditorMeasureBudgetMs = 150.0;

/// WS-086 (b): capturas de miniatura del host (diagnóstico, tests y evidencia). @thread main @owner valor @blocking no
struct ThumbnailCaptureStats
{
    std::uint64_t captures = 0;    ///< capturas hechas (con imagen)
    std::uint64_t notCaptured = 0; ///< pedidas con la ventana oculta, minimizada o sin captura en este sistema
    std::uint64_t blank = 0;       ///< WS-120: capturas sin contenido (negras): no se guardan, queda la última buena
    std::uint64_t screenBlt = 0;   ///< WS-120: capturas con imagen que sólo dio el BitBlt del escritorio
    double lastMainMs = 0.0;       ///< lo que bloqueó main la última captura
    double maxMainMs = 0.0;
    std::vector<double> recentMainMs; ///< las últimas 64
    plugins_detail::ThumbnailStats store;
};

/// WS-054: sin resultado de la medida de loopback en este tiempo (reloj de main), se da por perdida: el stream dejó de
/// entregar bloques sin cerrarse. La medida ocupa como mucho 2 s más las rampas.
inline constexpr int kLoopbackWatchdogMs = 5000;

/// Frecuencia de refresco de los contadores de `engine.audio` (cpuLoad, xruns) en el documento de estado.
inline constexpr int kAudioStatusRefreshHz = 4;

/// WS-060 (b): lo que shutdown() espera a un open()/close() en curso en el hilo de dispositivos antes de abandonarlo.
/// Un open() sano tarda 1,5-5 s por intento (WASAPI + sonda de cadencia de WS-010).
inline constexpr int kDeviceShutdownTimeoutMs = 10000;

/// Opciones del AudioHost. @thread main @owner valor @blocking no
struct AudioHostOptions
{
    EditionLimits limits;
    std::function<std::unique_ptr<AudioEngine>()> engineFactory;                ///< vacío = createAudioEngine()
    std::function<std::vector<std::unique_ptr<PluginFormat>>()> formatsFactory; ///< vacío = formatos integrados
    bool openDevice = true; ///< false: grafo y plugins sin abrir nunca el dispositivo
    /// Reloj de main (mantenimiento, medidores y refresco). Vacío = steady_clock. Los tests lo avanzan a mano.
    std::function<std::chrono::steady_clock::time_point()> clock;
    /// WS-060 (b): tope de shutdown() con un trabajo del hilo de dispositivos en curso (reloj real, no `clock`).
    std::chrono::milliseconds deviceShutdownTimeout{kDeviceShutdownTimeoutMs};
    /// WS-068 (a): pantallas del host de editores. Vacío = las del escritorio.
    EditorDisplayProvider displayProvider;
    /// WS-115: medir en frío los editores sin tamaño en la caché del catálogo (EngineOptions::coldEditorMeasure).
    bool coldEditorMeasure = false;
    /// WS-125: guardián del primer plano de las ventanas de editor (EngineOptions::foregroundGuardian).
    bool foregroundGuardian = true;
    /// WS-086 (b): carpeta de las miniaturas de catálogo (`<datos>/thumbnails`); vacía = sólo en memoria.
    std::filesystem::path thumbnailDirectory;
    /// WS-112: main entra (true) y sale (false) de la instanciación de un plugin (formato, setState, prepare y
    /// calentamiento: 1,1 s en frío medido en WS-107). EngineImpl lo pasa a ProtocolServer::setMainBusy() para que el
    /// latido siga respondiendo. Vacío = nada. @thread main
    std::function<void(bool busy)> longOperation;
    /// WS-153: carpeta del registro de cortes de audio en disco (`<datos>/logs`); vacía = sin registro en disco.
    std::filesystem::path xrunLogDirectory;
    /// WS-153: reloj del motor en ms (el de `pong.clockMs`) para `atMs` del historial. Vacío = steady_clock desde que
    /// se creó el host. @thread main
    std::function<std::uint64_t()> engineClockMs;
    /// WS-159: los procesos con más CPU (nombre y %) en este momento, o vacío si el monitor de procesos no está activo.
    /// Se llama en main al registrar cada corte nuevo del historial, nunca desde el hilo de audio.
    std::function<std::vector<std::pair<std::string, double>>()> topProcesses;
    /// WS-179 (c): pánico urgente que el grafo lee una vez por bloque (lo piden el hilo de red y el pedal MIDI sin
    /// esperar a main; main lo confirma tras setPanic). nullptr = sin atajo.
    std::shared_ptr<const UrgentPanic> urgentPanic;
    /// WS-260 (e4): main, en pullXrunCuts() justo después de añadir cada corte al historial (ya con `seq` y procesos).
    /// EngineImpl lo encola para EngineObserver::onCut y lo entrega fuera del AudioHost. Vacía (sin observadores) =
    /// nada.
    std::function<void(const XrunEntry&)> cutAdded;
};

/// WS-112: recall por diferencias. @thread main @owner valor @blocking no
struct RecallStats
{
    std::uint64_t recalls = 0;       ///< recalls de snapshot entregados al grafo (sin los reenvíos de WS-014)
    std::uint64_t fullRecalls = 0;   ///< de ellos, completos porque había otro recall en vuelo
    std::uint64_t paramsSent = 0;    ///< eventos de parámetro enviados al audio en total
    std::uint64_t paramsSkipped = 0; ///< parámetros que ya tenían su valor y no se enviaron
    std::size_t lastSent = 0;        ///< del último recall
    std::size_t lastSkipped = 0;
};

/// WS-101: resultado de AudioHost::captureStates().
struct StateCaptureResult
{
    std::vector<PluginId> failed; ///< getState() falló: el modelo conserva el blob anterior
    bool changed = false;         ///< algún blob del modelo cambió (comparación de bytes)
};

/// Lo que pump() deja para EngineImpl. @thread main @owner valor @blocking no
struct AudioPumpResult
{
    bool stateChanged = false;              ///< publicar un delta (latencias, dispositivo, diagnóstico, editores…)
    bool sessionChanged = false;            ///< el modelo cambió (parámetros desde el plugin, proyecciones, missing)
    std::vector<PluginId> pluginStateDirty; ///< el plugin cambió su estado (su editor): autosave y `dirty`
    std::vector<Notice> notices;            ///< avisos para todos los clientes
    std::vector<Notice> log;                ///< WS-125: sólo al registro del informe de diagnóstico, sin difundir
    std::vector<Command> commands;          ///< comandos que pide una ventana de editor (bypass desde su barra)
    std::optional<MetersFrame> meters;      ///< medidores de este intervalo (kMeterRateHz)
    /// WS-086 (b): hay miniaturas nuevas sin publicar: EngineImpl publica antes el resto y después llama a
    /// commitThumbnails() y publica con `cause.source = "thumbnail"`.
    bool thumbnailsChanged = false;
    /// WS-252 (a2, T6): el destino de los solos cambió con alguno puesto (escucha designada, quitada, con otras
    /// salidas, que pasa a estar o a no estar disponible, o cambio de dispositivo de salida). Desde que se detecta
    /// hasta este resultado ningún solo suena en ningún sitio (candado). Contrato: quien llama a pump() vacía sus solos
    /// al recibirlo (EngineImpl lo hace y avisa `solo.cleared`); el candado se suelta al entregarlo. Causa (WS-257):
    /// "listenOutputsChanged" (la escucha se designó, cambió de salidas o se quitó) o "deviceChanged" (cambió o dejó de
    /// estar el dispositivo de salida). "listenChanged" es el valor legado de los motores hasta la beta.30: ya no se
    /// emite.
    std::optional<std::string> soloCleared;
};

/// @thread main @owner EngineImpl @blocking ver métodos
class AudioHost final
{
public:
    /// Crea el grafo y los formatos y fija el grafo como renderer del motor de audio. `catalog` debe vivir más.
    /// @thread main @owner toma las fábricas @blocking no (crea el AudioEngine: registro de tipos)
    AudioHost(AudioHostOptions options, PluginCatalog& catalog);

    /// Cierra editores y dispositivo y destruye instancias y grafo. @thread main @blocking sí (driver, plugins)
    ~AudioHost();

    AudioHost(const AudioHost&) = delete;
    AudioHost& operator=(const AudioHost&) = delete;

    /// El AudioEngine del proceso. @thread main @owner prestado, misma vida que el host @blocking no
    AudioEngine& engine() noexcept;

    /// Un AudioEngine que reenvía al del host sin poseerlo (para AudioCommands: un solo driver por proceso).
    /// @thread main @owner el llamante recibe el proxy; no debe vivir más que el host @blocking no
    std::unique_ptr<AudioEngine> borrowEngine();

    /// El grafo. @thread main @owner prestado @blocking no
    AudioGraph& graph() noexcept;

    /// Arranque diferido con la sesión inicial: los pump() siguientes cargan sus plugins de uno en uno y después abren
    /// el dispositivo de su preferencia. @thread main @owner sin transferencia @blocking no
    void begin(SessionModel& session);

    /// Sesión sustituida entera (session.load/new): cierra los editores, retira todas las instancias, carga las de la
    /// sesión nueva (en el acto) y reabre el dispositivo si la preferencia cambió. Nunca falla: lo que no compila queda
    /// en silencio con aviso. WS-219: quita la escucha de la entrada de todos los canales (clearInputListen()).
    /// @thread main @owner modifica proyecciones y `missing` @blocking sí (plugins)
    void replaceSession(SessionModel& session, std::span<const ChannelId> soloed);

    /// Aplica un comando que edita el modelo con la regla de copia (ver arriba). `source` = origen de los cambios de
    /// parámetros (cliente, MIDI, OSC). handled = false si el comando no edita el modelo (lo atiende el motor).
    /// @thread main @owner modifica `session` sólo si sale bien @blocking sí (instanciar plugins)
    EditOutcome applyEdit(SessionModel& session, const Command& command, ChangeSource source,
                          std::span<const ChannelId> soloed);

    /// Igual que applyEdit() para un cambio estructural ya hecho por otro editor (p. ej. chain.importRfx): `edit`
    /// modifica la copia; si devuelve error o el commit falla, la sesión no cambia.
    /// @thread main @owner modifica `session` sólo si sale bien @blocking sí
    EditOutcome applyStructural(SessionModel& session, const std::function<EditOutcome(SessionModel&)>& edit,
                                std::span<const ChannelId> soloed);

    /// Recalcula ganancia/mute efectivos (con solo), bypass y niveles de envío y los manda al grafo si cambiaron.
    /// WS-252: con escucha disponible el solo no calla nada en la PA (suena por la escucha; sus tomas las pone pump()).
    /// @thread main @owner sin transferencia @blocking no
    void syncControls(const SessionModel& session, std::span<const ChannelId> soloed);

    /// WS-220 (a): plugins que alguien escucha «sin plugin» (`plugin.listenBypass`). El bypass que recibe el grafo es
    /// `bypass guardado O escuchado` (mismo control, misma rampa y mismo PDC que el bypass normal; no recompila ni toca
    /// la sesión). Sustituye el conjunto y empuja los cambios al grafo. @thread main @blocking no
    void setListenBypass(std::span<const PluginId> listening, const SessionModel& session,
                         std::span<const ChannelId> soloed);

    /// Gesto de un cliente sobre un parámetro (lo ve el editor del plugin). @thread main @blocking no
    void gesture(PluginId plugin, ParamId param, GesturePhase phase);

    /// Vuelca al modelo los cambios pendientes de los ParameterModel reales (editor del plugin, recall). Los plugins
    /// que cambiaron su estado por su cuenta salen en el próximo AudioPumpResult::pluginStateDirty.
    /// @thread main @owner modifica `session` @blocking sí (texto de cada valor)
    void flushParamUpdates(SessionModel& session);

    /// Pide getState() a las instancias de `plugins` y guarda los blobs en `session`. Cronometrado: avisa (en el
    /// próximo pump) si alguno pasa de kSlowStateCallWarnMs. @thread main @owner modifica `session`
    /// @blocking sí (plugins)
    /// WS-101: devuelve los ids cuyo getState() falló (excepción o blob vacío; se conserva el blob anterior) y si algún
    /// blob cambió respecto al del modelo. El aviso `plugin.noState` sale una vez por instancia hasta que vuelva a
    /// entregar.
    StateCaptureResult captureStates(SessionModel& session, std::span<const PluginId> plugins);

    /// captureStates() de todas las instancias (guardar a mano). @thread main @blocking sí (plugins)
    StateCaptureResult captureAllStates(SessionModel& session);

    /// WS-249 (a, CA-a5): getState() de UNA instancia lista, sin tocar la sesión ni avisar (ni `plugin.noState` ni
    /// `plugin.slowState`: lo llama la comprobación periódica de `dirty`, que compara el resultado con su referencia).
    /// nullopt si no hay instancia lista, getState() lanza o entrega un estado vacío.
    /// @thread main @owner valor @blocking sí (lo que tarde el plugin en getState)
    std::optional<PluginState> probeState(PluginId plugin);

    /// WS-249 (a, CA-a5): plugins con la carátula abierta (visible u oculta), por id. @thread main @owner valor
    /// @blocking no
    std::vector<PluginId> openEditors() const;

    /// El catálogo cambió (fin de un escaneo): en el próximo pump se cargan los plugins que antes faltaban.
    /// @thread main @blocking no
    void catalogChanged();

    /// `editor.*`: comprueba nodo y editor y aplica la orden al host de editores. Con `localClient` (UI local) y en
    /// Windows, el `result` de open/show lleva `window` (WS-086 b). @thread main @blocking sí (ventanas)
    EditOutcome editorCommand(const Command& command, const SessionModel& session, bool localClient = false);

    // --- WS-086 (b) ---
    /// `plugin.thumbnail` (ADR-0009 anexo B). `done` se llama una vez, ya o en un pump() posterior (derivar otro ancho,
    /// leer el disco, refresh). Con `nodeId`: la viva o, si no hay, la de catálogo de su tipo; con `ref`: la de
    /// catálogo. Errores notFound.node, notFound.plugin y plugin.noThumbnail; `data` = {thumbnailRevision, width,
    /// height, source, mime, data}. @thread main @owner toma `done` @blocking sí (refresh: una captura, <= 40 ms)
    void requestThumbnail(const PluginThumbnail& request, const SessionModel& session,
                          std::function<void(EditOutcome)> done);

    /// Pasa al estado (runtime()) las miniaturas nuevas que anunció AudioPumpResult::thumbnailsChanged.
    /// @thread main @blocking no
    void commitThumbnails();

    /// Miniatura de catálogo del tipo (para `plugins.catalog`). @thread main @owner valor @blocking no
    std::optional<plugins_detail::ThumbnailMeta> catalogThumbnail(PluginFormatId format, std::string_view uid) const;

    /// Capturas y almacén de miniaturas. @thread main @owner valor @blocking no
    ThumbnailCaptureStats thumbnailStats() const;

    /// WS-115: medidas del editor hechas desde el arranque (en frío o de la caché), en orden. Diagnóstico y tests.
    /// @thread main @owner valor @blocking no
    std::vector<EditorMeasureRecord> editorMeasurements() const;

    /// Tests: espera a que el hilo de miniaturas termine lo pendiente (después hay que bombear). @thread main
    /// @blocking sí (con tope)
    bool waitThumbnails(std::chrono::milliseconds timeout);
    // --- fin WS-086 (b) ---

    /// `audio.setDevice`: guarda `setup` como dispositivo a abrir y lo abre en los pump() siguientes; `done` se llama
    /// en main al abrir o fallar (sin valor = abierto). WS-060 (b): estricto (un backend, entrada o salida que no
    /// existe falla, sin sustituir por el del sistema); si falla y había dispositivo abierto se vuelve a él y el error
    /// lleva `details = {"restored": true}` (`false` y `restoreError` si no se pudo). Con un open() en curso, el pedido
    /// espera a que termine y recibe su propio `done`. @thread main @owner toma `done` @blocking no
    void requestDevice(const AudioDeviceSetup& setup, std::function<void(std::optional<ErrorInfo>)> done);

    /// `audio.resetXruns`: false si no hay dispositivo abierto. WS-153: antes recoge los cortes pendientes, después
    /// apunta la marca `reset` en el historial (que no se borra) y fija `since` con motivo "user".
    /// @thread main @blocking no
    bool resetXruns();

    /// WS-153: `audio.xrunLog {sinceSeq}`: entradas del historial posteriores a `sinceSeq` (antes recoge los cortes que
    /// el motor ya clasificó). @thread main @blocking no (como mucho una escritura del registro en disco)
    XrunHistory::Slice xrunLog(std::uint64_t sinceSeq);

    /// WS-153: las `count` entradas más recientes (informe de diagnóstico). @thread main @blocking no
    std::vector<XrunEntry> recentXruns(std::size_t count) const;

    /// WS-153: desde cuándo cuentan los contadores (nullopt antes de la primera apertura). @thread main @blocking no
    std::optional<XrunSince> xrunSince() const;

    /// WS-153 (QA): cortes que no llegaron al historial desde que arrancó el motor (AudioEngineStatus::lostXruns: cola
    /// del callback llena, tope de pendientes, cortes reales sin entregar al reabrir o cerrar; nunca los de la sonda).
    /// Monótono: no baja durante una reapertura. @thread main @blocking no
    std::uint64_t xrunLostEvents() const;

    /// WS-153 (QA): líneas del registro de cortes que no se pudieron escribir en disco desde que arrancó el motor.
    /// @thread main @blocking no
    std::uint64_t xrunLogLinesNotWritten() const;

    /// WS-050 (a): botón de pánico (AudioGraph::setPanic): todos los plugins al seco con su latencia y los envíos a bus
    /// en silencio, con rampa de 5 ms. No toca la sesión ni los controles propios. @thread main @blocking no
    void setPanic(bool on);

    /// WS-211 (ADR-0017): medición bajo demanda de las etapas (kMeterPointChannelInput, AudioGraph::setStageMeters).
    /// Apagada por defecto: ese punto sale «sin dato» (kMeterNoData) en los medidores del pump y el audio no lo mide;
    /// la ganancia suena igual. El motor (EngineImpl::pumpAudio, WS-211 b) la enciende cuando un cliente pide
    /// `channelIn` y la apaga cuando ya nadie lo pide (WS-215: `chainOut` ya no la enciende). @thread main @blocking no
    void setStageMeters(bool on);

    /// ¿Está encendida la medición de las etapas? @thread main @blocking no
    [[nodiscard]] bool stageMeters() const;

    // --- WS-219 (ADR-0018) ---
    /// «Escuchar entrada» de un canal (AudioGraph::setInputListen): su pre cruza en 5 ms al seco de su entrada,
    /// alineado por el PDC, sin recompilar. Estado de ejecución: no toca la sesión. Lo pide el motor
    /// (`channel.listenInput`, parte b2) con su retención por cliente y su caducidad. @thread main @blocking no
    void setInputListen(ChannelId channel, bool on);

    /// Quita la escucha de todos los canales (también la quita replaceSession()). @thread main @blocking no
    void clearInputListen();

    /// Qué suena al escuchar la entrada de `channel` (AudioGraph::inputListenKind): Unchanged, Dry o Silent (la orden
    /// se rechaza con `channel.inputNotAudible`, parte b2). @thread main @blocking no
    [[nodiscard]] InputListenKind inputListenKind(ChannelId channel) const;
    // --- fin WS-219 ---

    // --- WS-252 (parte a): bus de escucha ---
    /// Designa la escucha (o la quita, con `outputs` vacío): salidas físicas (1 o 2), punto de los solos de canal y bus
    /// (PFL/AFL) y nivel. Estado de ejecución del host: la sesión la guarda la parte b. Con escucha disponible
    /// (listenStatus().state == Ok) los solos dejan de callar canales en la PA y suenan por la escucha; el pump()
    /// siguiente hace un commit que sólo añade o quita el bus y sus tomas (la PA no cambia: R1-R3 del compilador).
    /// Cambiar sólo el nivel es un control (rampa de 10 ms, sin recompilar). Las salidas de escucha cuentan como usadas
    /// al abrir el dispositivo. Al quitarla (`ListenConfig{}`) o cambiar sus salidas, el bus viejo conserva su nivel y
    /// su punto hasta que sus tomas acaban de cerrarse con su rampa (WS-252 b): quien llama no tiene que repetirlos.
    /// @thread main @owner copia `config` @blocking no
    void setListen(const ListenConfig& config);

    /// La escucha designada. @thread main @owner referencia prestada, válida hasta el próximo setListen() @blocking no
    [[nodiscard]] const ListenConfig& listen() const noexcept;

    /// Disponibilidad de la escucha según el último pump() (sesión y dispositivo abierto). @thread main @owner valor
    /// @blocking no
    [[nodiscard]] ListenStatus listenStatus() const;

    /// Por dónde suenan los solos según el último pump(): Listen si y sólo si listenStatus().state == Ok.
    /// @thread main @owner valor @blocking no
    [[nodiscard]] SoloRouting soloRouting() const;
    // --- fin WS-252 ---

    /// WS-054: `audio.loopback.start`. Arma la medida en el renderer del motor (sin tocar el grafo): `engine.audio.
    /// loopback` pasa a `measuring` ya y a `done`/`noSignal` en un pump() posterior. Errores: `audio.deviceFailed` sin
    /// dispositivo abierto (o abriéndose), `engine.busy` con otra medida en curso, `protocol.badMessage` si la salida o
    /// la entrada pedida no está abierta. `data` = {"id","output","input"}. @thread main @blocking no
    EditOutcome startLoopback(const AudioLoopbackStart& request);

    /// WS-054: `audio.loopback.cancel`; true si había una medida en curso. Queda `idle` con `error` (al momento o en
    /// el pump() que recoge la cancelación del audio). @thread main @blocking no
    bool cancelLoopback();

    /// Bucle de main: carga diferida, dispositivo, mantenimiento del grafo (cada kGraphMaintenanceIntervalMs),
    /// eventos de instancias y editores, parámetros desde los plugins y medidores (kMeterRateHz).
    /// @thread main @owner modifica `session` (proyecciones, missing) @blocking sí (plugins y, al lanzar o recoger un
    /// open() del hilo de dispositivos, soltar y preparar el grafo; WS-060 b: el open() ya no corre en main)
    AudioPumpResult pump(SessionModel& session, std::span<const ChannelId> soloed);

    /// Estado para el documento de estado. @thread main @owner copia @blocking no
    AudioRuntime runtime() const;

    /// Estado de la instancia de un plugin. @thread main @blocking no
    InstanceStatus instanceStatus(PluginId plugin) const;

    /// Veces que se reenvió un recall a un plugin que se reinició (WS-014). @thread main @blocking no
    std::uint64_t recallRetries() const noexcept;

    /// WS-112: parámetros enviados y ahorrados por el recall por diferencias. @thread main @blocking no
    RecallStats recallStats() const noexcept;

    /// Cierra el dispositivo (Engine::stop()). Idempotente. WS-060 (b): con un open() en curso espera a que termine
    /// (como mucho AudioHostOptions::deviceShutdownTimeout), cierra en el hilo de dispositivos y lo destruye (join). Si
    /// el driver no vuelve en el tope, abandona a propósito el AudioEngine y el hilo (fuga deliberada) para que el
    /// cierre del motor no se cuelgue. @thread main @blocking sí (driver, con tope)
    void shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Código de protocolo de un CommitError (sin códigos nuevos: Cycle -> routing.cycle, InvalidConnection ->
/// routing.badEndpoint, LayoutMismatch -> plugin.layoutUnsupported, InvalidChannel/InvalidNode -> protocol.badMessage,
/// resto -> internal). @thread any @owner valor @blocking no
ErrorCode errorCodeFor(CommitError error) noexcept;

/// Nombre de un CommitError para `details.commitError` ("invalidChannel"…). @thread any @owner valor @blocking rt
const char* toString(CommitError error) noexcept;

/// ¿El comando cambia la estructura del grafo (se aplica sobre copia y se compila)? Los demás son controles.
/// @thread any @owner valor @blocking no
bool isStructuralCommand(const Command& command) noexcept;

/// WS-060 (b): hilos de dispositivos de AudioHost vivos en el proceso (diagnóstico y tests: tras shutdown(), ninguno
/// salvo los abandonados a propósito por el tope). @thread any @owner valor @blocking no
std::size_t liveAudioHostDeviceThreads() noexcept;
} // namespace backlinedsp
