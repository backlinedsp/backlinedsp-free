// Composition root de audio del rol motor (WS-056). Ver AudioHost.h.

#include "engine/AudioHost.h"

#include "audio/DeviceCatalog.h"
#include "audio/DeviceFault.h"   // WS-334 (3a)
#include "audio/DeviceProber.h"  // WS-060 (b): hilo de dispositivos del host
#include "audio/LoopbackProbe.h" // WS-054
#include "backlinedsp/session/ActiveSet.h"
#include "backlinedsp/session/RoutingControls.h" // WS-164
#include "backlinedsp/session/StripBridge.h"
#include "graph/AudioGraphImpl.h"
#include "platform/MacWindowing.h" // WS-242: número de ventana del editor en macOS
#include "plugins/EditorCapture.h" // WS-086 (b)
#include "plugins/EditorCommands.h"
#include "plugins/HostedPluginInstance.h"
#include "plugins/JucePluginEditorHost.h"
#include "plugins/ParamProjection.h"
#include "plugins/ThumbnailScheduler.h" // WS-086 (b)
#include "protocol/EngineTexts.h"       // WS-334: textos y argumentos de los avisos y errores

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <exception>
#include <limits>
#include <mutex>
#include <optional>
#include <set> // WS-268
#include <string>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace backlinedsp
{
namespace
{
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;
using audio_detail::DeviceFault; // WS-334 (3a)
using plugins_detail::asHostedPluginInstance;

constexpr auto kMaintenanceInterval = std::chrono::milliseconds(kGraphMaintenanceIntervalMs);
constexpr auto kMeterInterval = std::chrono::microseconds(1'000'000 / kMeterRateHz);
constexpr auto kStatusRefresh = std::chrono::microseconds(1'000'000 / kAudioStatusRefreshHz);

/// WS-112: aviso de operación larga en main (AudioHostOptions::longOperation) mientras vive. @thread main
class LongOperation
{
public:
    explicit LongOperation(const std::function<void(bool)>& hook) : hook_(hook)
    {
        if (hook_)
            hook_(true);
    }
    ~LongOperation()
    {
        if (hook_)
            hook_(false);
    }
    LongOperation(const LongOperation&) = delete;
    LongOperation& operator=(const LongOperation&) = delete;

private:
    const std::function<void(bool)>& hook_;
};

/// Diferencia mínima para dar por cambiado un valor normalizado que vuelve del plugin (ecos de setState/setValue).
constexpr float kParamEpsilon = 1.0e-6f;

// --- WS-264 (a): excepciones de los plugins en main ---
/// Operación del plugin que lanzó: `reason` del aviso `plugin.exception` y bit de Instance::exceptionsNotified (un
/// aviso por instancia y operación hasta que la instancia se recree). Ronda 2 (H2): Gesture no es código del plugin
/// (ParameterModel::gesture sólo anota el gesto en la tabla del envoltorio): pasa por la barrera, pero sin `reason`.
enum class PluginCall : std::uint8_t
{
    ValueToText,
    SetValue,
    Gesture,
    HasEditor,
    Editor, ///< medir el editor en frío (WS-115)
    Events  ///< dispatchPendingEvents (latencia, lista de parámetros, reinicio)
};

const char* reasonOf(PluginCall call) noexcept
{
    switch (call)
    {
    case PluginCall::ValueToText:
        return "valueToText";
    case PluginCall::SetValue:
        return "setValue";
    case PluginCall::Gesture:
        return ""; // ronda 2 (H2): sin `reason` (no es una operación del plugin)
    case PluginCall::HasEditor:
        return "hasEditor";
    case PluginCall::Editor:
        return "editor";
    case PluginCall::Events:
        return "events";
    }
    return "plugin";
}

/// «… dio un error interno al <acción>».
const char* actionOf(PluginCall call) noexcept
{
    switch (call)
    {
    case PluginCall::ValueToText:
        return "mostrar un valor";
    case PluginCall::SetValue:
        return "fijar un parámetro";
    case PluginCall::Gesture:
        return "empezar o terminar un gesto";
    case PluginCall::HasEditor:
        return "decir si tiene editor";
    case PluginCall::Editor:
        return "medir su editor";
    case PluginCall::Events:
        return "atender sus avisos";
    }
    return "responder";
}

/// Lo que pasa después, al final del aviso `plugin.exception` (WS-334: su forma y su operación salen de
/// engine_texts::Consequence, en un solo sitio).
using engine_texts::Consequence;
constexpr Consequence kRecallWhole = Consequence::RecallWhole;
constexpr Consequence kRawText = Consequence::RawText;
constexpr Consequence kStoppedRecall = Consequence::StoppedRecall; // ronda 2
constexpr Consequence kKeepsValue = Consequence::KeepsValue;
constexpr Consequence kDefaultValue = Consequence::DefaultValue;
constexpr Consequence kGestureNotPassed = Consequence::GestureNotPassed;
constexpr Consequence kNoEditor = Consequence::NoEditor;
constexpr Consequence kEditorNoSize = Consequence::EditorNoSize;
constexpr Consequence kKeepsPlaying = Consequence::KeepsPlaying;

/// La operación a la que pertenece cada consecuencia: `notePluginException` la deduce de aquí (el texto de la forma ya
/// lleva la acción), así que `reason`, el bit de «ya avisado» y el texto no pueden contradecirse.
constexpr PluginCall callOf(Consequence consequence) noexcept
{
    switch (consequence)
    {
    case Consequence::RecallWhole:
    case Consequence::RawText:
        return PluginCall::ValueToText;
    case Consequence::StoppedRecall:
    case Consequence::KeepsValue:
    case Consequence::DefaultValue:
        return PluginCall::SetValue;
    case Consequence::GestureNotPassed:
        return PluginCall::Gesture;
    case Consequence::NoEditor:
        return PluginCall::HasEditor;
    case Consequence::EditorNoSize:
        return PluginCall::Editor;
    case Consequence::KeepsPlaying:
        return PluginCall::Events;
    }
    // Un `Consequence` fuera de la lista (un valor nuevo sin `case` aquí, o un valor corrupto) no es una operación
    // conocida: en depuración se para aquí; en Release cae en `Events`, la más inocua (sólo fija qué bit de «ya
    // avisado» se usa y el `reason` del aviso). El `static_assert` de abajo fija una consecuencia de cada operación.
    assert(false && "Consequence sin operación en callOf()");
    return PluginCall::Events;
}
static_assert(callOf(Consequence::RecallWhole) == PluginCall::ValueToText &&
                  callOf(Consequence::KeepsValue) == PluginCall::SetValue &&
                  callOf(Consequence::GestureNotPassed) == PluginCall::Gesture &&
                  callOf(Consequence::NoEditor) == PluginCall::HasEditor &&
                  callOf(Consequence::EditorNoSize) == PluginCall::Editor &&
                  callOf(Consequence::KeepsPlaying) == PluginCall::Events,
              "callOf(): cada consecuencia lleva a su operación");

/// Texto de reserva de un parámetro cuyo plugin no lo dio (lanzó en valueToText): el valor normalizado con tres
/// decimales, el mismo que escribe el editor de sesión sin plugin (SessionEditor).
std::string fallbackParamText(float normalized)
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.3f", static_cast<double>(normalized));
    return buffer;
}

/// Llama a `fn` (código del plugin con un camino de fallo propio: setState, prepare, crear la instancia, getState). Si
/// lanza, devuelve el texto de la excepción; `fn` no terminó y quien llama sigue por ese camino. @thread main
template <typename Fn> std::optional<std::string> pluginThrew(Fn&& fn)
{
    try
    {
        fn();
        return std::nullopt;
    }
    catch (const std::exception& error)
    {
        return std::string(error.what());
    }
    catch (...)
    {
        return std::string("excepción desconocida");
    }
}
// --- fin WS-264 (a) ---

// --- WS-252 (parte a): bus de escucha ---
/// Lo que se describe de la escucha: vacía (ningún nodo de escucha: el grafo de siempre) salvo con alguna toma, que
/// sólo existe con escucha disponible y algún solo (o mientras una toma se cierra con su rampa). Si cambia, el pump()
/// siguiente reconcilia (commit sólo si cambia la descripción). @thread main
struct ListenKey
{
    std::vector<int> outputs;
    ListenPoint point = ListenPoint::Pfl;
    std::vector<std::uint32_t> taps; ///< ChannelId::value de los canales con toma, ordenados

    [[nodiscard]] bool empty() const noexcept
    {
        return taps.empty();
    }

    friend bool operator==(const ListenKey&, const ListenKey&) = default;
};

/// WS-252 (a2): por dónde suenan los solos. En la PA (en sitio: `listen == false`) o por unas salidas de escucha de un
/// dispositivo de salida concreto. Si cambia con algún solo puesto, se quitan todos (candado de solos, T6): un solo
/// nunca cambia de destino por sorpresa. @thread main
struct SoloDestination
{
    bool listen = false;
    std::vector<int> outputs;
    std::string backend;
    std::string outputDevice;

    friend bool operator==(const SoloDestination&, const SoloDestination&) = default;
};

/// WS-252 (a2): una toma que deja de pedirse se calla con la rampa de host (10 ms) y sigue descrita este tiempo de
/// main; después, un commit la quita. El doble de la rampa: con el audio a su ritmo, la rampa ya acabó; si el audio
/// fuera por detrás, el fundido de transición del commit (64 muestras) sigue evitando el clic.
constexpr auto kListenTapClose = std::chrono::milliseconds(2 * graph_detail::kHostControlRampMs);

/// ¿Mismo dispositivo de salida? (una reapertura del mismo no cambia el destino de los solos; otro, sí: T4)
bool sameOutputDevice(const AudioDeviceSetup& a, const AudioDeviceSetup& b)
{
    return a.backend == b.backend && a.outputDevice == b.outputDevice;
}
// --- fin WS-252 ---

template <typename Id> bool containsId(std::span<const Id> list, Id id)
{
    return std::find(list.begin(), list.end(), id) != list.end();
}

// --- WS-211 (plan B de ADR-0017) ---
/// Compone en `readings` el medidor ChannelInput de cada canal de entrada con entradas físicas que el grafo procesa: el
/// de su entrada física `in[i]` × su ganancia de entrada, en la lane i. Exacto con la ganancia en reposo; durante su
/// rampa de 10 ms va ya con el valor destino. El grafo sólo mide en el audio el de las entradas que son una suma (buses
/// y canales sin entradas): medirlo también aquí subía el render del anexo F más de un 5 % (06-measure.log de WS-211
/// a). Una entrada física que el dispositivo no tiene da 0, como en el audio. WS-215: el grafo publica el punto de esas
/// entradas sin carril (con 0, o «sin dato» con la medición de etapas apagada o recién encendida, QA H5); aquí sólo se
/// rellena el que trae dato. Antes se añadía al final y se sabía qué canales procesa el grafo por el medidor de la
/// salida de la cadena, que WS-215 retiró. @thread main
void composePhysicalChannelInputs(const SessionModel& s, std::vector<MeterReading>& readings)
{
    std::vector<MeterReading> physical; // por canal físico desde 1 (índice = canal - 1); peak < 0 = sin lectura
    bool anyInput = false;
    for (const auto& reading : readings)
    {
        if (reading.key.point == MeterPoint::PhysicalInput && reading.key.owner >= 1)
        {
            if (physical.size() < reading.key.owner)
                physical.resize(reading.key.owner, MeterReading{MeterKey{}, -1.0f, 0.0f});
            physical[reading.key.owner - 1] = reading;
        }
        else if (reading.key.point == kMeterPointChannelInput && hasMeterData(reading))
            anyInput = true;
    }
    if (!anyInput)
        return; // medición de etapas apagada (todo «sin dato») o ningún canal: nada que componer
    std::unordered_map<std::uint32_t, const ChannelModel*> channels;
    for (const auto& channel : s.channels)
        if (channel.kind == ChannelKind::Input && !channel.in.empty())
            channels.emplace(channel.id.value, &channel);
    for (auto& reading : readings)
    {
        if (reading.key.point != kMeterPointChannelInput || !hasMeterData(reading))
            continue;
        const auto it = channels.find(reading.key.owner);
        if (it == channels.end() || reading.key.lane >= it->second->in.size())
            continue; // bus o canal sin entradas: lo mide el audio
        const ChannelModel& channel = *it->second;
        const float gain = graph_detail::stageLinearGain(channel.inputGainDb);
        const int port = channel.in[reading.key.lane];
        reading.peak = reading.rms = 0.0f;
        if (port >= 1 && static_cast<std::size_t>(port) <= physical.size() &&
            physical[static_cast<std::size_t>(port - 1)].peak >= 0.0f)
        {
            reading.peak = physical[static_cast<std::size_t>(port - 1)].peak * gain;
            reading.rms = physical[static_cast<std::size_t>(port - 1)].rms * gain;
        }
    }
}
// --- fin WS-211 ---

PluginModel* findPlugin(SessionModel& s, PluginId id)
{
    const auto it = std::find_if(s.plugins.begin(), s.plugins.end(), [&](const PluginModel& p) { return p.id == id; });
    return it == s.plugins.end() ? nullptr : &*it;
}

const PluginModel* findPlugin(const SessionModel& s, PluginId id)
{
    const auto it = std::find_if(s.plugins.begin(), s.plugins.end(), [&](const PluginModel& p) { return p.id == id; });
    return it == s.plugins.end() ? nullptr : &*it;
}

ParamProjection* findParam(PluginModel& plugin, ParamId id)
{
    const auto it =
        std::find_if(plugin.params.begin(), plugin.params.end(), [&](const ParamProjection& p) { return p.id == id; });
    return it == plugin.params.end() ? nullptr : &*it;
}

/// Ancho de audio de un canal, como describeRack(): el del bus o el número de entradas (sin entradas, estéreo).
int widthOf(const ChannelStrip& strip) noexcept
{
    if (strip.kind == ChannelKind::Bus)
        return strip.busWidth;
    return strip.inputs.empty() ? 2 : static_cast<int>(strip.inputs.size());
}

bool sameSetup(const ProcessSetup& a, const ProcessSetup& b) noexcept
{
    return a.numChannels == b.numChannels && a.sidechainChannels == b.sidechainChannels;
}

const char* commitReason(CommitError error) noexcept
{
    switch (error)
    {
    case CommitError::None:
        return "sin error";
    case CommitError::UnknownPlugin:
        return "un plugin del grafo no está cargado";
    case CommitError::PluginReused:
        return "el mismo plugin está en dos sitios";
    case CommitError::InvalidChannel:
        return "canal físico no válido (los canales físicos empiezan en 1)";
    case CommitError::Cycle:
        return "el grafo tendría un ciclo";
    case CommitError::LayoutMismatch:
        return "el ancho del canal no es el que aceptó el plugin";
    case CommitError::InvalidNode:
        return "nodo no válido (ancho de canal fuera de 1 a 2 o id repetido)";
    case CommitError::InvalidConnection:
        return "conexión no válida (extremo o puerto inexistente, o anchos no adaptables)";
    }
    return "error desconocido";
}

ErrorInfo commitErrorInfo(const CommitResult& result)
{
    std::string message = std::string("El audio rechazó el cambio: ") + commitReason(result.error);
    if (!result.detail.empty())
        message += " (" + result.detail + ")";
    json details{{"commitError", toString(result.error)}};
    if (!result.detail.empty())
        details["detail"] = result.detail;
    return ErrorInfo{errorCodeFor(result.error), std::move(message),
                     details.dump(-1, ' ', false, json::error_handler_t::replace)};
}

// --- WS-060 (b): hilo de dispositivos ----------------------------------------------------------------------------

/// Hilos de dispositivos vivos (liveAudioHostDeviceThreads()).
std::atomic<std::size_t> gLiveDeviceThreads{0};

/// Lo que main sabe del AudioEngine mientras un trabajo del hilo de dispositivos lo usa: el estado a publicar y que
/// no se le puede llamar. Sólo main. @thread main @owner Impl (compartido con el AudioEngine prestado)
struct EngineGate
{
    bool busy = false;
    AudioEngineStatus status;
};

/// Un open() (con vuelta al anterior si falla) o un close() del AudioEngine en el hilo de dispositivos. Main lo rellena
/// antes de lanzarlo y lee los resultados cuando el hilo lo entrega (DeviceThread::poll); el hilo sólo lo ejecuta: no
/// lo destruye ni lo copia (lo que main asigna, main lo libera).
/// @thread main (rellenar y leer) / dispositivos (run) @owner main (shared_ptr) @blocking run() sí (driver)
struct DeviceJob
{
    enum class Kind : std::uint8_t
    {
        Open,
        Close
    };
    Kind kind = Kind::Open;
    AudioEngine* engine = nullptr;
    AudioDeviceSetup target;
    std::optional<AudioDeviceSetup> restore; ///< el que sonaba: se reabre si `target` falla
    OpenResult opened;                       ///< resultado de `target`
    std::optional<OpenResult> restored;      ///< resultado de `restore`, si hizo falta
    double elapsedMs = 0.0;                  ///< tiempo dentro del trabajo (candado incluido)

    /// @thread dispositivos @blocking sí (driver)
    void run() noexcept
    {
        const auto t0 = Clock::now();
        try
        {
            // Como una sonda (WS-022): el trabajo entero con el candado de enumeración. Mientras tanto el temporizador
            // de JuceAudioEngine se salta sus vueltas y main lista nombres sin esperar (peek).
            const std::lock_guard<std::recursive_mutex> lock(audio_detail::enumerationMutex());
            if (kind == Kind::Close)
                engine->close();
            else
            {
                opened = engine->open(target);
                if (!opened.ok && restore)
                    restored = engine->open(*restore);
            }
        }
        catch (const std::exception& e)
        {
            opened.ok = false;
            const auto fault = DeviceFault::of(engine_texts::causeDeviceOpenThrew(e.what()));
            opened.error = fault.text;
            opened.errorCause = fault.cause;
        }
        catch (...)
        {
            opened.ok = false;
            const auto fault = DeviceFault::of(engine_texts::causeDeviceOpenUnknown());
            opened.error = fault.text;
            opened.errorCause = fault.cause;
        }
        elapsedMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    }
};

/// Hilo de dispositivos del AudioHost: reutiliza el DeviceProber de WS-022 (un hilo, COM STA y bombeo de mensajes en
/// Windows, como piden los drivers ASIO, y entrega en main) con una "descripción" que ejecuta el trabajo pendiente. El
/// hilo vive lo que el host: un driver abierto en él conserva su apartamento y sus ventanas atendidas.
/// @thread main salvo runCurrent() @owner Impl @blocking ver métodos
class DeviceThread
{
public:
    DeviceThread() : prober_([this](const AudioDeviceSetup&) { return runCurrent(); }, std::numeric_limits<int>::max())
    {
    }

    DeviceThread(const DeviceThread&) = delete;
    DeviceThread& operator=(const DeviceThread&) = delete;

    /// Lanza `job` (uno a la vez). @thread main @owner comparte `job` hasta clear() @blocking no
    void post(std::shared_ptr<DeviceJob> job)
    {
        {
            const std::lock_guard<std::mutex> lock(slotMutex_);
            current_ = std::move(job);
        }
        delivered_ = false;
        prober_.start(AudioDeviceSetup{}, [this](const DeviceProbeResult&) { delivered_ = true; });
    }

    /// ¿Volvió el trabajo? Recoge lo que el hilo terminó. @thread main @blocking no
    bool poll()
    {
        prober_.deliver();
        return delivered_;
    }

    /// poll() hasta que vuelva o hasta `deadline` (reloj real). @thread main @blocking sí (hasta `deadline`)
    bool waitUntil(Clock::time_point deadline)
    {
        while (!poll())
        {
            if (Clock::now() >= deadline)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    /// Suelta el trabajo ya entregado (se libera en main). @thread main @blocking no
    void clear()
    {
        const std::lock_guard<std::mutex> lock(slotMutex_);
        current_.reset();
    }

private:
    struct Counted
    {
        Counted() noexcept
        {
            gLiveDeviceThreads.fetch_add(1, std::memory_order_relaxed);
        }
        ~Counted()
        {
            gLiveDeviceThreads.fetch_sub(1, std::memory_order_relaxed);
        }
        Counted(const Counted&) = delete;
        Counted& operator=(const Counted&) = delete;
    };

    /// @thread dispositivos
    AudioDeviceDescription runCurrent()
    {
        DeviceJob* job = nullptr;
        {
            const std::lock_guard<std::mutex> lock(slotMutex_);
            job = current_.get(); // main no lo suelta hasta que el prober lo entrega: para entonces este hilo ya volvió
        }
        if (job != nullptr)
            job->run();
        return {};
    }

    Counted counted_; ///< primero: se descuenta tras el join del prober
    std::mutex slotMutex_;
    std::shared_ptr<DeviceJob> current_;
    bool delivered_ = false;            ///< sólo main (el callback del prober llega dentro de deliver())
    audio_detail::DeviceProber prober_; ///< último: su destructor espera al hilo antes que nada más
};

/// AudioEngine que reenvía al del host sin poseerlo: AudioCommands lista y describe con el mismo motor que tiene el
/// dispositivo abierto (en ASIO, dos instancias del mismo driver no conviven). No abre ni cierra nada. Al destruirse
/// cancela sus sondas pendientes, que capturan al AudioCommands que las pidió. WS-060 (b): mientras el hilo de
/// dispositivos usa el motor (`busy`), responde desde la caché lo que no está pensado para convivir con él (estado,
/// contadores, describir y listar con descripción, panel); los nombres y las sondas siguen yendo al motor.
class BorrowedAudioEngine final : public AudioEngine
{
public:
    BorrowedAudioEngine(AudioEngine& target, std::shared_ptr<const EngineGate> gate)
        : target_(target), gate_(std::move(gate))
    {
    }

    ~BorrowedAudioEngine() override
    {
        for (const ProbeId id : *probes_)
            target_.cancelProbe(id);
    }

    std::vector<std::string> listBackends() override
    {
        return target_.listBackends();
    }
    std::vector<AudioDeviceInfo> listDevices(std::string_view backend) override
    {
        if (gate_->busy) // describiría cada dispositivo esperando al candado que tiene el hilo de dispositivos
            return {};
        return target_.listDevices(backend);
    }
    AudioBackendDevices listDeviceNames(std::string_view backend) override
    {
        return target_.listDeviceNames(backend);
    }
    AudioDeviceDescription describeDevice(const AudioDeviceSetup& setup) override
    {
        if (gate_->busy)
        {
            AudioDeviceDescription busy;
            busy.backend = setup.backend;
            busy.inputDevice = setup.inputDevice;
            busy.outputDevice = setup.outputDevice;
            DeviceFault::of(engine_texts::causeDeviceBusyOpening()).applyTo(busy);
            return busy;
        }
        return target_.describeDevice(setup);
    }
    ProbeId probeAsync(const AudioDeviceSetup& setup, DeviceProbeCallback callback) override
    {
        auto probes = probes_;
        const ProbeId id = target_.probeAsync(setup,
                                              [probes, callback = std::move(callback)](const DeviceProbeResult& r)
                                              {
                                                  probes->erase(r.id);
                                                  if (callback)
                                                      callback(r);
                                              });
        if (id != 0)
            probes_->insert(id);
        return id;
    }
    bool cancelProbe(ProbeId id) override
    {
        probes_->erase(id);
        return target_.cancelProbe(id);
    }
    std::size_t pumpProbes() override
    {
        return target_.pumpProbes();
    }
    OpenResult open(const AudioDeviceSetup&) override
    {
        return OpenResult{false, "este AudioEngine es prestado: el dispositivo lo abre el AudioHost", status()};
    }
    void close() override
    {
    }
    void setRenderer(AudioRenderer*) override
    {
    }
    AudioEngineStatus status() const override
    {
        return gate_->busy ? gate_->status : target_.status();
    }
    void resetCounters() override
    {
        if (!gate_->busy)
            target_.resetCounters();
    }
    void setListener(AudioEngineListener*) override
    {
    }
    MeterSource& physicalMeters() override
    {
        return target_.physicalMeters();
    }
    bool hasControlPanel() const override
    {
        return !gate_->busy && target_.hasControlPanel();
    }
    void showControlPanel() override
    {
        if (!gate_->busy)
            target_.showControlPanel();
    }

private:
    AudioEngine& target_;
    std::shared_ptr<const EngineGate> gate_;
    std::shared_ptr<std::set<ProbeId>> probes_ = std::make_shared<std::set<ProbeId>>();
};

/// `details` de un audio.deviceFailed (WS-060 b): {"restored": bool[, "restoreError": texto]}.
std::string deviceFailedDetails(bool restored, const std::string& restoreError)
{
    json details{{"restored", restored}};
    if (!restoreError.empty())
        details["restoreError"] = restoreError;
    return details.dump(-1, ' ', false, json::error_handler_t::replace);
}

/// audio.setDevice es estricto (WS-060 b): lo pedido por nombre que no existe en esta máquina es un fallo; sustituirlo
/// por el del sistema (ADR-0004) queda para la preferencia de una sesión.
std::optional<audio_detail::DeviceFault> missingDevice(const AudioDeviceSetup& wanted, const AudioDeviceDescription& d)
{
    const std::string& backend = wanted.backend.empty() ? d.backend : wanted.backend;
    if (!wanted.backend.empty() && d.backend != wanted.backend)
        return audio_detail::DeviceFault::of(engine_texts::causeDeviceNoBackend(wanted.backend));
    if (!wanted.outputDevice.empty() && d.outputDevice != wanted.outputDevice)
        return audio_detail::DeviceFault::of(engine_texts::causeDeviceNoOutput(wanted.outputDevice, backend));
    if (!wanted.inputDevice.empty() && d.inputDevice != wanted.inputDevice)
        return audio_detail::DeviceFault::of(engine_texts::causeDeviceNoInput(wanted.inputDevice, backend));
    return std::nullopt;
}

/// "Salida (backend)" para los avisos.
std::string deviceLabel(const AudioDeviceSetup& setup)
{
    const std::string& name = !setup.outputDevice.empty() ? setup.outputDevice : setup.inputDevice;
    return name.empty() ? setup.backend : name + " (" + setup.backend + ")";
}
} // namespace

const char* toString(InstanceStatus status) noexcept
{
    switch (status)
    {
    case InstanceStatus::None:
        return "none";
    case InstanceStatus::Ready:
        return "ready";
    case InstanceStatus::Pending:
        return "loading";
    case InstanceStatus::NotInCatalog:
        return "notInCatalog";
    case InstanceStatus::LoadFailed:
        return "loadFailed";
    case InstanceStatus::LayoutUnsupported:
        return "layoutUnsupported";
    case InstanceStatus::FormatUnavailable:
        return "formatUnavailable";
    }
    return "none";
}

// --- WS-054 ---
const char* toString(LoopbackPhase phase) noexcept
{
    switch (phase)
    {
    case LoopbackPhase::Idle:
        return "idle";
    case LoopbackPhase::Measuring:
        return "measuring";
    case LoopbackPhase::Done:
        return "done";
    case LoopbackPhase::NoSignal:
        return "noSignal";
    }
    return "idle";
}
// --- fin WS-054 ---

ErrorCode errorCodeFor(CommitError error) noexcept
{
    switch (error)
    {
    case CommitError::Cycle:
        return ErrorCode::RoutingCycle;
    case CommitError::InvalidConnection:
        return ErrorCode::RoutingBadEndpoint;
    case CommitError::LayoutMismatch:
        return ErrorCode::PluginLayoutUnsupported;
    case CommitError::InvalidChannel:
    case CommitError::InvalidNode:
        return ErrorCode::ProtocolBadMessage;
    case CommitError::None:
    case CommitError::UnknownPlugin:
    case CommitError::PluginReused:
        break;
    }
    return ErrorCode::Internal;
}

const char* toString(CommitError error) noexcept
{
    switch (error)
    {
    case CommitError::None:
        return "none";
    case CommitError::UnknownPlugin:
        return "unknownPlugin";
    case CommitError::PluginReused:
        return "pluginReused";
    case CommitError::InvalidChannel:
        return "invalidChannel";
    case CommitError::Cycle:
        return "cycle";
    case CommitError::LayoutMismatch:
        return "layoutMismatch";
    case CommitError::InvalidNode:
        return "invalidNode";
    case CommitError::InvalidConnection:
        return "invalidConnection";
    }
    return "none";
}

bool isStructuralCommand(const Command& command) noexcept
{
    return std::visit(
        [](const auto& c) noexcept -> bool
        {
            using T = std::decay_t<decltype(c)>;
            if constexpr (std::is_same_v<T, ChannelSet>)
                return c.in.has_value() || c.out.has_value() || c.outBus.has_value(); // WS-165: outBus recompila
            else if constexpr (std::is_same_v<T, SendSet>)
                // WS-161: cambiar el destino recompila el grafo; WS-165: la toma (`from`) también
                return c.pre.has_value() || c.hasTarget() || c.from.has_value();
            else
                return std::is_same_v<T, PluginLoad> || std::is_same_v<T, PluginRemove> ||
                       std::is_same_v<T, PluginMove> || std::is_same_v<T, PluginReplace> ||
                       std::is_same_v<T, PluginCopy> || std::is_same_v<T, ChannelAdd> ||
                       std::is_same_v<T, ChannelRemove> || std::is_same_v<T, RoutingConnect> ||
                       std::is_same_v<T, RoutingDisconnect> || std::is_same_v<T, RoutingAddNode> ||
                       std::is_same_v<T, RoutingRemoveNode> || std::is_same_v<T, SendAdd> ||
                       std::is_same_v<T, SendRemove> || std::is_same_v<T, ChannelAddBus> ||
                       std::is_same_v<T, RoutingToLinear> || std::is_same_v<T, ChannelMove>; // WS-135
        },
        command);
}

//======================================================================================================================

struct AudioHost::Impl final : public AudioEngineListener,
                               public EditorListener,
                               public plugins_detail::PluginEventListener
{
    enum class Mode : std::uint8_t
    {
        Strict,  ///< comando: cualquier fallo nuevo rechaza el cambio
        Tolerant ///< arranque, sesión nueva, catálogo: lo que no carga o no compila queda en silencio con aviso
    };

    enum class DevicePhase : std::uint8_t
    {
        Closed,  ///< sin pedir (o el host no abre dispositivos)
        Probing, ///< sonda en el hilo de sondas del motor (el anterior, si lo había, sigue sonando)
        Opening, ///< WS-060 (b): open() por lanzar o en curso en el hilo de dispositivos del host (`job`)
        Open,
        Failed
    };

    /// WS-060 (b): el dispositivo que sonaba cuando llegó el pedido; se vuelve a él si el nuevo falla.
    struct Previous
    {
        AudioDeviceSetup setup;
        std::optional<AudioDeviceDescription> description;
        AudioDeviceSetup wanted;
        bool wantedExplicit = false;
    };

    /// WS-060 (b): pedido que llegó con un open() en curso.
    struct DeviceRequest
    {
        AudioDeviceSetup setup;
        bool explicitChannels = false;
        bool strict = false;
    };

    struct Instance
    {
        InstanceStatus status = InstanceStatus::None;
        ProcessSetup setup; ///< con el que se preparó (Ready) o se intentó (fallos)
        PluginFormatId format = PluginFormatId::Vst3;
        std::string uid; ///< ref con la que se cargó: si la sesión la cambia (plugin.replace), instancia nueva
        std::uint64_t token = 0;
        std::uint64_t droppedSeen = 0;
        bool nonFiniteNotified = false;
        bool missingNotified = false;
        /// WS-334: por qué falló la instancia: un texto (del cargador del plugin) o `{"code", "args"}`; null = sin
        /// fallo. Su español sale de engine_texts::causeMessage().
        engine_texts::Cause errorCause;
        // --- WS-115 ---
        std::string version;                  ///< versión del catálogo con la que se cargó (caché del editor)
        std::optional<EditorSize> editorSize; ///< de la caché, de la medida en frío o de la ventana
        bool editorMeasureDone = false;       ///< ya no hace falta medir en frío (medido, sin editor o con ventana)
        // --- WS-264 (a) ---
        std::string label; ///< labelOf() al adoptarla: el detalle de `plugin.exception` desde donde no hay sesión
        std::string name;  ///< nameOf() al adoptarla: el nombre corto del aviso `plugin.exception` (WS-264 c1)
        /// Bits de PluginCall ya avisados con `plugin.exception`; se vacía al crear otra instancia. Mutable: runtime()
        /// (const) también pregunta hasEditor al plugin.
        mutable std::uint8_t exceptionsNotified = 0;
        // --- WS-268 ---
        /// El grafo no pudo volver a prepararla al abrir o reabrir el dispositivo (prepareToRender): suena en seco y se
        /// publica `instance: "loadFailed"`. Por dentro sigue Ready: el grafo la conserva y la vuelve a preparar en la
        /// siguiente apertura. `unpreparedText` es el texto del último aviso (`plugin.loadFailed`) que se dio.
        bool unprepared = false;
        std::string unpreparedText;
    };

    struct Arrival
    {
        std::uint32_t plugin = 0;
        std::uint64_t token = 0;
        std::unique_ptr<PluginInstance> instance;
        std::string error;
    };

    struct InstantiateSlot
    {
        bool returned = false;
        bool called = false;
        std::unique_ptr<PluginInstance> instance;
        std::string error;
    };

    struct Rejected
    {
        ChannelStrip strip; ///< tal como era al rechazarse: si cambia, se vuelve a intentar
        std::string reason;
    };

    struct EditorState
    {
        EditorVisibility visibility = EditorVisibility::Closed;
        EditorPlacement placement;
    };

    Impl(AudioHostOptions optionsIn, PluginCatalog& catalogIn) : options(std::move(optionsIn)), catalog(catalogIn)
    {
        if (!options.clock)
            options.clock = [] { return Clock::now(); };
        graph_detail::AudioGraphOptions graphOptions;
        graphOptions.clock = options.clock;
        graphOptions.urgentPanic = options.urgentPanic; // WS-179 (c)
        graph = std::make_unique<graph_detail::AudioGraphImpl>(graphOptions);
        auto formatList = options.formatsFactory ? options.formatsFactory() : createBuiltInPluginFormats();
        for (auto& format : formatList)
            formats.add(std::move(format));
        audio = options.engineFactory ? options.engineFactory() : createAudioEngine();
        audio->setListener(this);
        loopbackStage.setInner(graph.get()); // WS-054: el renderer del motor envuelve al grafo sin tocarlo
        audio->setRenderer(&loopbackStage);
        // WS-086 (b): miniaturas de los editores; el almacén antes que el host de editores (lo usa su gancho).
        plugins_detail::ThumbnailStoreOptions thumbnailOptions;
        thumbnailOptions.directory = options.thumbnailDirectory;
        thumbnails = std::make_unique<plugins_detail::ThumbnailStore>(std::move(thumbnailOptions));
        publishedCatalog = thumbnails->catalogIndex();
        editors = std::make_unique<plugins_detail::JucePluginEditorHost>([this](PluginId id)
                                                                         { return graph->findPlugin(id); });
        editors->setListener(this);
        editors->setBeforeHideHook([this](PluginId id) { captureBeforeHide(id); });
        // WS-125: el guardián del primer plano es del proceso; el motor lo fija con su opción.
        plugins_detail::JucePluginEditorHost::setForegroundKeeper(options.foregroundGuardian,
                                                                  options.foregroundGuardian);
        if (options.displayProvider)
            editors->setDisplayProvider(options.displayProvider); // WS-068 (a): pantallas virtuales de los tests
        const auto now = options.clock();
        lastMaintenance = now;
        lastMeters = now;
        lastStatusRefresh = now;
        publishedStatus = audio->status();
        gate->status = publishedStatus;
        if (!options.xrunLogDirectory.empty()) // WS-153: registro de cortes en disco (main, por lotes)
            xrunDiskLog = std::make_unique<XrunDiskLog>(options.xrunLogDirectory);
    }

    ~Impl() override
    {
        shutdown();
        editors->setListener(nullptr);
        editors->setBeforeHideHook(nullptr); // WS-086 (b)
        editors.reset();                     // cierra las ventanas antes de destruir las instancias
        for (auto& [instance, id] : instanceIds)
            if (auto* hosted = asHostedPluginInstance(const_cast<PluginInstance*>(instance)))
                hosted->setEventListener(nullptr);
        instanceIds.clear();
        audio.reset(); // ya sin renderer
        graph.reset();
    }

    void shutdown()
    {
        if (shutDown)
            return;
        pullXrunCuts(); // WS-153: los últimos cortes, al registro en disco
        flushXrunLog();
        shutDown = true;
        if (editors)
            editors->closeAll();
        if (audio)
        {
            if (probe != 0)
                audio->cancelProbe(probe);
            probe = 0;
            // WS-060 (b): un open() en curso termina antes (con tope); después se cierra en el mismo hilo que abrió el
            // driver y el hilo se destruye. Reloj real: el de las opciones lo mueven los tests a mano.
            const auto deadline = Clock::now() + options.deviceShutdownTimeout;
            if (job)
            {
                if (!deviceThread->waitUntil(deadline))
                {
                    abandonEngine();
                    return;
                }
                job.reset();
                deviceThread->clear();
            }
            else
                detachEngine(); // renderer y listener fuera en main: el grafo se libera aquí, no en el hilo
            gate->busy = true;  // desde aquí nadie debe tocar el motor (AudioCommands se cierra después)
            if (deviceThread)
            {
                auto closing = std::make_shared<DeviceJob>();
                closing->kind = DeviceJob::Kind::Close;
                closing->engine = audio.get();
                deviceThread->post(closing);
                if (!deviceThread->waitUntil(deadline))
                {
                    abandonEngine();
                    return;
                }
                deviceThread->clear();
                deviceThread.reset(); // join: no queda ningún hilo
            }
            else
                audio->close();
            gate->busy = false;
        }
        devicePhase = DevicePhase::Closed;
        publishedStatus = AudioEngineStatus{};
        waiters.clear();
        queuedWaiters.clear();
        queued.reset();
        previous.reset();
    }

    /// WS-060 (b): el driver no volvió en el tope de shutdown(). Se abandonan a propósito el AudioEngine y el hilo de
    /// dispositivos (fuga deliberada: siguen dentro del driver) para que el cierre del motor no se cuelgue. El motor ya
    /// no tiene renderer ni listener, así que el grafo se puede destruir.
    void abandonEngine()
    {
        abandoned = true;
        gate->busy = true;
        (void)audio.release();
        (void)deviceThread.release(); // conserva el trabajo en curso (lo referencia su hueco)
        job.reset();
        devicePhase = DevicePhase::Closed;
        publishedStatus = AudioEngineStatus{};
        waiters.clear();
        queuedWaiters.clear();
        queued.reset();
        previous.reset();
    }

    // --- Avisos que llegan en main fuera de pump(): se apuntan y pump() los atiende --------------------------------

    void audioEngineStatusChanged(const AudioEngineStatus& status) override
    {
        latestStatus = status;
        statusDirty = true;
    }

    void onEditorAction(PluginId plugin, EditorAction action) override
    {
        editorActions.emplace_back(plugin, action);
    }

    /// WS-115: la ventana leyó el tamaño natural y los límites del editor (al crearla o cuando cambian).
    void onEditorSizeKnown(PluginId plugin, const EditorSize& size, bool scalableKnown) override
    {
        const auto it = instances.find(plugin.value);
        if (it == instances.end() || it->second.status != InstanceStatus::Ready)
            return;
        auto& entry = it->second;
        entry.editorMeasureDone = true; // con la ventana creada ya no se mide en frío
        auto merged = size;
        if (!scalableKnown) // la ventana aún no probó la escala: vale lo medido en frío o lo de la caché
            merged.scalable = entry.editorSize && entry.editorSize->scalable;
        if (entry.editorSize == merged)
            return;
        entry.editorSize = merged;
        rememberEditorSize(entry, merged);
        stateDirty = true;
    }

    /// WS-115: guarda el tamaño del editor en la caché del catálogo (formato + uid + versión).
    void rememberEditorSize(const Instance& entry, const EditorSize& size)
    {
        catalog.rememberEditorSize(entry.format, entry.uid, entry.version, size);
    }

    /// WS-115: mide en frío (sin ventana) el editor de una instancia que aún no tiene `editorSize`: como mucho una por
    /// mantenimiento, fuera de la carga, y nunca con su editor abierto. El resultado va a la caché del catálogo.
    void measurePendingEditor()
    {
        if (!options.coldEditorMeasure)
            return; // por defecto, al primer editor.open (kEditorMeasureBudgetMs)
        for (auto& [id, entry] : instances)
        {
            if (entry.status != InstanceStatus::Ready || entry.editorMeasureDone || entry.editorSize)
                continue;
            entry.editorMeasureDone = true;
            if (editors->visibility(PluginId{id}) != EditorVisibility::Closed)
                continue; // la ventana avisa con onEditorSizeKnown()
            auto* hosted = asHostedPluginInstance(graph->findPlugin(PluginId{id}));
            if (hosted == nullptr || !pluginHasEditor(PluginId{id}, *hosted, nullptr)) // WS-264 (a)
                continue;
            EditorMeasureRecord record;
            record.plugin = PluginId{id};
            record.format = entry.format;
            record.uid = entry.uid;
            {
                const LongOperation busy(options.longOperation); // WS-112: crear el editor bloquea main
                record.size = guardPlugin( // WS-264 (a): sin medida, como un editor que no se pudo crear
                    PluginId{id}, nullptr, kEditorNoSize, [&] { return hosted->measureEditor(record.stats); },
                    [&]
                    {
                        record.stats.error = "el plugin lanzó una excepción al medir el editor";
                        return std::optional<EditorSize>{};
                    });
            }
            editorMeasurements.push_back(record); // con su coste: kEditorMeasureBudgetMs se comprueba en la evidencia
            if (record.size)
            {
                entry.editorSize = record.size;
                rememberEditorSize(entry, *record.size);
                stateDirty = true;
            }
            return; // una por mantenimiento
        }
    }

    void onEditorChanged(PluginId plugin, EditorVisibility visibility, const EditorPlacement& placement) override
    {
        if (visibility == EditorVisibility::Closed)
            editorStates.erase(plugin.value);
        else
            editorStates[plugin.value] = EditorState{visibility, placement};
        // WS-086 (b): cadencia de miniaturas (800 ms, 3 s, cada 15 s) sólo con la ventana visible.
        if (visibility == EditorVisibility::Visible)
            thumbnailSchedule.shown(plugin, options.clock());
        else
            thumbnailSchedule.hidden(plugin);
        stateDirty = true;
    }

    void onPluginLatencyChanged(PluginInstance&, int) override
    {
        // runMaintenance() sondea latencySamples() y recompila tras kLatencySettleMs; aquí sólo se publica.
        stateDirty = true;
    }

    void onPluginParameterLayoutChanged(PluginInstance& instance, std::uint32_t) override
    {
        if (const auto it = instanceIds.find(&instance); it != instanceIds.end())
            layoutChanged.insert(it->second);
    }

    void onPluginRestarted(PluginInstance& instance, std::uint64_t droppedRecallEvents) override
    {
        if (const auto it = instanceIds.find(&instance); it != instanceIds.end())
            restarted.emplace_back(it->second, droppedRecallEvents);
    }

    void onPluginLog(PluginInstance&, const plugins_detail::PluginLogMessage&) override
    {
        // El motor no tiene log propio todavía; los mensajes del plugin se descartan (CLAP clap.log).
    }

    /// WS-264 (b): el temporizador de la instancia (fuera de pump()) contuvo una excepción de dispatchPendingEvents():
    /// el mismo aviso que la barrera de maintain() (`plugin.exception`, `events`, uno por instancia). Sale en el pump()
    /// siguiente con los demás avisos. @thread main
    void onPluginException(PluginInstance& instance, const std::string& what) override
    {
        if (const auto it = instanceIds.find(&instance); it != instanceIds.end())
            notePluginException(PluginId{it->second}, nullptr, what, kKeepsPlaying);
    }

    // --- Instancias --------------------------------------------------------------------------------------------------

    ProcessSetup baseSetup(const SessionModel& s) const
    {
        ProcessSetup setup;
        if (job)
        {
            // WS-060 (b): con un open() en el hilo de dispositivos no se pregunta al motor; vale el formato pedido.
            setup.sampleRate = opening.sampleRate > 0.0 ? opening.sampleRate : s.audio.sampleRate;
            setup.maxBlockSize = opening.bufferSize > 0 ? opening.bufferSize : s.audio.bufferSize;
        }
        else
        {
            const auto status = audio->status();
            const bool open = status.state == EngineState::Running || status.state == EngineState::DeviceLost;
            setup.sampleRate = open && status.sampleRate > 0.0 ? status.sampleRate : s.audio.sampleRate;
            setup.maxBlockSize = open && status.bufferSize > 0 ? status.bufferSize : s.audio.bufferSize;
        }
        if (setup.sampleRate <= 0.0)
            setup.sampleRate = 48000.0;
        if (setup.maxBlockSize <= 0)
            setup.maxBlockSize = 64;
        return setup;
    }

    int declaredSidechain(const PluginModel& model) const
    {
        if (const auto description = catalog.find(model.ref.format, model.ref.uid))
            return std::clamp(description->sidechainChannels, 0, 2);
        return std::clamp(model.sidechainChannels.value_or(0), 0, 2);
    }

    /// Aviso de esta vuelta. WS-257: `plugin` o `channel` dicen de quién habla (como mucho uno; sin asignar = ninguno).
    /// WS-334: `args` (texto JSON; vacío = el aviso no tiene forma en los catálogos) viaja junto al texto en español.
    void notice(NoticeLevel level, std::string code, std::string message, PluginId plugin = {}, ChannelId channel = {},
                JsonText args = {})
    {
        Notice n{level, std::move(code), std::move(message)};
        n.nodeId = plugin;
        n.channelId = channel;
        n.args = std::move(args);
        notices.push_back(std::move(n));
    }

    /// WS-334: aviso cuyo texto y `args` salen de EngineTexts.
    void notice(NoticeLevel level, std::string code, const engine_texts::EngineText& text, PluginId plugin = {},
                ChannelId channel = {})
    {
        notice(level, std::move(code), text.message, plugin, channel, text.args);
    }

    /// El nombre propio de un canal; vacío si no lo tiene (WS-334: ese aviso sale sin `args`, no se inventa «Canal N»).
    static std::string ownNameOf(const SessionModel& s, ChannelId id)
    {
        for (const auto& channel : s.channels)
            if (channel.id == id)
                return channel.name;
        return {};
    }

    /// Nombre de un canal para el usuario (WS-257): el suyo o «Canal N» (la regla de channel.add).
    static std::string channelNameOf(const SessionModel& s, ChannelId id)
    {
        for (const auto& channel : s.channels)
            if (channel.id == id && !channel.name.empty())
                return channel.name;
        return "Canal " + std::to_string(id.value);
    }

    // --- WS-264 (a, capa 1): barrera en cada llamada al plugin en main ---
    /// Llama a `fn` (código del plugin `id` sin camino de fallo propio). Si lanza, la excepción no sale: avisa
    /// `plugin.exception` (una vez por instancia y operación) y devuelve `fallback()`. `model` da la etiqueta del aviso
    /// (nullptr = la guardada al adoptar la instancia). Sin excepción no cuesta nada (excepciones por tablas). Nunca en
    /// el hilo de audio. @thread main @blocking lo que tarde el plugin
    template <typename Fn, typename Fallback>
    auto guardPlugin(PluginId id, const PluginModel* model, Consequence consequence, Fn&& fn, Fallback&& fallback) const
        -> decltype(fn())
    {
        try
        {
            return fn();
        }
        catch (const std::exception& error)
        {
            notePluginException(id, model, error.what(), consequence);
        }
        catch (...)
        {
            notePluginException(id, model, "excepción desconocida", consequence);
        }
        return fallback();
    }

    /// Aviso `plugin.exception` (warning, `reason` = la operación) si esa instancia aún no lo dio para esa operación.
    /// La operación sale de la consecuencia (`callOf`, también en Release: no hay par que pueda descuadrarse). Va a
    /// `guardNotices` (mutable: también desde runtime()) y sale con los demás avisos del pump(). @thread main
    void notePluginException(PluginId id, const PluginModel* model, const std::string& what,
                             Consequence consequence) const
    {
        const PluginCall call = callOf(consequence);
        // WS-264 (b, H11): primero el bit; la etiqueta (memoria) sólo para el aviso que sí sale. Un plugin que lanza
        // en cada actualización o en cada vuelta de su temporizador no paga más que la excepción.
        const Instance* entry = nullptr;
        if (const auto it = instances.find(id.value); it != instances.end())
        {
            const auto bit = static_cast<std::uint8_t>(1u << static_cast<unsigned>(call));
            if ((it->second.exceptionsNotified & bit) != 0)
                return;
            it->second.exceptionsNotified = static_cast<std::uint8_t>(it->second.exceptionsNotified | bit);
            entry = &it->second;
        }
        // WS-264 (c1): aviso corto para el usuario (nombre, sin `plN`, sin formato y sin el detalle de la excepción).
        const bool known = model != nullptr || (entry != nullptr && !entry->name.empty());
        const std::string name = model != nullptr ? nameOf(*model) : known ? entry->name : std::string();
        // WS-334: el texto y los `args` salen de la misma forma; sin nombre, «Un plugin» y sin `args`.
        const auto text =
            engine_texts::pluginException(known ? std::string_view(name) : std::string_view(), consequence);
        Notice notice{NoticeLevel::Warning, "plugin.exception", text.message};
        notice.reason = reasonOf(call);
        notice.nodeId = id; // WS-257
        notice.args = text.args;
        guardNotices.push_back(std::move(notice));
        // El detalle, sólo al informe (no se difunde): la etiqueta completa y lo que dijo la excepción.
        const std::string label = model != nullptr                            ? labelOf(*model)
                                  : entry != nullptr && !entry->label.empty() ? entry->label
                                                                              : toString(id);
        Notice detail{NoticeLevel::Warning, "plugin.exceptionDetail",
                      label + " dio un error interno al " + actionOf(call) + " (" + what + ")."};
        detail.reason = reasonOf(call);
        pendingLog.push_back(std::move(detail));
    }

    /// hasEditor() a través de la barrera: si lanza, «sin editor». @thread main
    bool pluginHasEditor(PluginId id, const PluginInstance& instance, const PluginModel* model) const
    {
        return guardPlugin(id, model, kNoEditor, [&] { return instance.hasEditor(); }, [] { return false; });
    }
    // --- fin WS-264 (a, capa 1) ---

    // --- WS-048 (a) ---
    /// Completa el `result` de plugin.load con la latencia real de la instancia recién adoptada (`latencySamples`;
    /// null si aún no está lista). Avisa con `plugin.latencyDiffers` si la del catálogo (medida a 48 kHz y escalada
    /// a la tasa real) difiere en más de un bloque.
    void annotatePluginLoad(const SessionModel& s, EditOutcome& outcome)
    {
        auto data = nlohmann::json::parse(outcome.data, nullptr, false);
        if (!data.is_object() || !data.contains("nodeId") || !data["nodeId"].is_string())
            return;
        const auto id = parsePluginId(data["nodeId"].get<std::string>());
        if (!id)
            return;
        const auto entry = instances.find(id->value);
        PluginInstance* instance = graph->findPlugin(*id);
        if (entry == instances.end() || entry->second.status != InstanceStatus::Ready || instance == nullptr)
        {
            data["latencySamples"] = nullptr;
            outcome.data = data.dump();
            return;
        }
        const int real = instance->latencySamples();
        data["latencySamples"] = real;
        outcome.data = data.dump();

        const PluginModel* model = findPlugin(s, *id);
        if (model == nullptr)
            return;
        const auto description = catalog.find(model->ref.format, model->ref.uid);
        if (!description || description->latencySamples48k < 0)
            return;
        const auto& setup = entry->second.setup;
        const double expected = description->latencySamples48k * setup.sampleRate / 48000.0;
        if (std::abs(static_cast<double>(real) - expected) > static_cast<double>(setup.maxBlockSize))
        {
            const auto text = engine_texts::pluginLatencyDiffers(nameOf(*model), real, std::lround(expected));
            notice(NoticeLevel::Warning, "plugin.latencyDiffers", text, model->id);
        }
    }
    // --- fin WS-048 (a) ---

    /// Nombre corto para el usuario (sin `plN` ni formato): el del modelo, el del catálogo o el uid.
    static std::string nameOf(const PluginModel& model)
    {
        const std::string name = !model.label.empty() ? model.label : model.ref.name;
        return name.empty() ? model.ref.uid : name;
    }

    static std::string labelOf(const PluginModel& model)
    {
        const std::string name = !model.label.empty() ? model.label : model.ref.name;
        return toString(model.id) + " (" + (name.empty() ? model.ref.uid : name) + ", " +
               std::string(toString(model.ref.format)) + ")";
    }

    /// Plugins que el catálogo no conoce (ADR-0004 §4: nunca describeFile en el motor): instancia `notInCatalog`, en
    /// seco, y `missing`. Como EngineImpl (WS-013), con el catálogo vacío (nunca escaneado) no se sabe si faltan:
    /// `missing` no cambia, pero el plugin tampoco se puede cargar. `plugin.notInCatalog` avisa una vez por plugin,
    /// salvo que el motor ya lo hubiera marcado `missing` (entonces avisó él con `session.pluginMissing`, WS-025 b).
    bool updateMissing(SessionModel& s)
    {
        bool changed = false;
        const bool catalogKnown = !catalog.all().empty();
        for (auto& plugin : s.plugins)
        {
            const bool found = catalog.find(plugin.ref.format, plugin.ref.uid).has_value();
            const bool wasMissing = plugin.missing;
            if (found ? plugin.missing : (catalogKnown && !plugin.missing))
            {
                plugin.missing = !found;
                changed = true;
            }
            Instance& entry = instances[plugin.id.value];
            if (!found)
            {
                if (entry.status == InstanceStatus::None)
                    entry.status = InstanceStatus::NotInCatalog;
                if (!entry.missingNotified)
                {
                    entry.missingNotified = true;
                    if (!wasMissing)
                        notice(NoticeLevel::Warning, "plugin.notInCatalog",
                               engine_texts::pluginNotInCatalog(nameOf(plugin), catalogKnown), plugin.id);
                }
            }
            else
            {
                entry.missingNotified = false;
                if (entry.status == InstanceStatus::NotInCatalog)
                    entry.status = InstanceStatus::None;
            }
        }
        return changed;
    }

    /// Causa de un prepare() rechazado, al crear la instancia (adoptNew) o al volver a prepararla cuando se abre el
    /// dispositivo (WS-268: la misma). WS-257: sin el nombre, que va en «No se pudo cargar <nombre>: …». WS-334: su
    /// español («no acepta N canales a R Hz[ (excepción del plugin: …)]») sale de la forma `plugin.rejected[Threw]`.
    static engine_texts::Cause rejectedCause(const ProcessSetup& setup, const std::string& thrown)
    {
        return engine_texts::causeRejected(setup.numChannels, static_cast<int>(setup.sampleRate), thrown);
    }

    /// Prepara y adopta una instancia recién creada; actualiza la proyección del modelo. false = fallo (en `entry`).
    bool adoptNew(SessionModel& s, std::uint32_t id, std::unique_ptr<PluginInstance> instance,
                  const ProcessSetup& setup, Instance& entry)
    {
        PluginModel* model = findPlugin(s, PluginId{id});
        if (model == nullptr || instance == nullptr)
        {
            entry.status = InstanceStatus::None;
            return false;
        }
        entry.label = labelOf(*model); // WS-264 (a)
        entry.name = nameOf(*model);   // WS-264 (c1)
        // El blob manda sobre los parámetros proyectados (ADR-0004 §5). WS-264 (a): setState y prepare son código del
        // plugin con un camino de fallo propio; si lanzan, es ese mismo camino con la excepción en el texto.
        if (model->state)
        {
            bool accepted = false;
            const auto thrown = pluginThrew([&] { accepted = instance->setState(*model->state); });
            if (!accepted)
                notice(NoticeLevel::Warning, "plugin.stateRejected",
                       engine_texts::pluginStateRejected(nameOf(*model), thrown), model->id);
        }
        bool prepared = false;
        const auto prepareThrew = pluginThrew([&] { prepared = instance->prepare(setup); });
        if (!prepared)
        {
            entry.status = InstanceStatus::LayoutUnsupported;
            entry.errorCause = rejectedCause(setup, prepareThrew ? *prepareThrew : std::string());
            return false;
        }
        auto& parameters = instance->parameters();
        if (!model->state)
            for (const auto& param : model->params)
                if (const auto index = parameters.find(param.id))
                    guardPlugin( // WS-264 (a)
                        PluginId{id}, model, kDefaultValue,
                        [&] { parameters.setValue(*index, param.value, ChangeSource::Session); }, [] {});
        PluginInstance* raw = instance.get();
        if (!graph->adoptPlugin(PluginId{id}, std::move(instance), setup))
        {
            entry.status = InstanceStatus::LoadFailed;
            entry.errorCause = engine_texts::causeDuplicate();
            return false;
        }
        if (auto* hosted = asHostedPluginInstance(raw))
            hosted->setEventListener(this);
        instanceIds[raw] = id;
        entry.status = InstanceStatus::Ready;
        entry.setup = setup;
        entry.errorCause = nullptr;
        // Proyección real (nombres, unidades, pasos) y lo que se descarte de los ecos de setState/setValue.
        model->params = project(PluginId{id}, *model, parameters);
        model->sidechainChannels = setup.sidechainChannels;
        drainUpdates(*raw);
        return true;
    }

    /// projectParameters() con el aviso `plugin.exception` si el plugin no dio algún texto (WS-264 a). @thread main
    std::vector<ParamProjection> project(PluginId id, const PluginModel& model, const ParameterModel& parameters)
    {
        plugins_detail::ProjectionTextFailures failures;
        auto projected = plugins_detail::projectParameters(parameters, &failures);
        if (failures.count > 0)
            notePluginException(id, &model, failures.firstError, kRawText);
        return projected;
    }

    static void drainUpdates(PluginInstance& instance)
    {
        std::array<ParamUpdate, 64> buffer{};
        while (instance.parameters().takeUpdates(buffer) == buffer.size())
        {
        }
    }

    InstanceStatus instantiate(SessionModel& s, std::uint32_t id, const ProcessSetup& setup)
    {
        Instance& entry = instances[id];
        PluginModel* model = findPlugin(s, PluginId{id});
        entry.format = model->ref.format;
        entry.uid = model->ref.uid;
        entry.name = nameOf(*model); // WS-257: el aviso de carga fallida lo nombra (aunque no llegue a haber instancia)
        entry.setup = setup;
        entry.errorCause = nullptr;
        entry.editorSize.reset(); // WS-115: instancia nueva, se vuelve a mirar la caché
        entry.editorMeasureDone = false;
        entry.exceptionsNotified = 0; // WS-264 (a): instancia nueva, avisos nuevos
        entry.unprepared = false;     // WS-268
        entry.unpreparedText.clear();
        const auto description = catalog.find(model->ref.format, model->ref.uid);
        if (!description)
            return entry.status = InstanceStatus::NotInCatalog;
        entry.version = description->ref.version;
        // WS-115: sin escala de contenido si la caché dice que este tipo no la admite (o la rechazó al abrirse).
        editors->setContentScaleAllowed(PluginId{id}, !(description->editorSize && !description->editorSize->scalable));
        if (description->editorSize) // WS-115: caché del catálogo para este archivo y versión
        {
            entry.editorSize = description->editorSize;
            EditorMeasureRecord record;
            record.plugin = PluginId{id};
            record.format = entry.format;
            record.uid = entry.uid;
            record.fromCache = true;
            record.size = description->editorSize;
            editorMeasurements.push_back(record);
        }
        PluginFormat* format = formats.find(model->ref.format);
        if (format == nullptr)
        {
            entry.errorCause = engine_texts::causeFormatUnavailable(toString(model->ref.format));
            return entry.status = InstanceStatus::FormatUnavailable;
        }
        auto slot = std::make_shared<InstantiateSlot>();
        const std::uint64_t token = ++nextToken;
        entry.token = token;
        std::weak_ptr<int> weak = alive;
        // WS-112: la carga en frío bloquea main (1,1 s con Pro-Q 4 en WS-107): el latido lo contesta red mientras
        // tanto.
        const LongOperation busy(options.longOperation);
        // WS-264 (a): el formato y el constructor del plugin pueden lanzar: es el fallo de carga de siempre, con la
        // excepción en el texto. Lo que el formato hubiera entregado antes de lanzar se descarta (se destruye aquí).
        const auto thrown = pluginThrew(
            [&]
            {
                format->instantiate(
                    *description, setup,
                    [this, slot, weak, id, token](std::unique_ptr<PluginInstance> instance, std::string error)
                    {
                        if (!slot->returned)
                        {
                            slot->instance = std::move(instance);
                            slot->error = std::move(error);
                            slot->called = true;
                            return;
                        }
                        if (weak.expired())
                            return; // el host ya no existe: la instancia se destruye aquí, en main
                        arrivals.push_back({id, token, std::move(instance), std::move(error)});
                    });
            });
        slot->returned = true;
        if (thrown)
        {
            slot->instance.reset();
            entry.errorCause = engine_texts::causeCreateThrew(*thrown);
            return entry.status = InstanceStatus::LoadFailed;
        }
        if (!slot->called)
            return entry.status = InstanceStatus::Pending;
        if (slot->instance == nullptr)
        {
            setLoaderError(entry, std::move(slot->error));
            return entry.status = InstanceStatus::LoadFailed;
        }
        return adoptNew(s, id, std::move(slot->instance), setup, entry) ? InstanceStatus::Ready : entry.status;
    }

    /// El error de un formato que no entregó instancia, para el texto de `plugin.loadFailed`: sin el prefijo
    /// `plugin.loadFailed: ` que antepone el cargador (WS-257) y, si viene vacío, «el formato no devolvió ninguna
    /// instancia». WS-271 (R4 b): lo comparten la creación síncrona (instantiate) y la llegada asíncrona (pump).
    /// WS-334: se guarda como causa: las frases del propio cargador se reconocen por su texto (`loaderCause`), lo que
    /// escribe JUCE, el sistema o el plugin va tal cual (no se traduce) y la falta de instancia es la causa
    /// `plugin.noInstance`.
    static void setLoaderError(Instance& entry, std::string error)
    {
        constexpr std::string_view kLoaderPrefix = "plugin.loadFailed: ";
        if (error.rfind(kLoaderPrefix, 0) == 0)
            error.erase(0, kLoaderPrefix.size());
        entry.errorCause = error.empty() ? engine_texts::causeNoInstance() : engine_texts::loaderCause(error);
    }

    /// Saca una instancia del grafo (que ya no debe estar en la descripción publicada). Cierra antes su editor.
    void retire(std::uint32_t id)
    {
        editors->close(PluginId{id}); // WS-086 (b): su gancho captura antes la miniatura (va al catálogo del tipo)
        thumbnails->forget(PluginId{id});
        thumbnailSchedule.forget(PluginId{id});
        if (PluginInstance* instance = graph->findPlugin(PluginId{id}))
        {
            if (auto* hosted = asHostedPluginInstance(instance))
                hosted->setEventListener(nullptr);
            instanceIds.erase(instance);
        }
        graph->retirePlugin(PluginId{id});
        pushedBypass.erase(id); // AudioGraph::retirePlugin() olvida su bypass: la instancia nueva lo recibe otra vez
        if (const auto it = instances.find(id); it != instances.end())
        {
            it->second.status = InstanceStatus::None;
            it->second.unprepared = false; // WS-268: la marca se va con la instancia
            it->second.unpreparedText.clear();
        }
        resendParams.erase(id);
        planInFlight.erase(id); // WS-271 (R2), WS-274 (D-1)
    }

    /// Bypass de un plugin recién adoptado, antes del commit que lo pone en el grafo (su bloque nace con él).
    void pushBypass(const SessionModel& s, std::uint32_t id)
    {
        if (const PluginModel* model = findPlugin(s, PluginId{id}))
        {
            const bool bypass = effectiveBypass(id, model->bypass);
            graph->setPluginControl({model->id, bypass});
            pushedBypass[id] = bypass;
        }
    }

    /// WS-220 (a): bypass que ve el grafo = el guardado en la sesión O «alguien lo escucha sin plugin».
    [[nodiscard]] bool effectiveBypass(std::uint32_t id, bool saved) const
    {
        return saved || std::find(listenBypass.begin(), listenBypass.end(), id) != listenBypass.end();
    }

    /// WS-257: el nombre del plugin (sin `plN`); sin él, «un plugin». WS-334: texto y `args` de la forma
    /// `engine.error.plugin.loadFailed` o `plugin.layoutUnsupported` (con o sin causa).
    ErrorInfo loadError(std::uint32_t, const Instance& entry) const
    {
        const bool layout = entry.status == InstanceStatus::LayoutUnsupported;
        const auto text = engine_texts::pluginLoadFailedError(layout, entry.name, entry.errorCause);
        ErrorInfo info{layout ? ErrorCode::PluginLayoutUnsupported : ErrorCode::PluginLoadFailed, text.message, {}};
        info.args = text.args;
        return info;
    }

    /// `plugin.loadFailed` de una entrada fallida (reconciliación, llegada asíncrona): «No se pudo cargar <nombre>:
    /// <causa>. Suena en seco.» y, con nombre, sus argumentos. WS-334.
    void noticeLoadFailed(std::uint32_t id, const Instance& entry)
    {
        notice(NoticeLevel::Error, "plugin.loadFailed", engine_texts::pluginLoadFailed(entry.name, entry.errorCause),
               PluginId{id});
    }

    // --- Reconciliación sesión -> grafo ------------------------------------------------------------------------------

    struct Reconciled
    {
        std::optional<ErrorInfo> error;
        bool morePending = false; ///< quedan plugins por cargar (presupuesto agotado)
        bool modelChanged = false;
    };

    /// Quita de las cadenas los plugins sin instancia lista o que no tocan (inactivos, faltantes, en sustitución): en
    /// forma lineal suenan en seco; en forma libre describeRack() los vuelve Sum de paso con su NodeId.
    void filterReady(RackLayout& rack, const std::map<std::uint32_t, ProcessSetup>& needed,
                     const std::unordered_set<std::uint32_t>& excluded) const
    {
        for (auto& strip : rack.channels)
            std::erase_if(strip.chain,
                          [&](PluginId id)
                          {
                              if (needed.count(id.value) == 0 || excluded.count(id.value) != 0)
                                  return true;
                              const auto it = instances.find(id.value);
                              return it == instances.end() || it->second.status != InstanceStatus::Ready;
                          });
    }

    /// Commit canal a canal: los que no compilan quedan inactivos (en silencio) con aviso (ADR-0006: un canal inválido
    /// no deja sin audio al resto). Sólo en modo tolerante.
    void tolerantCommit(const SessionModel& sessionForNotices, const RackLayout& filtered, const RackLayout& original)
    {
        RackLayout trial = filtered;
        // WS-252: el bus de escucha (al final de `filtered`, fuera de `original`) no se prueba canal a canal: sigue
        // activo en cada prueba y sus tomas aparecen con sus canales de origen.
        for (std::size_t i = 0; i < trial.channels.size(); ++i)
            trial.channels[i].active = i >= original.channels.size() && filtered.channels[i].active;
        bool committed = false;
        for (std::size_t i = 0; i < trial.channels.size() && i < original.channels.size(); ++i)
        {
            if (!filtered.channels[i].active)
                continue;
            trial.channels[i].active = true;
            const auto result = graph->commit(describeRack(trial));
            if (result.ok())
            {
                committed = true;
                continue;
            }
            trial.channels[i].active = false;
            const auto info = commitErrorInfo(result);
            const ChannelId id = trial.channels[i].id;
            rejected[id.value] = Rejected{original.channels[i], info.message};
            // WS-257: el aviso nombra el canal sin ids ni detalle técnico; el motivo va sólo al informe.
            notice(NoticeLevel::Error, "audio.channelRejected",
                   engine_texts::audioChannelRejected(ownNameOf(sessionForNotices, id),
                                                      channelNameOf(sessionForNotices, id)),
                   {}, id); // WS-334: sin nombre propio, «Canal N» y sin `args`
            Notice detail{NoticeLevel::Error, "audio.channelRejectedDetail",
                          toString(id) + " (" + channelNameOf(sessionForNotices, id) + ") no suena: " + info.message +
                              "."};
            detail.channelId = id;
            pendingLog.push_back(std::move(detail));
        }
        if (!committed)
            (void)graph->commit(describeRack(trial)); // todos inactivos: el grafo vacío siempre compila
    }

    Reconciled reconcile(SessionModel& s, Mode mode, int budget)
    {
        Reconciled out;
        syncControls(s, soloedNow, true); // canales, envíos y plugins nuevos nacen con su nivel
        out.modelChanged = updateMissing(s);
        const ActiveSet active = resolveActiveSet(s, options.limits);
        const std::unordered_set<std::uint32_t> activePlugins = [&]
        {
            std::unordered_set<std::uint32_t> ids;
            for (const auto id : active.activePlugins)
                ids.insert(id.value);
            return ids;
        }();

        RackLayout original;
        for (const auto& channel : s.channels)
        {
            ChannelStrip strip = toStripDescription(channel, s);
            strip.active = containsId<ChannelId>(active.activeChannels, channel.id);
            if (strip.active)
                if (const auto it = rejected.find(channel.id.value); it != rejected.end())
                {
                    if (it->second.strip == strip)
                        strip.active = false; // sigue igual que cuando no compiló
                    else
                        rejected.erase(it); // cambió: se vuelve a intentar
                }
            original.channels.push_back(std::move(strip));
        }

        std::map<std::uint32_t, ProcessSetup> needed;
        const ProcessSetup base = baseSetup(s);
        for (const auto& strip : original.channels)
        {
            if (!strip.active)
                continue;
            const int width = widthOf(strip);
            if (width < 1 || width > 2)
                continue; // el commit rechazará el canal (InvalidNode)
            for (const PluginId plugin : strip.chain)
            {
                if (activePlugins.count(plugin.value) == 0)
                    continue;
                const PluginModel* model = findPlugin(s, plugin);
                if (model == nullptr || instances[plugin.value].status == InstanceStatus::NotInCatalog)
                    continue; // faltante (updateMissing): en seco, no consume cupo ni hace fallar el comando
                ProcessSetup setup = base;
                setup.numChannels = width;
                setup.sidechainChannels = declaredSidechain(*model);
                needed.emplace(plugin.value, setup);
            }
        }

        std::vector<std::uint32_t> fresh;
        std::vector<std::uint32_t> replace;
        const auto rollback = [&]
        {
            for (const auto id : fresh)
                retire(id);
        };
        for (const auto& [id, setup] : needed)
        {
            Instance& entry = instances[id];
            const PluginModel& model = *findPlugin(s, PluginId{id});
            const bool sameRef = entry.format == model.ref.format && entry.uid == model.ref.uid;
            switch (entry.status)
            {
            case InstanceStatus::Ready:
                if (!sameRef || !sameSetup(entry.setup, setup))
                    replace.push_back(id);
                continue;
            case InstanceStatus::Pending:
                if (sameRef)
                    continue;
                break;
            case InstanceStatus::LoadFailed:
            case InstanceStatus::LayoutUnsupported:
            case InstanceStatus::FormatUnavailable:
                if (sameRef && sameSetup(entry.setup, setup))
                    continue; // ya falló así: no se reintenta en cada comando
                break;
            case InstanceStatus::None:
            case InstanceStatus::NotInCatalog:
                break;
            }
            if (budget == 0)
            {
                out.morePending = true;
                continue;
            }
            if (budget > 0)
                --budget;
            const auto status = instantiate(s, id, setup);
            if (status == InstanceStatus::Ready)
            {
                fresh.push_back(id);
                pushBypass(s, id);
                out.modelChanged = true;
            }
            else if (status != InstanceStatus::Pending)
            {
                if (mode == Mode::Strict)
                {
                    out.error = loadError(id, instances[id]);
                    rollback();
                    // WS-161: la sesión candidata se descarta y el id (plN) se reutilizará en el siguiente intento:
                    // el fallo no debe quedar anotado, o un reintento igual se aceptaría en silencio («ya falló así»).
                    instances.erase(id);
                    return out;
                }
                noticeLoadFailed(id, instances[id]);
            }
        }

        // WS-252 (parte a): con escucha disponible y algún solo, el bus de escucha y sus tomas van en cada commit de
        // esta reconciliación (al final del layout: la PA no cambia, R1-R3). Las tomas nuevas nacen calladas.
        updateListenTargets(s, soloedNow, options.clock()); // a2: cierres con rampa, candado, tomas retiradas
        const ListenKey listenKey = listenKeyFor(s);
        prepareListenTaps(listenKey);

        // Sustituciones (otro ancho o plugin.replace): commit sin el plugin, retiro e instancia nueva (anexo G).
        if (!replace.empty())
        {
            RackLayout phaseA = original;
            const std::unordered_set<std::uint32_t> excluded(replace.begin(), replace.end());
            filterReady(phaseA, needed, excluded);
            (void)addListen(phaseA, listenKey); // WS-252
            const auto result = graph->commit(describeRack(phaseA));
            if (!result.ok() && mode == Mode::Strict)
            {
                out.error = commitErrorInfo(result);
                rollback();
                return out;
            }
            if (result.ok())
                for (const auto id : replace)
                {
                    PluginModel* model = findPlugin(s, PluginId{id});
                    const Instance& entry = instances[id];
                    const bool sameRef = entry.format == model->ref.format && entry.uid == model->ref.uid;
                    if (sameRef)
                        if (PluginInstance* old = graph->findPlugin(PluginId{id}))
                        {
                            std::optional<PluginState> state;
                            // WS-264 (a): como captureStates (WS-101), una excepción es «no entregó su estado»
                            (void)pluginThrew([&] { state = old->getState(); });
                            if (state)
                                model->state = std::move(*state); // mismo plugin con otro ancho: conserva su estado
                        }
                    retire(id);
                    needsReconcileAfterFailure = true; // si lo siguiente falla, el modelo aún lo nombra
                    const auto status = instantiate(s, id, needed.at(id));
                    if (status == InstanceStatus::Ready)
                    {
                        fresh.push_back(id);
                        pushBypass(s, id);
                        out.modelChanged = true;
                    }
                    // WS-271 (R5, D3): la nueva no se dejó crear o preparar. El aviso de la reconciliación tolerante,
                    // en los dos modos; el `result` no cambia (la vieja ya se retiró) y la reconciliación siguiente no
                    // lo repite («ya falló así»). NotInCatalog ya lo avisó updateMissing (`plugin.notInCatalog`).
                    else if (status != InstanceStatus::Pending && status != InstanceStatus::NotInCatalog)
                        noticeLoadFailed(id, instances[id]);
                }
        }

        RackLayout filtered = original;
        filterReady(filtered, needed, {});
        (void)addListen(filtered, listenKey); // WS-252
        const GraphDescription description = describeRack(filtered);
        if (description != graph->description() || !fresh.empty())
        {
            const auto result = graph->commit(description);
            if (!result.ok())
            {
                if (mode == Mode::Strict)
                {
                    out.error = commitErrorInfo(result);
                    rollback();
                    return out;
                }
                tolerantCommit(s, filtered, original);
            }
        }
        needsReconcileAfterFailure = false;
        afterListenCommit(listenKey); // WS-252: las tomas nuevas se abren con la rampa de host (10 ms)

        // Lo que ya no toca (quitado, inactivo, de un canal rechazado) sale del grafo.
        for (auto& [id, entry] : instances)
            if (entry.status == InstanceStatus::Ready && needed.count(id) == 0)
                retire(id);
        std::erase_if(instances, [&](const auto& item) { return findPlugin(s, PluginId{item.first}) == nullptr; });
        stateDirty = true;
        return out;
    }

    // --- WS-252 (parte a): bus de escucha
    // -----------------------------------------------------------------------------

    /// Dispositivo con el que se juzga la escucha. El abierto; durante una sonda (el abierto sigue sonando) o una
    /// reapertura del MISMO dispositivo de salida, ese mismo: la disponibilidad no cambia mientras dura (a2, punto 3).
    /// Al cambiar de dispositivo de salida, sin dispositivo o tras un fallo: ninguno (NoDevice).
    [[nodiscard]] const AudioDeviceSetup* listenDevice() const noexcept
    {
        if (!deviceDescription)
            return nullptr;
        switch (devicePhase)
        {
        case DevicePhase::Open:
        case DevicePhase::Probing:
            return &openedSetup;
        case DevicePhase::Opening:
            return sameOutputDevice(opening, openedSetup) ? &openedSetup : nullptr;
        case DevicePhase::Closed:
        case DevicePhase::Failed:
            break;
        }
        return nullptr;
    }

    /// Disponibilidad de unas salidas de escucha con esta sesión (la vigente o una candidata) y el dispositivo.
    [[nodiscard]] ListenStatus availabilityOf(const ListenConfig& config, const SessionModel& s) const
    {
        if (!config.designated())
            return {};
        const AudioDeviceSetup* device = listenDevice();
        const std::vector<int> opened =
            device != nullptr ? openedChannels(device->outputChannels, deviceDescription->outputNames.size())
                              : std::vector<int>{};
        return listenAvailability(config, s, device != nullptr, opened);
    }

    /// Disponibilidad de la escucha designada.
    [[nodiscard]] ListenStatus evaluateListen(const SessionModel& s) const
    {
        return availabilityOf(listen, s);
    }

    /// Destino de los solos con esta disponibilidad.
    [[nodiscard]] SoloDestination destinationOf(const ListenStatus& status) const
    {
        SoloDestination destination;
        const AudioDeviceSetup* device = listenDevice();
        if (status.state != ListenState::Ok || device == nullptr)
            return destination;
        destination.listen = true;
        destination.outputs = listen.outputs;
        destination.backend = device->backend;
        destination.outputDevice = device->outputDevice;
        return destination;
    }

    /// Candado de solos (T6): desde ahora ningún solo calla canales en la PA ni tiene toma, hasta que EngineImpl vacíe
    /// su lista. Se avisa en el AudioPumpResult de este pump() o del siguiente (`soloCleared`) y se suelta al
    /// entregarlo: el contrato es que quien llama a pump() vacía sus solos al recibirlo (EngineImpl::pumpAudio lo hace
    /// en el acto).
    /// WS-257: `cause` = "listenOutputsChanged" (designar, cambiar o quitar las salidas de escucha) o "deviceChanged"
    /// (el destino cambió sin tocar las salidas). Si ya hay una causa sin entregar, se conserva la primera.
    void latchSolos(const char* cause)
    {
        soloLatch = true;
        if (!pendingSoloCleared)
            pendingSoloCleared = cause;
        stateDirty = true;
    }

    struct SoloRoute
    {
        std::span<const ChannelId> inPlace; ///< solos que callan canales en la PA
        bool listen = false;                ///< los solos suenan por la escucha
    };

    /// Por dónde suenan los solos con esta sesión. Si el destino cambió y hay algún solo puesto, candado: nada suena en
    /// el destino nuevo (CA-a5). Sin escucha designada el destino es siempre la PA y `inPlace` es `soloed`: lo de
    /// siempre, bit a bit (CA-a3).
    SoloRoute soloRoute(const SessionModel& s, std::span<const ChannelId> soloed)
    {
        const ListenStatus status = evaluateListen(s);
        const SoloDestination destination = destinationOf(status);
        // WS-257: cada evaluación consume la marca de «salidas de escucha editadas» (AudioHost::setListen).
        const bool outputsEdited = std::exchange(listenOutputsEdited, false);
        // WS-257 (ronda 2): ¿cambió el dispositivo de salida con el que se juzga la escucha (otro, perdido, fallido…)?
        std::string deviceKey;
        if (const AudioDeviceSetup* device = listenDevice())
            deviceKey = device->backend + "|" + device->outputDevice;
        const bool deviceChanged = std::exchange(seenListenDevice, deviceKey) != deviceKey;
        if (!(destination == appliedRoute))
        {
            // Sin causa conocida (p. ej. una sesión cargada con la escucha solapada que deja de solaparse): genérica,
            // "".
            if (!soloed.empty())
                latchSolos(outputsEdited ? "listenOutputsChanged" : deviceChanged ? "deviceChanged" : "");
            appliedRoute = destination;
        }
        if (soloLatch)
            return {};
        if (destination.listen)
            return {{}, true};
        return {soloed, false};
    }

    /// Solos que callan canales en la PA (para los controles y el plan de recall).
    std::span<const ChannelId> inPlaceSolo(const SessionModel& s, std::span<const ChannelId> soloed)
    {
        return soloRoute(s, soloed).inPlace;
    }

    /// Máquina de las tomas (a2): qué canales deben tener toma y en qué estado. Sin recompilar: una toma abierta que
    /// deja de pedirse se calla con la rampa de host y queda «cerrándose» kListenTapClose; una que se cierra y vuelve a
    /// pedirse se reabre; las nuevas se describen en el commit siguiente, salvo que su bloque de control viejo aún
    /// exista
    /// (`retiredTaps`: así siempre arrancan desde 0) o que la escucha descrita tenga otras salidas que aún se cierran.
    /// Deja el resultado en `targetListen`.
    void updateListenTargets(const SessionModel& s, std::span<const ChannelId> soloed, Clock::time_point now)
    {
        const SoloRoute route = soloRoute(s, soloed);
        std::set<std::uint32_t> desired;
        if (route.listen)
            for (const auto id : soloed)
                if (std::any_of(s.channels.begin(), s.channels.end(),
                                [&](const ChannelModel& c) { return c.id == id; }))
                    desired.insert(id.value);
        for (auto it = closingTaps.begin(); it != closingTaps.end();)
        {
            if (desired.count(it->first) == 0)
            {
                ++it;
                continue;
            }
            graph->setSendControl({listenTapId(ChannelId{it->first}), 0.0f, false}); // se reabre con su rampa
            openTaps.insert(it->first);
            it = closingTaps.erase(it);
        }
        for (auto it = openTaps.begin(); it != openTaps.end();)
        {
            if (desired.count(*it) != 0)
            {
                ++it;
                continue;
            }
            graph->setSendControl({listenTapId(ChannelId{*it}), 0.0f, true}); // se cierra con su rampa
            closingTaps[*it] = now;
            it = openTaps.erase(it);
        }
        ListenKey target;
        target.taps.assign(openTaps.begin(), openTaps.end());
        for (const auto& [id, since] : closingTaps)
            if (now - since < kListenTapClose)
                target.taps.push_back(id);
        const bool busy = !target.taps.empty();
        const std::vector<int>& outputs = busy ? appliedListen.outputs : listen.outputs;
        bool added = false;
        for (const auto id : desired)
            if (openTaps.count(id) == 0 && closingTaps.count(id) == 0 && retiredTaps.count(id) == 0 &&
                (!busy || outputs == listen.outputs))
            {
                target.taps.push_back(id);
                added = true;
            }
        std::sort(target.taps.begin(), target.taps.end());
        target.taps.erase(std::unique(target.taps.begin(), target.taps.end()), target.taps.end());
        if (!target.taps.empty())
        {
            target.outputs = outputs;
            // b (condición 1 de la QA): un bus que sólo se apaga (ninguna toma abierta ni nueva) conserva el punto con
            // el que se describió; si no, sus tomas pasarían del trim (AFL) al pre (PFL) mientras se cierran.
            target.point = listenDraining() && !added ? appliedListen.point : listen.point;
        }
        targetListen = std::move(target);
        pushListenLevel(); // b: si se reabrió una toma, el nivel que esperaba
    }

    /// Lo que se describe de la escucha con esta sesión: `targetListen` si sus salidas siguen valiendo con ESTA sesión
    /// y este dispositivo (CA-a4: nunca se compila una escucha solapada con la salida de un canal; si deja de valer,
    /// sale en este mismo commit) y sólo con canales que existen en ella.
    [[nodiscard]] ListenKey listenKeyFor(const SessionModel& s) const
    {
        ListenKey key = targetListen;
        if (key.empty())
            return {};
        ListenConfig described = listen;
        described.outputs = key.outputs;
        described.point = key.point;
        if (availabilityOf(described, s).state != ListenState::Ok)
            return {};
        std::erase_if(key.taps,
                      [&](std::uint32_t id)
                      {
                          return std::none_of(s.channels.begin(), s.channels.end(),
                                              [&](const ChannelModel& c) { return c.id.value == id; });
                      });
        if (key.taps.empty())
            return {};
        return key;
    }

    /// Añade al layout el bus de escucha y las tomas de `key` (nada si está vacía). Devuelve los canales con toma.
    std::vector<ChannelId> addListen(RackLayout& rack, const ListenKey& key) const
    {
        if (key.empty())
            return {};
        std::vector<ChannelId> taps;
        for (const auto id : key.taps)
            taps.push_back(ChannelId{id});
        ListenConfig config = listen;
        config.outputs = key.outputs;
        config.point = key.point;
        return addListenToLayout(rack, config, taps);
    }

    /// Tomas que describe el grafo publicado (ChannelId::value).
    [[nodiscard]] std::set<std::uint32_t> describedTaps() const
    {
        std::set<std::uint32_t> taps;
        for (const NodeDesc& node : graph->description().nodes)
            if (nodeSpace(node.id) == NodeSpace::Listen)
                taps.insert(nodeNumber(node.id));
        return taps;
    }

    /// Antes del commit: las tomas nuevas nacen calladas (la vista se guarda aunque el nodo aún no exista), así que la
    /// primera muestra que entra en la escucha es 0. T5.
    void prepareListenTaps(const ListenKey& key)
    {
        for (const auto id : key.taps)
            if (openTaps.count(id) == 0 && closingTaps.count(id) == 0)
                graph->setSendControl({listenTapId(ChannelId{id}), 0.0f, true});
    }

    /// Después del commit (o de no necesitarlo): las tomas que el grafo describe por primera vez se abren con la rampa
    /// de host (10 ms desde su primer bloque vivo: el commit ya creó su bloque de control callado); las que el grafo ya
    /// no describe pasan a `retiredTaps` hasta que se destruya su bloque (si se quitaron abiertas, sin su rampa de
    /// cierre, se callan: el grafo viejo, mientras se funde, baja con ellas).
    void afterListenCommit(const ListenKey& key)
    {
        const std::set<std::uint32_t> described = describedTaps();
        const std::uint64_t generation = graph->committer().generation();
        for (const auto id : described)
            if (openTaps.count(id) == 0 && closingTaps.count(id) == 0)
            {
                graph->setSendControl({listenTapId(ChannelId{id}), 0.0f, false});
                openTaps.insert(id);
            }
        for (auto it = openTaps.begin(); it != openTaps.end();)
        {
            if (described.count(*it) != 0)
            {
                ++it;
                continue;
            }
            graph->setSendControl({listenTapId(ChannelId{*it}), 0.0f, true});
            retiredTaps[*it] = generation;
            it = openTaps.erase(it);
        }
        for (auto it = closingTaps.begin(); it != closingTaps.end();)
        {
            if (described.count(it->first) != 0)
            {
                ++it;
                continue;
            }
            retiredTaps[it->first] = generation;
            it = closingTaps.erase(it);
        }
        appliedListen = key;
        pushListenLevel(); // b: el bus que se apagaba ya no está (o vuelve a tener una toma abierta)
    }

    /// T4: el dispositivo de salida va a cambiar (dispatchOpen, con el callback ya parado). Los solos se quitan ANTES
    /// de que suene el nuevo, aunque tenga esas salidas: candado si hay solos, y la escucha y sus tomas fuera del grafo
    /// ya (con el callback parado el commit se adopta en el acto y las rampas quedan en 0: reabrirlas luego empieza en
    /// 0).
    void listenBeforeDeviceChange()
    {
        if (!listen.designated() || sameOutputDevice(opening, openedSetup))
            return;
        if (!soloedNow.empty())
            latchSolos("deviceChanged");
        appliedRoute = {}; // hasta que el nuevo abra, en ninguna escucha
        for (const auto id : openTaps)
            graph->setSendControl({listenTapId(ChannelId{id}), 0.0f, true});
        for (const auto& [id, since] : closingTaps)
            graph->setSendControl({listenTapId(ChannelId{id}), 0.0f, true});
        openTaps.clear();
        closingTaps.clear();
        targetListen = {};
        appliedListen = {};
        GraphDescription description = graph->description();
        std::erase_if(description.nodes, [](const NodeDesc& n) { return isListenNodeId(n.id); });
        std::erase_if(description.connections,
                      [](const Connection& c) { return isListenNodeId(c.from) || isListenNodeId(c.to); });
        if (description != graph->description())
            (void)graph->commit(description);
        pushListenLevel(); // b: sin bus descrito, el nivel designado (si esperaba)
    }

    /// WS-252 (b, condición 1 de la QA): ¿el bus de escucha descrito sólo se está apagando? Sí si no tiene ninguna toma
    /// abierta (sólo tomas que se cierran con su rampa) o si sus salidas ya no son las designadas (se quitó la escucha
    /// o cambió de salidas: el pump() siguiente cierra sus tomas). Mientras tanto el nivel y el punto del bus no se
    /// mueven: al quitar una escucha a −20 dB, el nivel de fábrica (−10 dB), o el pre (PFL) en lugar del trim (AFL),
    /// subirían los auriculares durante el cierre. Lo designado se aplica al terminar (el commit que quita el bus) o en
    /// cuanto vuelve a haber una toma abierta.
    [[nodiscard]] bool listenDraining() const noexcept
    {
        return !appliedListen.empty() && (openTaps.empty() || appliedListen.outputs != listen.outputs);
    }

    /// El nivel de la escucha es el trim del bus de escucha: un control (rampa de 10 ms) que el grafo guarda aunque el
    /// bus aún no esté descrito. No se mueve mientras el bus sólo se apaga (listenDraining); se llama otra vez al
    /// cambiar las tomas (updateListenTargets, afterListenCommit) para aplicar el que esperaba. Sólo main.
    void pushListenLevel()
    {
        if (listenDraining() || pushedListenLevelDb == listen.levelDb)
            return;
        graph->setChannelControl({kListenChannelId, listen.levelDb, false});
        pushedListenLevelDb = listen.levelDb;
    }

    /// Lo que se publica de la latencia no lleva la escucha (no es un canal ni una ruta de la PA).
    static void stripListen(LatencyReport& report)
    {
        std::erase_if(report.nodes, [](const NodeLatency& n) { return isListenNodeId(n.node); });
        std::erase_if(report.delays, [](const ConnectionDelay& d)
                      { return isListenNodeId(d.connection.from) || isListenNodeId(d.connection.to); });
        std::erase_if(report.channels, [](const PathLatency& p) { return p.channel == kListenChannelId; });
    }

    /// CA-a7: el medidor del nivel de escucha es el ChannelPost del trim del bus de escucha (owner kListenChannelId; el
    /// codec lo publica como `meters.listen`). Sin solos el bus no está descrito: con escucha designada se publica en
    /// silencio. La medida de etapa de su entrada no se publica (no es un canal).
    void composeListenMeter(std::vector<MeterReading>& readings) const
    {
        std::erase_if(readings, [](const MeterReading& r)
                      { return r.key.point == kMeterPointChannelInput && r.key.owner == kListenChannelId.value; });
        if (!listen.designated())
            return;
        const bool present =
            std::any_of(readings.begin(), readings.end(), [](const MeterReading& r)
                        { return r.key.point == MeterPoint::ChannelPost && r.key.owner == kListenChannelId.value; });
        if (present)
            return;
        const auto lanes = static_cast<std::uint16_t>(std::clamp<std::size_t>(listen.outputs.size(), 1, 2));
        for (std::uint16_t lane = 0; lane < lanes; ++lane)
            readings.push_back(
                MeterReading{MeterKey{MeterPoint::ChannelPost, kListenChannelId.value, lane}, 0.0f, 0.0f});
    }

    // --- Controles ---------------------------------------------------------------------------------------------------

    void syncControls(const SessionModel& s, std::span<const ChannelId> soloedIn, bool onlyNew)
    {
        // WS-252: con escucha disponible, el solo no calla nada en la PA (suena por la escucha).
        const std::span<const ChannelId> soloed = inPlaceSolo(s, soloedIn);
        const bool anySolo = !soloed.empty();
        // WS-164 (D4): el solo de un grupo incluye los canales que salen por él (outBus, en cadena).
        const std::vector<ChannelId> solo = effectiveSolo(s, soloed);
        std::unordered_set<std::uint32_t> seenChannels, seenPlugins, seenSends;
        for (const auto& channel : s.channels)
        {
            seenChannels.insert(channel.id.value);
            const bool soloMuted =
                anySolo && channel.kind == ChannelKind::Input && !containsId<ChannelId>(solo, channel.id);
            const ChannelControl control{channel.id, channel.gainDb, channel.mute || soloMuted};
            const auto it = pushedChannels.find(channel.id.value);
            if (it == pushedChannels.end() ||
                (!onlyNew && (it->second.gainDb != control.gainDb || it->second.mute != control.mute)))
            {
                graph->setChannelControl(control);
                pushedChannels[channel.id.value] = control;
            }
            // WS-211 (ADR-0017): ganancia de entrada. No la tocan el solo, el mute ni (P1) los snapshots: sólo el
            // modelo del canal. WS-215: ya no hay ganancia de salida de la cadena.
            const ChannelStageControl stage{channel.id, channel.inputGainDb};
            const auto pushedStage = pushedStages.find(channel.id.value);
            if (pushedStage == pushedStages.end() || (!onlyNew && pushedStage->second.inputGainDb != stage.inputGainDb))
            {
                graph->setChannelStageControl(stage);
                pushedStages[channel.id.value] = stage;
            }
            for (const auto& send : channel.sends)
            {
                seenSends.insert(send.id.value);
                // WS-164: un envío con toma intermedia post-fader sigue al canal; la caché guarda el valor EFECTIVO,
                // o mover el fader del canal no se propagaría al envío.
                const SendControl sendControl = effectiveSendControl(send, control);
                const auto s2 = pushedSends.find(send.id.value);
                if (s2 == pushedSends.end() ||
                    (!onlyNew && (s2->second.gainDb != sendControl.gainDb || s2->second.mute != sendControl.mute ||
                                  s2->second.followsChannel != sendControl.followsChannel)))
                {
                    graph->setSendControl(sendControl);
                    pushedSends[send.id.value] = sendControl;
                }
            }
        }
        for (const auto& plugin : s.plugins)
        {
            seenPlugins.insert(plugin.id.value);
            const auto it = pushedBypass.find(plugin.id.value);
            const bool bypass = effectiveBypass(plugin.id.value, plugin.bypass); // WS-220 (a)
            if (it == pushedBypass.end() || (!onlyNew && it->second != bypass))
            {
                graph->setPluginControl({plugin.id, bypass});
                pushedBypass[plugin.id.value] = bypass;
            }
        }
        if (onlyNew)
            return;
        std::erase_if(pushedChannels, [&](const auto& item) { return seenChannels.count(item.first) == 0; });
        std::erase_if(pushedStages, [&](const auto& item) { return seenChannels.count(item.first) == 0; }); // WS-211
        std::erase_if(pushedSends, [&](const auto& item) { return seenSends.count(item.first) == 0; });
        std::erase_if(pushedBypass, [&](const auto& item) { return seenPlugins.count(item.first) == 0; });
    }

    void applyParam(SessionModel& s, PluginId plugin, ParamId param, ChangeSource source)
    {
        PluginModel* model = findPlugin(s, plugin);
        PluginInstance* instance = graph->findPlugin(plugin);
        if (model == nullptr || instance == nullptr)
            return;
        ParamProjection* projection = findParam(*model, param);
        auto& parameters = instance->parameters();
        const auto index = parameters.find(param);
        if (projection == nullptr || !index)
            return;
        // WS-264 (a): si setValue lanza, no se aplica y la proyección relee el valor de la instancia (abajo): el modelo
        // vuelve al valor real, como cuando el plugin cuantiza.
        guardPlugin(plugin, model, kKeepsValue, [&] { parameters.setValue(*index, projection->value, source); }, [] {});
        // WS-271 (a3, H7) y WS-274 (D-2): con un plan de recall pendiente (audio parado o perdido), el plugin vuelve a
        // la cola del reenvío.
        requeueOverPendingPlan(plugin);
        const float actual = parameters.value(*index); // recortado y cuantizado por el modelo de la instancia
        projection->value = actual;
        projection->text = guardPlugin(
            plugin, model, kRawText, [&] { return parameters.valueToText(*index, actual); },
            [&] { return fallbackParamText(actual); });
    }

    /// WS-112: parámetros del snapshot que ya tienen su valor antes del recall (en la caché de la instancia, que
    /// refleja lo que el plugin tiene o tendrá en el siguiente bloque, y en la proyección del modelo), con el texto que
    /// tenían: el recall no los envía ni vuelve a pedir su texto al plugin. Vacío (todo se envía) si hay otro recall en
    /// vuelo: la caché aún no lo refleja y, si se sustituye o se aplica después, el resultado no sería el mismo.
    struct RecallBaseline
    {
        bool full = true;
        std::unordered_map<std::uint64_t, std::string> unchanged; ///< (plugin << 32 | parámetro) -> texto
    };

    static std::uint64_t paramKey(PluginId plugin, ParamId param) noexcept
    {
        return (static_cast<std::uint64_t>(plugin.value) << 32) | param.value;
    }

    RecallBaseline recallBaseline(SessionModel& s, SnapshotId id)
    {
        RecallBaseline baseline;
        if (recallInFlight())
            return baseline;
        baseline.full = false;
        const auto snapshot =
            std::find_if(s.snapshots.begin(), s.snapshots.end(), [&](const Snapshot& sn) { return sn.id == id; });
        if (snapshot == s.snapshots.end())
            return baseline;
        for (const auto& saved : snapshot->plugins)
        {
            PluginInstance* instance = graph->findPlugin(saved.plugin);
            PluginModel* model = findPlugin(s, saved.plugin);
            if (instance == nullptr || model == nullptr)
                continue;
            auto& parameters = instance->parameters();
            for (const auto& value : saved.params)
            {
                const auto index = parameters.find(value.id);
                const ParamProjection* projection = findParam(*model, value.id);
                if (!index || projection == nullptr)
                    continue;
                // Igualdad exacta: ante la duda (NaN, cuantización, una edición a medias) se envía, como antes.
                if (parameters.value(*index) == std::clamp(value.value, 0.0f, 1.0f) && projection->value == value.value)
                    baseline.unchanged.emplace(paramKey(saved.plugin, value.id), projection->text);
            }
        }
        return baseline;
    }

    /// RecallPlan de un snapshot: parámetros resueltos a ParamIndex, canales (mute efectivo con solo), bypass y niveles
    /// de envío, en un único bloque. `onlyPlugin` = reenvío a un plugin que se reinició (sólo sus parámetros, todos).
    /// WS-112: con `baseline`, los parámetros que ya tienen su valor no se envían (recall por diferencias).
    void recallSnapshot(SessionModel& s, SnapshotId id, std::span<const ChannelId> soloedIn,
                        std::optional<PluginId> onlyPlugin = std::nullopt, RecallBaseline* baseline = nullptr)
    {
        // WS-252: con escucha disponible, el plan de recall no calla canales por solo (como syncControls()).
        const std::span<const ChannelId> soloed = inPlaceSolo(s, soloedIn);
        const auto snapshot =
            std::find_if(s.snapshots.begin(), s.snapshots.end(), [&](const Snapshot& sn) { return sn.id == id; });
        if (snapshot == s.snapshots.end())
            return;
        auto plan = std::make_unique<RecallPlan>();
        const bool anySolo = !soloed.empty();
        std::size_t sent = 0;    // WS-112
        std::size_t skipped = 0; // WS-112
        if (!onlyPlugin)
        {
            const std::vector<ChannelId> solo = effectiveSolo(s, soloed);       // WS-164 (D4)
            std::unordered_map<std::uint32_t, ChannelControl> recalledChannels; // WS-164: canal -> control efectivo
            for (const auto& saved : snapshot->channels)
            {
                const auto channel = std::find_if(s.channels.begin(), s.channels.end(),
                                                  [&](const ChannelModel& c) { return c.id == saved.channel; });
                if (channel == s.channels.end())
                    continue;
                const bool soloMuted =
                    anySolo && channel->kind == ChannelKind::Input && !containsId<ChannelId>(solo, channel->id);
                const ChannelControl control{saved.channel, saved.gainDb, saved.mute || soloMuted};
                plan->channels.push_back(control);
                pushedChannels[saved.channel.value] = control;
                recalledChannels[saved.channel.value] = control;
            }
            // WS-164 (R4): un envío con toma intermedia que sigue al fader recibe en el MISMO plan (un solo bloque) la
            // ganancia combinada con el canal: la del canal guardada en el snapshot si la tiene, si no la actual.
            const auto channelControlOf = [&](const ChannelModel& channel)
            {
                if (const auto it = recalledChannels.find(channel.id.value); it != recalledChannels.end())
                    return it->second;
                const bool soloMuted =
                    anySolo && channel.kind == ChannelKind::Input && !containsId<ChannelId>(solo, channel.id);
                return ChannelControl{channel.id, channel.gainDb, channel.mute || soloMuted};
            };
            std::unordered_map<std::uint32_t, std::pair<const ChannelModel*, const SendModel*>> sendIndex;
            for (const auto& channel : s.channels)
                for (const auto& send : channel.sends)
                    sendIndex.emplace(send.id.value, std::pair{&channel, &send});
            std::unordered_set<std::uint32_t> recalledSends;
            for (const auto& saved : snapshot->sends)
            {
                SendControl control{saved.node, saved.gainDb, saved.mute};
                if (const auto it = sendIndex.find(saved.node.value); it != sendIndex.end())
                {
                    SendModel recalled = *it->second.second;
                    recalled.gainDb = saved.gainDb;
                    recalled.mute = saved.mute;
                    control = effectiveSendControl(recalled, channelControlOf(*it->second.first));
                }
                plan->sends.push_back(control);
                pushedSends[saved.node.value] = control;
                recalledSends.insert(saved.node.value);
            }
            for (const auto& channel : s.channels)
            {
                if (recalledChannels.count(channel.id.value) == 0)
                    continue;
                for (const auto& send : channel.sends)
                    if (followsChannelFader(send) && recalledSends.count(send.id.value) == 0)
                    {
                        const SendControl control = effectiveSendControl(send, channelControlOf(channel));
                        plan->sends.push_back(control);
                        pushedSends[send.id.value] = control;
                    }
            }
        }
        for (const auto& saved : snapshot->plugins)
        {
            if (onlyPlugin && saved.plugin != *onlyPlugin)
                continue;
            if (!onlyPlugin)
            {
                const bool bypass = effectiveBypass(saved.plugin.value, saved.bypass); // WS-220 (a)
                plan->plugins.push_back({saved.plugin, bypass});
                pushedBypass[saved.plugin.value] = bypass;
            }
            PluginInstance* instance = graph->findPlugin(saved.plugin);
            PluginModel* model = findPlugin(s, saved.plugin);
            if (instance == nullptr || model == nullptr)
                continue;
            auto& parameters = instance->parameters();
            RecallPluginParams params{saved.plugin, {}};
            for (const auto& value : saved.params)
                if (const auto index = parameters.find(value.id))
                {
                    if (baseline != nullptr && !onlyPlugin && !baseline->full)
                        if (const auto same = baseline->unchanged.find(paramKey(saved.plugin, value.id));
                            same != baseline->unchanged.end())
                        {
                            if (ParamProjection* projection = findParam(*model, value.id))
                                projection->text = std::move(same->second); // el editor de sesión lo reescribió
                            ++skipped;
                            continue;
                        }
                    params.events.push_back(ParamEvent{*index, std::clamp(value.value, 0.0f, 1.0f), 0});
                    // WS-264 (a): el evento ya está en el plan; si el texto lanza, el recall sigue entero
                    if (ParamProjection* projection = findParam(*model, value.id))
                        projection->text = guardPlugin(
                            saved.plugin, model, kRecallWhole,
                            [&] { return parameters.valueToText(*index, projection->value); },
                            [&] { return fallbackParamText(projection->value); });
                }
            sent += params.events.size();
            if (!params.events.empty())
                plan->params.push_back(std::move(params));
        }
        submitRecall(s, std::move(plan)); // WS-264 (a, H1)
        if (!onlyPlugin)
        {
            lastRecalled = id;
            ++recallStats.recalls; // WS-112
            if (baseline == nullptr || baseline->full)
                ++recallStats.fullRecalls;
            recallStats.paramsSent += sent;
            recallStats.paramsSkipped += skipped;
            recallStats.lastSent = sent;
            recallStats.lastSkipped = skipped;
        }
    }

    /// WS-264 (a, capa 2): una orden de control (recall incluido) lanzó a medias, con el modelo ya editado (el editor
    /// de sesión aplica la orden entera antes de llamar al plugin) y quizá con las cachés `pushed*` adelantadas a un
    /// audio que no recibió nada (recallSnapshot las actualiza antes del submitRecall). Manda el modelo: se vacían las
    /// cachés y se reenvían todos los controles (palabras atómicas del grafo, sin cola que desbordar) y un RecallPlan
    /// sólo con los parámetros del modelo que la instancia no tiene, sin pedir textos al plugin. `recalled` = el
    /// snapshot que el editor de sesión ya aplicó (el reenvío a un plugin reiniciado, WS-014, usará ése). Si esto
    /// también lanza, el pump siguiente reconcilia grafo, instancias y controles (no reenvía parámetros) y se anota en
    /// el informe. Quien llama relanza la excepción original.
    /// @thread main
    void repairAfterException(SessionModel& s, std::span<const ChannelId> soloed, std::optional<SnapshotId> recalled)
    {
        stateDirty = true;
        if (recalled) // ronda 2 (hallazgo 3 de QA): lo primero; asignar un id no lanza
            lastRecalled = *recalled;
        try
        {
            pushedChannels.clear();
            pushedStages.clear();
            pushedSends.clear();
            pushedBypass.clear();
            syncControls(s, soloed, false);
            auto plan = std::make_unique<RecallPlan>();
            for (const auto& [id, entry] : instances)
            {
                if (entry.status != InstanceStatus::Ready)
                    continue;
                PluginInstance* instance = graph->findPlugin(PluginId{id});
                const PluginModel* model = findPlugin(s, PluginId{id});
                if (instance == nullptr || model == nullptr)
                    continue;
                auto& parameters = instance->parameters();
                RecallPluginParams params{PluginId{id}, {}};
                for (const auto& param : model->params)
                    if (const auto index = parameters.find(param.id))
                    {
                        const float modelValue = std::clamp(param.value, 0.0f, 1.0f);
                        if (parameters.value(*index) != modelValue)
                            params.events.push_back(ParamEvent{*index, modelValue, 0});
                    }
                if (!params.events.empty())
                    plan->params.push_back(std::move(params));
            }
            if (!plan->params.empty())
                submitRecall(s, std::move(plan)); // WS-264 (a, H1)
        }
        catch (const std::exception& error)
        {
            repairFailed(error.what());
        }
        catch (...)
        {
            repairFailed("excepción desconocida");
        }
    }

    /// WS-271 (a3, H7) y WS-274 (D-2): con un plan de recall entregado al grafo y aún sin tomar por el audio, lo que se
    /// cambie ahora en `plugin` (otro recall con el grafo suelto, `param.set`, MIDI u OSC, el propio plugin) se aplica
    /// en el acto, en main, y ese plan, más antiguo, se le aplicaría encima al volver el audio: releaseRender() no lo
    /// descarta y sus parámetros no llevan secuencia (los controles del host sí: ControlWord::applyIfNewer). Vale con
    /// el grafo suelto (otra apertura, la recuperación de WS-271 a2) y, desde WS-274, también preparado: durante una
    /// pérdida que el motor reintenta solo el grafo sigue `rendering()` sin callback y el plan espera lo que dure; con
    /// el audio en marcha la ventana es de un bloque. Por eso basta el contador del grafo. El plugin entra en la cola
    /// del reenvío de WS-268. Desde WS-275, con el grafo preparado flushResendParams() no espera: en ese mismo pump
    /// sustituye el plan pendiente por la diferencia entre el modelo y la instancia (modo b), así que el primer bloque
    /// que vuelva ya lleva lo bueno; con el grafo suelto espera a que no haya plan pendiente (modo c), descarta el eco
    /// del plan viejo y reenvía la diferencia. Sin bucle: la cola se vacía al entregar, el plan nuevo no reencola nada
    /// (planInFlight se vacía antes) y sus ecos no reencolan (flushParamUpdates). @thread main
    void requeueOverPendingPlan(PluginId plugin)
    {
        if (graph->recallInFlight())
            resendParams.insert(plugin.value);
    }

    /// WS-264 (a, ronda 2, H1): AudioGraph::submitRecall. Con el grafo suelto (sin dispositivo, reabriéndose o tras la
    /// recuperación de WS-271 a2) el plan se aplica en main y cada setValue es código del plugin: el grafo captura cada
    /// evento y aquí se convierte el primer fallo de cada plugin en el aviso `plugin.exception` (`setValue`). Ese
    /// plugin conserva el valor que no aceptó y el modelo relee los de la instancia (vuelve al valor real, como
    /// applyParam). Durante una pérdida que el motor reintenta solo, el grafo sigue preparado sin callback: el plan
    /// queda pendiente hasta que vuelve el audio y no se aplica aquí (WS-271 a3, ronda 2). @thread main
    void submitRecall(SessionModel& s, std::unique_ptr<RecallPlan> plan)
    {
        // WS-274 (D-3), en este orden. 1) Este plan puede sustituir al último entregado que el audio aún no tomó (el
        // grafo descarta los parámetros del sustituido, AudioGraph.h) o, con el grafo suelto, aplicarse antes que él:
        // los plugins de aquél (`planInFlight`, de cualquier origen: recall, WS-014, reparación de WS-264, reenvío de
        // WS-268) vuelven a la cola. flushResendParams() recalcula la diferencia cuando el grafo ya no tenga ningún
        // plan pendiente; si ya se había aplicado, sale vacía (en el peor caso, un reenvío de más). Antes de entregar:
        // después el contador del grafo contaría este plan. WS-271 (R2, a2) lo hacía sólo con el reenvío.
        if (!planInFlight.empty() && graph->recallInFlight())
        {
            resendParams.insert(planInFlight.begin(), planInFlight.end());
            planInFlight.clear();
        }
        // 2) WS-271 (a3): con el grafo suelto este plan se aplica ya, en main, y uno pendiente (más viejo) iría encima.
        // 4) Con el grafo preparado, sus plugins quedan en vuelo hasta que el audio lo tome (se anotan antes de
        // entregarlo: el plan pasa al grafo).
        const bool prepared = graph->rendering();
        std::set<std::uint32_t> delivered;
        if (plan != nullptr)
            for (const auto& params : plan->params)
            {
                if (!prepared)
                    requeueOverPendingPlan(params.plugin);
                delivered.insert(params.plugin.value);
            }
        // 3) Se entrega.
        graph->submitRecall(std::move(plan));
        if (prepared)
            planInFlight = std::move(delivered);
        for (const auto& failure : graph->takeStoppedRecallFailures())
        {
            PluginModel* model = findPlugin(s, failure.plugin);
            notePluginException(failure.plugin, model, failure.error, kStoppedRecall);
            PluginInstance* instance = graph->findPlugin(failure.plugin);
            if (model == nullptr || instance == nullptr)
                continue;
            auto& parameters = instance->parameters();
            for (auto& projection : model->params)
                if (const auto index = parameters.find(projection.id))
                    if (const float actual = parameters.value(*index); actual != projection.value)
                    {
                        projection.value = actual;
                        projection.text = guardPlugin(
                            failure.plugin, model, kRawText, [&] { return parameters.valueToText(*index, actual); },
                            [&] { return fallbackParamText(actual); });
                    }
        }
    }

    /// WS-264 (a, ronda 2): replaceSession() lanzó a medias. Se retira todo lo que tenga el grafo (también una
    /// instancia de la sesión anterior con el mismo id, que reconcile() conservaría) y el pump siguiente reconcilia el
    /// grafo entero con la sesión nueva y reenvía todos los controles. Lo que vuelva a lanzar aquí se ignora:
    /// needsReconcile ya está puesto. @thread main
    void dropAllAfterException()
    {
        needsReconcile = true;
        stateDirty = true;
        loading = false;
        pushedChannels.clear();
        pushedStages.clear();
        pushedSends.clear();
        pushedBypass.clear();
        try
        {
            (void)graph->commit(GraphDescription{});
        }
        catch (...)
        {
        }
        // WS-264 (b, observación 2 de la QA de la ronda 2): cada retiro por separado. Si retire() lanza, la instancia
        // puede seguir en el grafo: su entrada NO se olvida (el registro no puede perder una instancia que el grafo
        // conserva; si no, el reconcile siguiente chocaría con «el grafo ya tenía una instancia de plN»). Se le borra
        // el uid para que el reconcile siguiente la sustituya siempre (nunca conserva una instancia de la sesión
        // anterior, H5) y vuelva a intentar retirarla.
        for (auto& [id, entry] : instances)
            if (entry.status == InstanceStatus::Ready)
            {
                try
                {
                    retire(id);
                }
                catch (...)
                {
                }
                if (graph->findPlugin(PluginId{id}) != nullptr)
                    entry.uid.clear();
            }
        std::erase_if(instances, [&](const auto& item) { return graph->findPlugin(PluginId{item.first}) == nullptr; });
        try // como el cuerpo de replaceSession(): las tomas de escucha de la sesión anterior se callan y se olvidan
        {
            for (const auto id : openTaps)
            {
                graph->setSendControl({listenTapId(ChannelId{id}), 0.0f, true});
                retiredTaps[id] = graph->committer().generation();
            }
            for (const auto& [id, since] : closingTaps)
                retiredTaps[id] = graph->committer().generation();
        }
        catch (...)
        {
        }
        openTaps.clear();
        closingTaps.clear();
        targetListen = {};
        appliedListen = {};
        rejected.clear();
        lastRecalled.reset();
    }

    // --- WS-268: un plugin que no se puede preparar al abrir el dispositivo ---------------------------------------
    /// Los fallos y las recuperaciones de AudioGraphImpl::prepareToRender(). Fallo: `plugin.loadFailed` (error) con el
    /// texto de un fallo de carga («No se pudo cargar Valhalla Room: no acepta 2 canales a 96000 Hz. Suena en seco.»,
    /// con «(excepción del plugin: …)» antes del punto si lanzó; WS-257: el nombre, sin `plN`), salvo que ya se diera
    /// ese mismo texto, y el estado `loadFailed`. Recuperación: vuelve a `ready` (sin aviso: no existe uno de «se
    /// recuperó») y se le reenvían los parámetros del modelo, porque los recalls que llegaron mientras tanto no le
    /// llegaron (el grafo no tenía paso para él).
    /// WS-271 (punto 5). Sólo en main y sin candado (ver `resendParams`): pump() la llama justo después de
    /// pumpDevice(); lo que deja el reintento de JuceAudioEngine (su temporizador, también en main) se recoge en la
    /// vuelta siguiente. El `continue` por `status != Ready` no pierde fallos: el grafo sólo anota cambios de los
    /// plugins que conserva adoptados; adoptNew() marca la entrada `Ready` justo después de adoptPlugin() y retire()
    /// deja de hacerlo justo después de retirePlugin(), que descarta lo pendiente de ese id. Una entrada en otro estado
    /// es de una instancia que el host ya soltó; la que la sustituye se prepara en adoptNew() con su propio aviso
    /// (`plugin.loadFailed` de la reconciliación; al volver a crearla, WS-271 R5). @thread main
    void notePrepareChanges(SessionModel& s)
    {
        // WS-271 (R2), WS-274 (D-1): sin recalls en vuelo en el grafo, el último plan entregado ya se aplicó (si otro
        // lo sustituyó, sus plugins ya volvieron a la cola en submitRecall()). Se mira el contador del grafo y no
        // recallInFlight(): con el audio parado éste da false aunque el plan siga pendiente de tomar.
        if (!graph->recallInFlight())
            planInFlight.clear();
        for (auto& change : graph->takePrepareChanges())
        {
            const auto it = instances.find(change.plugin.value);
            if (it == instances.end() || it->second.status != InstanceStatus::Ready)
                continue;
            Instance& entry = it->second;
            if (!change.prepared)
            {
                const PluginModel* model = findPlugin(s, change.plugin);
                const std::string name = model != nullptr ? nameOf(*model) : entry.name;
                // WS-334: sin modelo ni nombre guardado el texto dice «un plugin» y no hay `args`.
                const auto text =
                    engine_texts::pluginLoadFailed(name, model != nullptr ? rejectedCause(change.setup, change.error)
                                                                          : engine_texts::causeUnprepared());
                if (!entry.unprepared || entry.unpreparedText != text.message)
                    notice(NoticeLevel::Error, "plugin.loadFailed", text, change.plugin);
                entry.unprepared = true;
                entry.unpreparedText = text.message;
                resendParams.erase(change.plugin.value);
                planInFlight.erase(change.plugin.value); // WS-271 (R2): vuelve a fallar; se reenvía al recuperarse
                stateDirty = true;
            }
            else if (entry.unprepared)
            {
                entry.unprepared = false;
                entry.unpreparedText.clear();
                resendParams.insert(change.plugin.value);
                stateDirty = true;
            }
        }
        flushResendParams(s);
    }

    /// D5: los parámetros del modelo que la instancia recuperada no tiene, en un RecallPlan (la misma diferencia que la
    /// reparación de WS-264, sin pedir textos). Nunca espera a que se aplique: con un plugin que cuantiza la diferencia
    /// no llega a cero y eso sería un bucle. WS-271 (R2): si después otro recall lo sustituye, submitRecall() devuelve
    /// sus plugins a la cola (`planInFlight`). WS-275 (D-1), tres modos:
    /// - (a) sin plan pendiente en el grafo: la diferencia de `resendParams`, y se entrega si no sale vacía;
    /// - (b) con un plan pendiente y el grafo preparado (una pérdida que el motor reintenta solo, o el audio en marcha
    ///   con un plan aún sin tomar): se SUSTITUYE ese plan por la diferencia de `resendParams` y de sus plugins
    ///   (`planInFlight`), y se entrega aunque salga vacía, porque así le quita sus parámetros viejos (contrato de
    ///   AudioGraph::submitRecall). La caché no refleja el plan pendiente pero sí lo hecho en main, y el modelo tiene
    ///   lo último: el primer bloque que vuelva ya suena con lo que enseña el estado, aunque el reintento de
    ///   JuceAudioEngine no deje correr ningún pump durante su sonda (~1,75 s);
    /// - (c) con un plan pendiente y el grafo suelto: espera (WS-271 a2), porque submitRecall lo aplicaría en el acto
    ///   y no sustituiría al pendiente, que iría encima al arrancar. @thread main
    void flushResendParams(SessionModel& s)
    {
        if (resendParams.empty())
            return;
        const bool pending = graph->recallInFlight();
        if (pending && !graph->rendering())
            return; // (c)
        // WS-274 (D-5): antes de calcular la diferencia, con los ids aún en la cola, se leen las actualizaciones de
        // los plugins. Sin plan en vuelo la caché ya refleja todo plan entregado, y el eco del plan viejo (origen
        // Snapshot) ya está en su tabla: flushParamUpdates() lo descarta (D-4) y el modelo no toma nunca el valor
        // viejo, ni en una carrera con el mantenimiento ni como parpadeo. En el modo (b) recoge además lo que el
        // plugin cambió (que reencola).
        flushParamUpdates(s);
        std::set<std::uint32_t> ids = std::move(resendParams);
        resendParams.clear();
        if (pending) // (b)
        {
            ids.insert(planInFlight.begin(), planInFlight.end());
            // ANTES de entregar: si no, el paso 1 del envoltorio los devolvería a la cola y cada pump volvería a
            // sustituir el plan, sin fin. El paso 4 deja en planInFlight los plugins del plan nuevo.
            planInFlight.clear();
        }
        auto plan = std::make_unique<RecallPlan>();
        for (const auto id : ids)
        {
            PluginInstance* instance = graph->findPlugin(PluginId{id});
            const PluginModel* model = findPlugin(s, PluginId{id});
            if (instance == nullptr || model == nullptr)
                continue;
            auto& parameters = instance->parameters();
            RecallPluginParams params{PluginId{id}, {}};
            for (const auto& param : model->params)
                if (const auto index = parameters.find(param.id))
                {
                    const float modelValue = std::clamp(param.value, 0.0f, 1.0f);
                    if (parameters.value(*index) != modelValue)
                        params.events.push_back(ParamEvent{*index, modelValue, 0});
                }
            if (!params.events.empty())
                plan->params.push_back(std::move(params));
        }
        // (a) sin nada que reenviar. En el modo (b) el plan vacío se entrega igual: anula al pendiente.
        if (plan->params.empty() && !pending)
            return;
        submitRecall(s, std::move(plan)); // WS-274: el envoltorio anota `planInFlight` si el grafo está preparado
    }
    // --- fin WS-268 ----------------------------------------------------------------------------------------------

    /// La reparación de repairAfterException() también lanzó: el pump siguiente reconcilia grafo e instancias con la
    /// sesión y reenvía todos los controles (cachés vacías). @thread main
    void repairFailed(const std::string& what)
    {
        needsReconcile = true;
        pushedChannels.clear();
        pushedStages.clear();
        pushedSends.clear();
        pushedBypass.clear();
        pendingLog.push_back(Notice{NoticeLevel::Error, "internal",
                                    "No se pudo igualar el audio al modelo tras una excepción (" + what +
                                        "): se reconcilia en la vuelta siguiente"});
    }

    /// ¿Hay un recall entregado al audio que aún no se aplicó del todo? (submitRecall sustituye al pendiente.) WS-112:
    /// lo cuenta el grafo; antes se comparaban entregados con adoptados y un recall sustituido (nunca adoptado) lo
    /// dejaba en true para siempre, con lo que WS-014 ya no reenviaba.
    bool recallInFlight() const
    {
        return graph->rendering() && graph->recallInFlight();
    }

    void flushParamUpdates(SessionModel& s)
    {
        std::array<ParamUpdate, 64> buffer{};
        for (const auto& [id, entry] : instances)
        {
            if (entry.status != InstanceStatus::Ready)
                continue;
            PluginInstance* instance = graph->findPlugin(PluginId{id});
            PluginModel* model = findPlugin(s, PluginId{id});
            if (instance == nullptr || model == nullptr)
                continue;
            auto& parameters = instance->parameters();
            bool fromPlugin = false;
            std::size_t count = 0;
            do
            {
                count = parameters.takeUpdates(buffer);
                for (std::size_t i = 0; i < count; ++i)
                {
                    const auto& update = buffer[i];
                    if (update.gestureActive) // WS-086 (b): ninguna miniatura durante un gesto
                        thumbnailSchedule.pluginGesture(PluginId{id}, options.clock());
                    if (update.index.value >= parameters.size())
                        continue;
                    // WS-274 (D-4): el eco de un recall (origen Snapshot) de un plugin que está en la cola del reenvío
                    // se lee y se descarta: es el valor de un plan que llegó tarde, y el modelo manda hasta el reenvío.
                    const bool recallEcho = update.source == ChangeSource::Snapshot;
                    if (recallEcho && resendParams.count(id) != 0)
                        continue;
                    ParamProjection* projection = findParam(*model, parameters.info(update.index).id);
                    if (projection == nullptr || std::fabs(projection->value - update.value) <= kParamEpsilon)
                        continue;
                    projection->value = update.value;
                    // WS-271 (a3, H7), WS-274 (D-4): un cambio que no es eco de un recall (el plugin, una orden) con un
                    // plan pendiente vuelve a la cola; un eco nunca, para que ningún eco encadene reenvíos.
                    if (!recallEcho)
                        requeueOverPendingPlan(PluginId{id});
                    projection->text = guardPlugin( // WS-264 (a): también sin ninguna orden (cada pumpAudio)
                        PluginId{id}, model, kRawText,
                        [&] { return parameters.valueToText(update.index, update.value); },
                        [&] { return fallbackParamText(update.value); });
                    sessionChanged = true;
                    if (update.source == ChangeSource::Plugin)
                        fromPlugin = true;
                }
            } while (count == buffer.size());
            if (fromPlugin &&
                std::find(pluginStateDirty.begin(), pluginStateDirty.end(), PluginId{id}) == pluginStateDirty.end())
                pluginStateDirty.push_back(PluginId{id});
        }
    }

    StateCaptureResult captureStates(SessionModel& s, std::span<const PluginId> plugins)
    {
        StateCaptureResult result;
        for (const PluginId id : plugins)
        {
            PluginInstance* instance = graph->findPlugin(id);
            PluginModel* model = findPlugin(s, id);
            if (instance == nullptr || model == nullptr)
                continue;
            const auto t0 = Clock::now();
            std::optional<PluginState> state;
            try
            {
                state = instance->getState();
            }
            catch (...)
            {
                state.reset(); // WS-101: una excepción del plugin cuenta como fallo, no tumba el guardado
            }
            const auto ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            if (state && !state->data.empty())
            {
                const bool same =
                    model->state && model->state->codec == state->codec && model->state->data == state->data;
                if (!same)
                {
                    model->state = std::move(*state);
                    result.changed = true;
                }
                std::erase(stateFailureNotified, id);
            }
            else
            {
                // WS-101: se conserva el blob anterior, pero quien llama sabe que no es el estado vivo
                result.failed.push_back(id);
                if (std::find(stateFailureNotified.begin(), stateFailureNotified.end(), id) ==
                    stateFailureNotified.end())
                {
                    stateFailureNotified.push_back(id);
                    notice(NoticeLevel::Warning, "plugin.noState", engine_texts::pluginNoState(nameOf(*model)), id);
                }
            }
            if (ms > kSlowStateCallWarnMs)
                notice(NoticeLevel::Warning, "plugin.slowState",
                       engine_texts::pluginSlowState(nameOf(*model), static_cast<int>(ms)), id);
        }
        return result;
    }

    // --- Dispositivo -------------------------------------------------------------------------------------------------

    /// Canales físicos que usa la sesión (entradas de los canales de entrada y salidas de todos), desde 1, ordenados.
    /// WS-252: más las salidas de la escucha designada, para que se abran con el dispositivo (designarla en salidas que
    /// no están abiertas reabre el dispositivo, como mandar un canal a una salida nueva: P3 de la nota de diseño).
    std::pair<std::vector<int>, std::vector<int>> usedChannels(const SessionModel& s) const
    {
        std::set<int> in;
        std::set<int> out;
        for (const auto& channel : s.channels)
        {
            if (channel.kind == ChannelKind::Input)
                for (const int ch : channel.in)
                    if (ch >= 1)
                        in.insert(ch);
            for (const int ch : channel.out)
                if (ch >= 1)
                    out.insert(ch);
        }
        if (isValidListenOutputs(listen.outputs))
            out.insert(listen.outputs.begin(), listen.outputs.end());
        return {{in.begin(), in.end()}, {out.begin(), out.end()}};
    }

    static std::vector<int> clipChannels(const std::vector<int>& wanted, std::size_t available)
    {
        std::vector<int> result;
        for (const int ch : wanted)
            if (ch >= 1 && static_cast<std::size_t>(ch) <= available)
                result.push_back(ch);
        return result;
    }

    AudioDeviceSetup setupFromSession(const SessionModel& s)
    {
        const auto& pref = s.audio;
        AudioDeviceSetup setup;
        const auto backends = audio->listBackends();
        std::string type = pref.deviceType;
        if (type.empty() && !backends.empty())
            type = backends.front(); // el del sistema (WASAPI compartido en Windows): nunca exclusivo por defecto
        const auto names = audio->listDeviceNames(type);
        if (!pref.inputDevice.empty() || !pref.outputDevice.empty())
        {
            setup.backend = type;
            setup.inputDevice = pref.inputDevice;
            setup.outputDevice = pref.outputDevice;
        }
        else if (!pref.deviceName.empty() && !names.backend.empty())
            setup = audio_detail::setupFromPreference(type, pref.deviceName, pref.sampleRate, pref.bufferSize, names);
        else
        {
            setup.backend = type;
            setup.inputDevice = !pref.deviceName.empty() ? pref.deviceName : names.defaultInput;
            setup.outputDevice = !pref.deviceName.empty() ? pref.deviceName : names.defaultOutput;
        }
        setup.sampleRate = pref.sampleRate > 0.0 ? pref.sampleRate : 48000.0;
        setup.bufferSize = pref.bufferSize > 0 ? pref.bufferSize : 64;
        return setup;
    }

    void resolveWaiters(const std::optional<ErrorInfo>& error)
    {
        auto pending = std::move(waiters);
        waiters.clear();
        for (auto& done : pending)
            if (done)
                done(error);
    }

    // --- Dispositivo (WS-056; WS-060 b: open() y close() en el hilo de dispositivos) -------------------------------

    /// Main suelta el motor antes de un trabajo del hilo: sin listener (los avisos llegarían desde ese hilo) y sin
    /// renderer (prepareToRender y releaseRender del grafo, y con ellos los de los plugins, sólo en main). Para el
    /// callback en curso y libera el grafo aquí.
    void detachEngine()
    {
        audio->setListener(nullptr);
        audio->setRenderer(nullptr);
    }

    /// Main vuelve a poner listener y renderer: si el dispositivo quedó abierto, prepara el grafo y rearranca el
    /// stream.
    void attachEngine()
    {
        audio->setListener(this);
        audio->setRenderer(&loopbackStage); // WS-054: reenvía al grafo
    }

    /// Lo que se publica mientras se sonda o se abre `target`: estado `opening` con el backend y el nombre del pedido.
    /// `sampleRate`/`bufferSize` reflejan siempre lo abierto (contrato de WS-060): los del anterior si sigue sonando
    /// (`stillOpen`, durante la sonda), y ninguno mientras el hilo de dispositivos abre.
    AudioEngineStatus openingStatus(const AudioDeviceSetup& target, const AudioEngineStatus* stillOpen) const
    {
        AudioEngineStatus status;
        status.state = EngineState::Starting;
        status.backend = target.backend;
        status.deviceName = !target.outputDevice.empty() ? target.outputDevice : target.inputDevice;
        if (stillOpen != nullptr)
        {
            status.sampleRate = stillOpen->sampleRate;
            status.bufferSize = stillOpen->bufferSize;
        }
        status.lastError = deviceError.text;
        status.lastErrorCause = deviceError.cause;
        status.lostXruns = xrunLostSeen; // WS-153: «desde que arrancó el motor»: no baja durante la reapertura
        // WS-153: los contadores de cortes siguen siendo los del `since` vigente hasta que el dispositivo nuevo abra (y
        // markDevice() fije el suyo): nunca «0 cortes» con el `since` de antes.
        copyXrunCounters(status, publishedStatus);
        return status;
    }

    /// WS-334 (3a): el fallo como causa para los textos con forma (la suya si la tiene; si no, su texto, que es del
    /// driver o del sistema), o `null` sin fallo.
    static engine_texts::Cause faultReason(const DeviceFault& fault)
    {
        return fault.reason();
    }

    // R1 (revisión de 4ab): `DeviceFault::unformed` vive sólo dentro del motor de audio; `OpenResult` y
    // `AudioEngineStatus` llevan `error` y `errorCause`, así que aquí todo fallo sin causa es texto del driver (o el
    // que inyecta un test, que hace de texto del driver) y viaja como `detail`.

    ErrorInfo deviceFailedInfo(const DeviceFault& error, bool restored, const DeviceFault& restoreError = {}) const
    {
        ErrorInfo info{ErrorCode::AudioDeviceFailed, error.text, deviceFailedDetails(restored, restoreError.text)};
        info.args = engine_texts::errorAudioDeviceFailed(faultReason(error)).args; // WS-334 (3a)
        return info;
    }

    /// Sin dispositivo: ni el pedido ni (si lo había) el anterior.
    void failDevice(const DeviceFault& error, const DeviceFault& restoreError = {})
    {
        devicePhase = DevicePhase::Failed;
        // Con la vuelta al anterior también fallida el texto junta dos motivos: causa `device.restoreFailed` (fase 4).
        deviceError = DeviceFault::combined(error, restoreError);
        deviceDescription.reset();
        previous.reset();
        wantedStrict = false;
        notice(NoticeLevel::Error, "audio.deviceFailed", engine_texts::audioDeviceFailed(faultReason(deviceError)));
        resolveWaiters(deviceFailedInfo(error, false, restoreError));
        stateDirty = true;
    }

    /// El pedido falló y suena (otra vez o todavía) el anterior.
    void keepPrevious(const DeviceFault& error)
    {
        devicePhase = DevicePhase::Open;
        wanted = previous->wanted;
        wantedExplicitChannels = previous->wantedExplicit;
        wantedStrict = false;
        deviceError = error;
        notice(NoticeLevel::Error, "audio.deviceFailed",
               engine_texts::audioDeviceFailedKeepsPrevious(faultReason(error), deviceLabel(openedSetup)));
        previous.reset();
        resolveWaiters(deviceFailedInfo(error, true));
        stateDirty = true;
    }

    /// El pedido falló antes de llegar al hilo (sonda, dispositivo inexistente): el anterior, si sonaba, ni se cerró.
    void failBeforeOpen(const DeviceFault& error)
    {
        if (previous)
            keepPrevious(error);
        else
            failDevice(error);
    }

    void requestOpen(const AudioDeviceSetup& setup, bool explicitChannels, bool strict)
    {
        if (!options.openDevice)
        {
            resolveWaiters(deviceFailedInfo(DeviceFault::of(engine_texts::causeDeviceNoOpen()), false));
            return;
        }
        if (job)
        {
            // Un open() en curso no se interrumpe: el pedido espera a que vuelva (pumpDevice) con sus propios waiters.
            queued = DeviceRequest{setup, explicitChannels, strict};
            stateDirty = true;
            return;
        }
        // El que suena es al que se vuelve si el nuevo falla. Si ya había un pedido en sonda o por lanzar, se conserva
        // el anterior de ése (el dispositivo abierto no ha cambiado).
        if (devicePhase == DevicePhase::Open)
            previous = Previous{openedSetup, deviceDescription, wanted, wantedExplicitChannels};
        else if (devicePhase != DevicePhase::Probing && devicePhase != DevicePhase::Opening)
            previous.reset();
        if (probe != 0)
            audio->cancelProbe(probe);
        wanted = setup;
        wantedExplicitChannels = explicitChannels;
        wantedStrict = strict;
        probeResult.reset();
        std::weak_ptr<int> weak = alive;
        probe = audio->probeAsync(setup,
                                  [this, weak](const DeviceProbeResult& result)
                                  {
                                      if (!weak.expired())
                                          probeResult = result;
                                  });
        if (probe == 0)
        {
            // Motor sin sondas: se abre con lo pedido.
            describedForOpen = audio->describeDevice(setup);
            opening = setup;
            devicePhase = DevicePhase::Opening;
        }
        else
            devicePhase = DevicePhase::Probing;
        stateDirty = true;
    }

    /// Lo pedido con los dispositivos resueltos por la sonda y los canales que usa la sesión.
    AudioDeviceSetup resolvedSetup(const AudioDeviceDescription& d, const SessionModel& s) const
    {
        AudioDeviceSetup setup = wanted;
        setup.backend = d.backend.empty() ? wanted.backend : d.backend;
        setup.inputDevice = d.inputDevice;
        setup.outputDevice = d.outputDevice;
        if (!wantedExplicitChannels)
        {
            const auto [in, out] = usedChannels(s);
            setup.inputChannels =
                setup.inputDevice.empty() ? std::vector<int>{} : clipChannels(in, d.inputNames.size());
            setup.outputChannels =
                setup.outputDevice.empty() ? std::vector<int>{} : clipChannels(out, d.outputNames.size());
        }
        return setup;
    }

    /// Canales abiertos de verdad: los pedidos o, si iban vacíos, los dos primeros (WS-022).
    static std::vector<int> openedChannels(const std::vector<int>& requested, std::size_t available)
    {
        if (!requested.empty())
            return requested;
        std::vector<int> result;
        for (int ch = 1; ch <= std::min<int>(2, static_cast<int>(available)); ++ch)
            result.push_back(ch);
        return result;
    }

    /// Lanza open(opening) en el hilo de dispositivos (con vuelta al anterior si falla). Main no espera.
    void dispatchOpen()
    {
        auto next = std::make_shared<DeviceJob>();
        next->kind = DeviceJob::Kind::Open;
        next->engine = audio.get();
        next->target = opening;
        if (previous)
            next->restore = previous->setup;
        pullXrunCuts(); // WS-153: los cortes del dispositivo que se cierra, antes de que open() los descarte
        flushXrunLog();
        syncXrunCounters(
            false); // WS-153: contadores (y perdidos) al día antes de soltar el motor; openingStatus los lleva
        detachEngine();
        listenBeforeDeviceChange(); // WS-252 (a2, T4): con el callback parado, antes de abrir otro dispositivo
        publishedStatus = openingStatus(opening, nullptr); // el anterior se cierra ya: nada abierto
        gate->busy = true;
        gate->status = publishedStatus;
        job = std::move(next);
        if (!deviceThread)
            deviceThread = std::make_unique<DeviceThread>();
        deviceThread->post(job);
        stateDirty = true;
    }

    /// El trabajo volvió: main recupera el motor y confirma (abierto, vuelta al anterior o fallo).
    void finishOpen()
    {
        const auto done = std::move(job);
        job.reset();
        deviceThread->clear();
        gate->busy = false;
        attachEngine();
        lastOpenMs = done->elapsedMs;
        latestStatus = audio->status();
        // WS-153: si el motor puso sus contadores a cero sin dispositivo nuevo (el open() falló del todo), `since` pasa
        // a este momento; si abrió (o volvió al anterior), markDevice() fija el suyo justo abajo.
        if (!done->opened.ok && !(done->restored && done->restored->ok))
            adoptEngineCounters(latestStatus, xrunSinceSerial);
        noteXrunLost(latestStatus.lostXruns);
        publishedStatus = latestStatus;
        gate->status = latestStatus;
        statusDirty = true;
        stateDirty = true;
        if (done->opened.ok)
        {
            devicePhase = DevicePhase::Open;
            openedSetup = done->target;
            deviceDescription = describedForOpen;
            if (deviceDescription)
            {
                deviceDescription->method = DescribeMethod::OpenDevice;
                deviceDescription->currentSampleRate = done->opened.status.sampleRate;
            }
            deviceError = {};
            previous.reset();
            wantedStrict = false;
            markDevice(XrunEntryKind::DeviceOpened, latestStatus); // WS-153: los contadores empiezan aquí
            resolveWaiters(std::nullopt);
        }
        else if (done->restored && done->restored->ok && previous)
        {
            openedSetup = previous->setup;
            deviceDescription = previous->description;
            if (deviceDescription)
                deviceDescription->currentSampleRate = done->restored->status.sampleRate;
            markDevice(XrunEntryKind::DeviceOpened, latestStatus); // WS-153: se reabrió el anterior
            keepPrevious({done->opened.error, done->opened.errorCause});
        }
        else
            failDevice({done->opened.error, done->opened.errorCause},
                       done->restored ? DeviceFault{done->restored->error, done->restored->errorCause} : DeviceFault{});

        if (queued && !shutDown)
        {
            const DeviceRequest next = *queued;
            queued.reset();
            waiters = std::move(queuedWaiters);
            queuedWaiters.clear();
            requestOpen(next.setup, next.explicitChannels, next.strict);
        }
    }

    void pumpDevice(SessionModel& s)
    {
        if (job)
        {
            if (!deviceThread->poll())
                return; // sigue en el hilo de dispositivos: main sigue con lo suyo
            finishOpen();
        }
        if (devicePhase == DevicePhase::Probing && probeResult)
        {
            const DeviceProbeResult result = *probeResult;
            probeResult.reset();
            probe = 0;
            if (result.status != ProbeStatus::Ok || !result.description.error.empty())
            {
                failBeforeOpen(result.description.error.empty()
                                   ? DeviceFault::of(engine_texts::causeDeviceNoAnswer())
                                   : DeviceFault{result.description.error, result.description.errorCause});
                return;
            }
            if (wantedStrict)
                if (const auto missing = missingDevice(wanted, result.description))
                {
                    failBeforeOpen(*missing);
                    return;
                }
            for (std::size_t i = 0; i < result.description.warnings.size(); ++i)
            {
                // docs/protocol.md §7: se usa otro. Con causa (fase 4) el aviso lleva `args`; sin ella, sólo el texto.
                const auto& warning = result.description.warnings[i];
                const auto cause = i < result.description.warningCauses.size()
                                       ? engine_texts::causeFromText(result.description.warningCauses[i])
                                       : engine_texts::Cause();
                if (cause.is_object())
                    notice(NoticeLevel::Warning, "audio.deviceMissing", engine_texts::audioDeviceMissing(cause));
                else
                    notice(NoticeLevel::Warning, "audio.deviceMissing", warning);
            }
            describedForOpen = result.description;
            opening = resolvedSetup(result.description, s);
            devicePhase = DevicePhase::Opening;
        }
        if (devicePhase == DevicePhase::Opening && !job)
            dispatchOpen();
    }

    /// Un comando empezó a usar un canal físico que el dispositivo tiene pero no está abierto: se reabre.
    void checkDeviceChannels(const SessionModel& s)
    {
        if (devicePhase != DevicePhase::Open || job || !deviceDescription || wantedExplicitChannels)
            return;
        const auto [in, out] = usedChannels(s);
        const auto wantedIn = openedSetup.inputDevice.empty() ? std::vector<int>{}
                                                              : clipChannels(in, deviceDescription->inputNames.size());
        const auto wantedOut = openedSetup.outputDevice.empty()
                                   ? std::vector<int>{}
                                   : clipChannels(out, deviceDescription->outputNames.size());
        const auto haveIn = openedChannels(openedSetup.inputChannels, deviceDescription->inputNames.size());
        const auto haveOut = openedChannels(openedSetup.outputChannels, deviceDescription->outputNames.size());
        const auto covered = [](const std::vector<int>& want, const std::vector<int>& have)
        { return std::all_of(want.begin(), want.end(), [&](int ch) { return containsId<int>(have, ch); }); };
        if (covered(wantedIn, haveIn) && covered(wantedOut, haveOut))
            return;
        std::set<int> mergedIn(haveIn.begin(), haveIn.end());
        mergedIn.insert(wantedIn.begin(), wantedIn.end());
        std::set<int> mergedOut(haveOut.begin(), haveOut.end());
        mergedOut.insert(wantedOut.begin(), wantedOut.end());
        previous = Previous{openedSetup, deviceDescription, wanted, wantedExplicitChannels}; // WS-060 (b)
        opening = openedSetup;
        opening.inputChannels.assign(mergedIn.begin(), mergedIn.end());
        opening.outputChannels.assign(mergedOut.begin(), mergedOut.end());
        describedForOpen = deviceDescription;
        devicePhase = DevicePhase::Opening;
        notice(NoticeLevel::Info, "audio.reopening", engine_texts::audioReopening());
    }

    // --- Editores ----------------------------------------------------------------------------------------------------

    void handleEditorActions(const SessionModel& s, AudioPumpResult& result)
    {
        auto actions = std::move(editorActions);
        editorActions.clear();
        for (const auto& [plugin, action] : actions)
        {
            switch (action)
            {
            case EditorAction::ToggleBypass:
                if (const PluginModel* model = findPlugin(s, plugin))
                    result.commands.emplace_back(PluginBypass{plugin, !model->bypass});
                break;
            case EditorAction::Previous:
            case EditorAction::Next:
                navigate(s, plugin, action == EditorAction::Next ? 1 : -1);
                break;
            case EditorAction::Close:
                stateDirty = true; // el host ya la cerró
                break;
            }
        }
    }

    /// Anterior/siguiente plugin con editor de la cadena del canal, en el mismo sitio; el actual queda oculto
    /// (precreado para volver). La ventana única con cambio de contenido es de WS-032 (b).
    void navigate(const SessionModel& s, PluginId from, int step)
    {
        for (const auto& channel : s.channels)
        {
            const auto it = std::find(channel.chain.begin(), channel.chain.end(), from);
            if (it == channel.chain.end())
                continue;
            auto index = static_cast<long>(it - channel.chain.begin());
            const auto count = static_cast<long>(channel.chain.size());
            for (long n = 1; n < count; ++n)
            {
                index = ((index + step) % count + count) % count;
                const PluginId target = channel.chain[static_cast<std::size_t>(index)];
                PluginInstance* instance = graph->findPlugin(target);
                if (instance == nullptr || !pluginHasEditor(target, *instance, findPlugin(s, target))) // WS-264 (a)
                    continue;
                EditorPlacement placement;
                if (const auto state = editorStates.find(from.value); state != editorStates.end())
                    placement = state->second.placement;
                editors->open(target, placement, EditorFocus{false, 0});
                // WS-183 (QA, H1): si el primer plano era la ventana de `from`, pasa a la de `target` (nunca a la
                // principal ni a otra); si no, no se toca.
                editors->hideForNavigation(from, target);
                return;
            }
        }
    }

    // --- Mantenimiento -----------------------------------------------------------------------------------------------

    void maintain(SessionModel& s, std::span<const ChannelId> soloed, AudioPumpResult& result)
    {
        // WS-252 (a2): la generación viva ANTES del mantenimiento (que destruye lo retirado en ella o antes): una toma
        // quitada en esa generación ya no tiene bloque de control y puede volver a describirse desde 0.
        const std::uint64_t live = graph->committer().exchange().liveGeneration();
        graph->runMaintenance();
        std::erase_if(retiredTaps, [live](const auto& entry) { return entry.second <= live; });
        for (const auto& [instance, id] : instanceIds)
            if (auto* hosted = asHostedPluginInstance(const_cast<PluginInstance*>(instance)))
                guardPlugin( // WS-264 (a): llama al plugin (latencia, cola, reinicio CLAP) sin ninguna orden
                    PluginId{id}, findPlugin(s, PluginId{id}), kKeepsPlaying, [&] { hosted->dispatchPendingEvents(); },
                    [] {}); // en los tests no hay bucle de mensajes de JUCE
        flushParamUpdates(s);

        for (const auto id : layoutChanged)
            if (PluginInstance* instance = graph->findPlugin(PluginId{id}))
                if (PluginModel* model = findPlugin(s, PluginId{id}))
                {
                    model->params = project(PluginId{id}, *model, instance->parameters()); // WS-264 (a)
                    sessionChanged = true;
                }
        layoutChanged.clear();

        // WS-014: un plugin que se reinicia (CLAP request_restart) descarta los recalls de ese hueco: se le reenvían
        // sus parámetros del snapshot activo, salvo que haya otro recall en vuelo (lo sustituiría).
        for (auto it = restarted.begin(); it != restarted.end();)
        {
            auto& entry = instances[it->first];
            if (it->second <= entry.droppedSeen)
            {
                it = restarted.erase(it);
                continue;
            }
            if (recallInFlight())
            {
                ++it;
                continue;
            }
            entry.droppedSeen = it->second;
            if (lastRecalled)
            {
                recallSnapshot(s, *lastRecalled, soloed, PluginId{it->first});
                ++recallRetries;
                stateDirty = true;
            }
            it = restarted.erase(it);
        }

        measurePendingEditor(); // WS-115

        const auto generation = graph->latencyReport().generation;
        if (generation != lastGeneration)
        {
            lastGeneration = generation;
            stateDirty = true;
        }
        const auto diagnostics = graph->renderDiagnostics();
        if (diagnostics.nonFiniteOutputs != lastNonFinite || diagnostics.oversizeBlocks != lastOversize)
        {
            lastNonFinite = diagnostics.nonFiniteOutputs;
            lastOversize = diagnostics.oversizeBlocks;
            stateDirty = true;
        }
        for (const auto& plugin : diagnostics.plugins)
        {
            auto& entry = instances[plugin.plugin.value];
            if (entry.nonFiniteNotified)
                continue;
            entry.nonFiniteNotified = true;
            const PluginModel* model = findPlugin(s, plugin.plugin);
            notice(NoticeLevel::Warning, "plugin.nonFinite",
                   engine_texts::pluginNonFinite(model ? nameOf(*model) : std::string()), plugin.plugin);
        }
        syncControls(s, soloed, false); // converge con cambios del modelo que no pasaron por applyEdit (solo, rfx…)
        checkDeviceChannels(s);
        (void)result;
    }

    AudioPumpResult pump(SessionModel& s, std::span<const ChannelId> soloed)
    {
        soloedNow.assign(soloed.begin(), soloed.end());
        AudioPumpResult result;
        const auto now = options.clock();
        audio->pumpProbes();

        // WS-252 (parte a): disponibilidad de la escucha y, si cambió lo que describe (solos, salidas, punto, tomas que
        // acabaron de cerrarse o disponibilidad), commit en este mismo pump (abajo): sólo cambia el bus de escucha. a2:
        // antes de nada, el destino de los solos (candado si cambió) y la máquina de las tomas.
        updateListenTargets(s, soloedNow, now);
        if (const auto status = evaluateListen(s); status != listenStatusNow)
        {
            listenStatusNow = status;
            stateDirty = true;
        }
        if (listenKeyFor(s) != appliedListen)
            needsReconcile = true;

        // Instancias asíncronas (AU) que llegaron.
        if (!arrivals.empty())
        {
            auto ready = std::move(arrivals);
            arrivals.clear();
            for (auto& arrival : ready)
            {
                auto it = instances.find(arrival.plugin);
                if (it == instances.end() || it->second.status != InstanceStatus::Pending ||
                    it->second.token != arrival.token)
                    continue; // ya no se espera: se destruye aquí, en main
                if (arrival.instance == nullptr)
                {
                    it->second.status = InstanceStatus::LoadFailed;
                    setLoaderError(it->second, std::move(arrival.error)); // WS-271 (R4 b): sin el prefijo
                    noticeLoadFailed(arrival.plugin, it->second);
                    continue;
                }
                const LongOperation busy(options.longOperation); // WS-112: setState y prepare de la que llegó (AU)
                if (adoptNew(s, arrival.plugin, std::move(arrival.instance), it->second.setup, it->second))
                {
                    pushBypass(s, arrival.plugin);
                    needsReconcile = true;
                }
                // WS-271 (R4 a): no se dejó preparar. El aviso de la reconciliación tolerante, salvo que el plugin ya
                // no esté en la sesión (adoptNew deja None). Tampoco se reintenta: «ya falló así».
                else if (it->second.status != InstanceStatus::None)
                    noticeLoadFailed(arrival.plugin, it->second);
            }
        }

        if (loading)
        {
            const auto reconciled = reconcile(s, Mode::Tolerant, 1);
            sessionChanged = sessionChanged || reconciled.modelChanged;
            if (!reconciled.morePending)
            {
                loading = false;
                syncControls(s, soloed, false);
                if (options.openDevice)
                    requestOpen(setupFromSession(s), false, false);
            }
            stateDirty = true;
        }
        else if (needsReconcile || needsReconcileAfterFailure)
        {
            needsReconcile = false;
            const auto reconciled = reconcile(s, Mode::Tolerant, -1);
            sessionChanged = sessionChanged || reconciled.modelChanged;
            syncControls(s, soloed, false);
        }

        pumpDevice(s);
        notePrepareChanges(s); // WS-268: tras abrir el dispositivo (o tras el reintento del motor de audio)
        pumpLoopback(now);     // WS-054

        if (now - lastMaintenance >= kMaintenanceInterval)
        {
            lastMaintenance = now;
            maintain(s, soloed, result);
            // WS-275 (D-2): lo que maintain acaba de leer del propio plugin (flushParamUpdates) con un plan pendiente
            // entra en el plan en este mismo pump: el reintento tras una pérdida puede no dejar correr el siguiente
            // hasta después de su sonda. Sin nada en la cola, sale en la primera línea.
            flushResendParams(s);
        }
        handleEditorActions(s, result);
        pumpThumbnails(now, result); // WS-086 (b)

        if (!job && (statusDirty || now - lastStatusRefresh >= kStatusRefresh)) // WS-060 (b): sin tocar el motor
        {
            lastStatusRefresh = now;
            pullXrunCuts(); // WS-153: antes que el estado, para que los contadores y el historial vayan juntos
            const auto fresh = audio->status();
            const auto sinceSerialBefore = xrunSinceSerial; // WS-153: ¿lo fija este mismo refresco (recuperación)?
            if (statusDirty)
            {
                if (publishedStatus.state == EngineState::Running && fresh.state == EngineState::DeviceLost)
                {
                    notice(NoticeLevel::Warning, "audio.deviceLost",
                           engine_texts::audioDeviceLost(faultReason({fresh.lastError, fresh.lastErrorCause})));
                    markDevice(XrunEntryKind::DeviceLost, publishedStatus, fresh.lastError,
                               fresh.lastErrorCause); // WS-153
                }
                if (publishedStatus.state == EngineState::DeviceLost && fresh.state == EngineState::Running)
                {
                    notice(NoticeLevel::Info, "audio.deviceRestored", engine_texts::audioDeviceRestored());
                    markDevice(XrunEntryKind::DeviceRestored, fresh); // WS-153: el motor reabrió: contadores a cero
                }
            }
            statusDirty = false;
            const bool changed =
                fresh.state != publishedStatus.state ||
                std::lround(fresh.cpuLoad * 100.0f) != std::lround(publishedStatus.cpuLoad * 100.0f) ||
                fresh.overruns != publishedStatus.overruns || fresh.callbackGaps != publishedStatus.callbackGaps ||
                fresh.driverXruns != publishedStatus.driverXruns || fresh.lastError != publishedStatus.lastError ||
                fresh.sampleRate != publishedStatus.sampleRate || fresh.bufferSize != publishedStatus.bufferSize ||
                // WS-112: los máximos de la ventana de 1 s cambian como mucho una vez por segundo
                fresh.maxGapNs != publishedStatus.maxGapNs || fresh.maxCallbackNs != publishedStatus.maxCallbackNs ||
                fresh.peakGapNs != publishedStatus.peakGapNs ||
                fresh.peakCallbackNs != publishedStatus.peakCallbackNs ||
                // WS-153: los clasificados
                fresh.overloads != publishedStatus.overloads || fresh.lateCallbacks != publishedStatus.lateCallbacks ||
                fresh.driverCuts != publishedStatus.driverCuts || fresh.startupXruns != publishedStatus.startupXruns ||
                fresh.interruptions != publishedStatus.interruptions;
            noteXrunLost(fresh.lostXruns);                 // WS-153: el contador de perdidos nunca baja
            adoptEngineCounters(fresh, sinceSerialBefore); // WS-153: reinicio del propio motor: `since` va con él
            publishedStatus = fresh;
            gate->status = fresh;
            if (changed)
                stateDirty = true;
            flushXrunLog(); // WS-153: como mucho un lote por refresco, y sólo si hay líneas
        }

        if (devicePhase == DevicePhase::Open && now - lastMeters >= kMeterInterval)
        {
            lastMeters = now;
            auto& physical = audio->physicalMeters();
            auto& graphMeters = graph->meters();
            const std::size_t physicalCount = physical.meterCount();
            const std::size_t total = physicalCount + graphMeters.meterCount();
            if (meterBuffer.size() < total)
                meterBuffer.resize(total);
            std::size_t count = physical.readMeters(std::span<MeterReading>(meterBuffer.data(), physicalCount));
            count += graphMeters.readMeters(std::span<MeterReading>(meterBuffer.data() + count, total - count));
            MetersFrame frame;
            frame.seq = ++meterSeq;
            frame.readings.assign(meterBuffer.begin(), meterBuffer.begin() + static_cast<std::ptrdiff_t>(count));
            composePhysicalChannelInputs(s, frame.readings); // WS-211 (plan B)
            composeListenMeter(frame.readings);              // WS-252 (CA-a7)
            result.meters = std::move(frame);
        }

        // WS-252 (a2, T6): el destino de los solos cambió con alguno puesto. Se entrega aquí y se suelta el candado:
        // quien llama vacía sus solos al recibirlo (EngineImpl::pumpAudio, en el acto), así que los siguientes son
        // gestos nuevos hacia el destino nuevo.
        if (pendingSoloCleared)
        {
            result.soloCleared = std::move(pendingSoloCleared);
            pendingSoloCleared.reset();
            soloLatch = false;
        }

        result.stateChanged = stateDirty;
        result.sessionChanged = sessionChanged;
        for (auto& guarded : guardNotices) // WS-264 (a): `plugin.exception` de esta vuelta (o de un runtime() anterior)
            notices.push_back(std::move(guarded));
        guardNotices.clear();
        result.notices = std::move(notices);
        for (auto& line : pendingLog) // WS-264 (a): al informe, sin difundir
            result.log.push_back(std::move(line));
        pendingLog.clear();
        for (auto& line : plugins_detail::JucePluginEditorHost::takeForegroundLog()) // WS-125
        {
            // WS-183 (QA, H5): una cesión del primer plano que no se pudo confirmar tiene su propio código
            const char* code = line.rfind("Cesión del primer plano no confirmada", 0) == 0
                                   ? "editor.foregroundHandoff"
                                   : "editor.foregroundReturned";
            result.log.push_back(Notice{NoticeLevel::Info, code, std::move(line)});
        }
        result.pluginStateDirty = std::move(pluginStateDirty);
        stateDirty = false;
        sessionChanged = false;
        notices.clear();
        pluginStateDirty.clear();
        return result;
    }

    AudioRuntime runtime() const
    {
        AudioRuntime rt;
        rt.status = publishedStatus;
        // WS-060 (b): `opening` mientras se sonda o se abre (el formato es el pedido); `starting` sigue cubriéndolo.
        rt.opening = devicePhase == DevicePhase::Probing || devicePhase == DevicePhase::Opening;
        rt.starting = loading || rt.opening;
        if (rt.opening)
        {
            const bool previousStillOpen = previous.has_value() && !job; // sonda, o reapertura aún sin lanzar
            rt.status = openingStatus(devicePhase == DevicePhase::Probing ? wanted : opening,
                                      previousStillOpen ? &publishedStatus : nullptr);
        }
        else if (devicePhase == DevicePhase::Failed)
        {
            // Contrato de WS-060: `error` sólo sin nada abierto, y sin el formato de lo que falló. Cubre también la
            // sonda que falla al arrancar, cuando el motor nunca llegó a abrir (su estado seguiría en `closed`).
            rt.status.state = EngineState::Error;
            rt.status.sampleRate = 0.0;
            rt.status.bufferSize = 0;
        }
        rt.lastOpenMs = lastOpenMs;
        rt.deviceRequested = options.openDevice;
        // WS-153: `engine.audio.xruns`
        rt.xrunSince = xrunSince;
        if (const auto* last = xrunHistory.lastCut())
            rt.xrunLast = *last;
        rt.xrunLastSeq = xrunHistory.lastSeq();
        if (devicePhase == DevicePhase::Open)
            rt.device = deviceDescription;
        // El último fallo de apertura (con el de la vuelta al anterior, si la hubo) manda sin dispositivo; con el
        // anterior sonando, manda lo que diga el motor (p. ej. una pérdida posterior) y si no, ese fallo (WS-060 b).
        if (!deviceError.empty() &&
            (devicePhase == DevicePhase::Failed || (devicePhase == DevicePhase::Open && rt.status.lastError.empty())))
        {
            rt.status.lastError = deviceError.text;
            rt.status.lastErrorCause = deviceError.cause;
        }
        rt.latency = graph->latencyReport();
        stripListen(rt.latency); // WS-252: la escucha no es un canal ni una ruta de la PA
        rt.render = graph->renderDiagnostics();
        rt.recallRetries = recallRetries;
        rt.graphGeneration = rt.latency.generation;
        for (const auto& [id, entry] : instances)
        {
            AudioRuntime::Plugin plugin;
            plugin.id = PluginId{id};
            // WS-268: sin preparar con el formato del dispositivo se publica como un fallo de carga (en seco)
            plugin.status =
                entry.status == InstanceStatus::Ready && entry.unprepared ? InstanceStatus::LoadFailed : entry.status;
            if (const PluginInstance* instance = graph->findPlugin(PluginId{id});
                instance != nullptr && entry.status == InstanceStatus::Ready)
            {
                // WS-271 (R3): sin preparar suena en seco (Sum de paso, fuera de slotTable): la del grafo, 0
                plugin.latencySamples = entry.unprepared ? 0 : instance->latencySamples();
                plugin.hasEditor = pluginHasEditor(PluginId{id}, *instance, nullptr); // WS-264 (a)
                if (plugin.hasEditor)
                    plugin.editorSize = entry.editorSize; // WS-115
            }
            for (const auto& bad : rt.render.plugins)
                if (bad.plugin.value == id)
                    plugin.nonFiniteBlocks = bad.blocks;
            if (const auto thumb = publishedLive.find(id); thumb != publishedLive.end()) // WS-086 (b)
                plugin.thumbnail = thumb->second;
            rt.plugins.push_back(plugin);
        }
        for (const auto& [id, state] : editorStates)
            rt.editors.push_back({PluginId{id}, state.visibility, state.placement});
        rt.loopback = loopbackState;             // WS-054
        rt.catalogThumbnails = publishedCatalog; // WS-086 (b)
        return rt;
    }

    // --- Miniaturas de los editores (WS-086 b) -------------------------------------------------------------------

    /// Captura en main el editor de `id` si está visible y lo entrega al almacén. false si no se capturó.
    bool captureNow(PluginId id, plugins_detail::CaptureReason reason, Clock::time_point now,
                    std::function<void()> applied)
    {
        // Sin captura: la de cadencia se reintenta más tarde (nunca en cada pump), refresh y la de antes de ocultar no.
        const auto skip = [&]
        {
            ++captureStats.notCaptured;
            if (reason == plugins_detail::CaptureReason::AfterShow || reason == plugins_detail::CaptureReason::Periodic)
                thumbnailSchedule.deferred(id, now);
            return false;
        };
        const auto instance = instances.find(id.value);
        void* window = editors->nativeWindowHandle(id);
        if (window == nullptr || editors->visibility(id) != EditorVisibility::Visible || instance == instances.end() ||
            instance->second.status != InstanceStatus::Ready || instance->second.uid.empty())
            return skip();
        auto captured = plugins_detail::captureEditorWindow(window, editors->hostBarHeight(id));
        if (captured.status == plugins_detail::CaptureStatus::Blank)
        {
            // WS-120: ni PrintWindow ni el BitBlt dieron contenido (editor sin marco con GPU): no se guarda negro, se
            // conserva la última miniatura buena y se avisa una sola vez por plugin.
            ++captureStats.blank;
            if (blankThumbnailNoticed.insert(id.value).second)
                notice(NoticeLevel::Warning, "thumbnail.unavailable",
                       engine_texts::thumbnailUnavailable(instance->second.name),
                       id); // WS-257: el nombre y el sujeto, sin `plN`
            return skip();
        }
        if (captured.status != plugins_detail::CaptureStatus::Ok)
            return skip(); // oculta, minimizada o sin captura en este sistema: no se llama a ninguna API de captura
        ++captureStats.captures;
        if (captured.method == plugins_detail::CaptureMethod::ScreenBlt)
            ++captureStats.screenBlt;
        captureStats.lastMainMs = captured.mainMs;
        captureStats.maxMainMs = std::max(captureStats.maxMainMs, captured.mainMs);
        captureStats.recentMainMs.push_back(captured.mainMs);
        if (captureStats.recentMainMs.size() > 64)
            captureStats.recentMainMs.erase(captureStats.recentMainMs.begin());
        thumbnailSchedule.captured(id, reason, now, captured.mainMs);
        thumbnails->submit(id, instance->second.format, instance->second.uid, std::move(captured.frame),
                           std::move(applied));
        return true;
    }

    /// Gancho del host de editores: la ventana visible se va a ocultar o cerrar.
    void captureBeforeHide(PluginId id)
    {
        const auto now = options.clock();
        if (thumbnailSchedule.allowed(id, now))
            (void)captureNow(id, plugins_detail::CaptureReason::BeforeHide, now, {});
    }

    void pumpThumbnails(Clock::time_point now, AudioPumpResult& result)
    {
        for (const auto& [id, reason] : thumbnailSchedule.due(now))
            (void)captureNow(id, reason, now, {});
        if (thumbnails->poll())
            thumbnailsDirty = true;
        result.thumbnailsChanged = thumbnailsDirty;
    }

    /// WS-334 (2a2): el error con el texto y los `args` de una forma de EngineTexts.
    static EditOutcome thumbnailError(ErrorCode code, const engine_texts::EngineText& text)
    {
        EditOutcome outcome;
        outcome.handled = true;
        outcome.error = ErrorInfo{code, text.message, {}};
        outcome.error->args = text.args;
        return outcome;
    }

    static EditOutcome thumbnailOutcome(const plugins_detail::ThumbnailImage& image)
    {
        EditOutcome outcome;
        outcome.handled = true;
        std::string data = R"({"thumbnailRevision":)" + std::to_string(image.revision) + R"(,"width":)" +
                           std::to_string(image.width) + R"(,"height":)" + std::to_string(image.height) +
                           R"(,"source":")" + toString(image.source) + R"(","mime":"image/jpeg","data":")";
        data += plugins_detail::base64Encode(image.jpeg->data(), image.jpeg->size());
        data += R"("})";
        outcome.data = std::move(data);
        return outcome;
    }

    void requestThumbnail(const PluginThumbnail& request, const SessionModel& s, std::function<void(EditOutcome)> done)
    {
        const int maxWidth = std::clamp(request.maxWidth, plugins_detail::kThumbnailMinRequestWidth,
                                        plugins_detail::kThumbnailMaxRequestWidth);
        auto finish = [done](std::optional<plugins_detail::ThumbnailImage> image, const std::string& what)
        {
            if (image && image->jpeg)
                done(thumbnailOutcome(*image));
            else
                done(thumbnailError(ErrorCode::PluginNoThumbnail, engine_texts::pluginNoThumbnail(what)));
        };
        if (request.ref)
        {
            const auto ref = *request.ref;
            if (!catalog.find(ref.format, ref.uid))
            {
                done(thumbnailError(ErrorCode::NotFoundPlugin,
                                    engine_texts::notFoundPlugin(std::string(toString(ref.format)) + " " + ref.uid)));
                return;
            }
            thumbnails->requestCatalog(ref.format, ref.uid, maxWidth,
                                       [finish, ref](std::optional<plugins_detail::ThumbnailImage> image)
                                       { finish(std::move(image), ref.uid); });
            return;
        }
        const PluginId id = request.nodeId.value_or(PluginId{});
        const PluginModel* model = findPlugin(s, id);
        if (model == nullptr)
        {
            done(thumbnailError(ErrorCode::NotFoundNode, engine_texts::notFoundNode(toString(id))));
            return;
        }
        const PluginRef ref = model->ref;
        auto serve = [this, id, ref, maxWidth, finish]
        {
            thumbnails->requestLive(
                id, maxWidth,
                [this, id, ref, maxWidth, finish](std::optional<plugins_detail::ThumbnailImage> live)
                {
                    if (live)
                    {
                        finish(std::move(live), toString(id));
                        return;
                    }
                    thumbnails->requestCatalog(ref.format, ref.uid, maxWidth,
                                               [finish, id](std::optional<plugins_detail::ThumbnailImage> image)
                                               { finish(std::move(image), toString(id)); });
                });
        };
        // Con refresh y el editor visible se captura antes de responder; nunca se abre un editor para capturarlo.
        const auto now = options.clock();
        if (request.refresh && thumbnailSchedule.allowed(id, now) &&
            captureNow(id, plugins_detail::CaptureReason::Refresh, now, serve))
            return;
        serve();
    }

    // --- Medida de loopback (WS-054) -----------------------------------------------------------------------------

    static EditOutcome loopbackError(ErrorCode code, std::string message)
    {
        EditOutcome outcome;
        outcome.error = ErrorInfo{code, std::move(message), {}};
        return outcome;
    }

    /// WS-334 (2a2): el error con el texto y los `args` de una forma de EngineTexts.
    static EditOutcome loopbackError(ErrorCode code, const engine_texts::EngineText& text)
    {
        EditOutcome outcome;
        outcome.error = ErrorInfo{code, text.message, {}};
        outcome.error->args = text.args;
        return outcome;
    }

    static std::string channelList(const std::vector<int>& channels)
    {
        std::string text;
        for (const int ch : channels)
            text += (text.empty() ? "" : ", ") + std::to_string(ch);
        return text.empty() ? "ninguna" : text;
    }

    EditOutcome startLoopback(const AudioLoopbackStart& request)
    {
        if (devicePhase != DevicePhase::Open || job)
            return loopbackError(ErrorCode::AudioDeviceFailed, engine_texts::errorAudioDeviceFailedNoOpenDevice());
        if (loopbackWaiting || loopbackStage.busy())
            return loopbackError(ErrorCode::EngineBusy, engine_texts::engineBusyLoopbackRunning());
        const auto available = [&](bool input) -> std::size_t
        {
            if (deviceDescription)
                return input ? deviceDescription->inputNames.size() : deviceDescription->outputNames.size();
            return 2;
        };
        const auto haveOut = openedSetup.outputDevice.empty()
                                 ? std::vector<int>{}
                                 : openedChannels(openedSetup.outputChannels, available(false));
        const auto haveIn = openedSetup.inputDevice.empty()
                                ? std::vector<int>{}
                                : openedChannels(openedSetup.inputChannels, available(true));
        if (haveOut.empty() || haveIn.empty())
            return loopbackError(ErrorCode::AudioDeviceFailed, engine_texts::errorAudioDeviceFailedNoDuplex());
        const int output = request.output.value_or(haveOut.front());
        const int input = request.input.value_or(haveIn.front());
        if (std::find(haveOut.begin(), haveOut.end(), output) == haveOut.end())
            return loopbackError(ErrorCode::ProtocolBadMessage,
                                 engine_texts::badMessageLoopbackOutputClosed(output, channelList(haveOut)));
        if (std::find(haveIn.begin(), haveIn.end(), input) == haveIn.end())
            return loopbackError(ErrorCode::ProtocolBadMessage,
                                 engine_texts::badMessageLoopbackInputClosed(input, channelList(haveIn)));
        audio_detail::LoopbackConfig config;
        config.ticket = ++loopbackTicket;
        config.outputChannel = output - 1;
        config.inputChannel = input - 1;
        config.levelDb = request.levelDb.value_or(audio_detail::kLoopbackMaxLevelDb);
        if (!loopbackStage.start(config))
            return loopbackError(ErrorCode::EngineBusy, engine_texts::engineBusyLoopbackNotReady());
        loopbackState = LoopbackRuntime{};
        loopbackState.phase = LoopbackPhase::Measuring;
        loopbackState.id = config.ticket;
        loopbackState.output = output;
        loopbackState.input = input;
        loopbackState.sampleRate = publishedStatus.sampleRate;
        loopbackWaiting = true;
        loopbackStartedAt = options.clock();
        stateDirty = true;
        EditOutcome outcome;
        outcome.data = nlohmann::json{{"id", config.ticket}, {"output", output}, {"input", input}}.dump();
        return outcome;
    }

    bool cancelLoopback()
    {
        if (!loopbackWaiting)
            return false;
        if (loopbackStage.cancel() != audio_detail::LoopbackCancelResult::Requested)
            abandonLoopback(engine_texts::causeLoopbackCancelled()); // el audio aún no la había tomado
        // Requested: el audio la cierra con rampa en el bloque siguiente y pumpLoopback() la recoge.
        return true;
    }

    void abandonLoopback(const engine_texts::Cause& reason)
    {
        loopbackWaiting = false;
        loopbackState.phase = LoopbackPhase::Idle;
        loopbackState.error = engine_texts::causeMessage(reason);
        loopbackState.errorCause = engine_texts::causeToText(reason);
        stateDirty = true;
    }

    void pumpLoopback(Clock::time_point now)
    {
        if (auto measured = loopbackStage.poll())
        {
            if (loopbackWaiting && measured->ticket == loopbackState.id)
                finishLoopback(*measured);
            return; // si no, una medida ya dada por perdida: se descarta
        }
        if (loopbackWaiting && now - loopbackStartedAt >= std::chrono::milliseconds(kLoopbackWatchdogMs))
        {
            (void)loopbackStage.cancel();
            abandonLoopback(engine_texts::causeLoopbackStalled());
            notice(NoticeLevel::Warning, "audio.loopback", engine_texts::audioLoopbackStalled());
        }
    }

    void finishLoopback(const audio_detail::LoopbackMeasurement& m)
    {
        using audio_detail::LoopbackOutcome;
        loopbackWaiting = false;
        stateDirty = true;
        auto& l = loopbackState;
        switch (m.outcome)
        {
        case LoopbackOutcome::Done:
        {
            const auto& s = publishedStatus;
            l.phase = LoopbackPhase::Done;
            l.sampleRate = s.sampleRate;
            l.latencySamples = m.latencySamples;
            l.reportedInputSamples = s.inputLatencySamples;
            l.reportedOutputSamples = s.outputLatencySamples;
            l.bufferSamples = s.effectiveBufferSize > 0 ? s.effectiveBufferSize : s.bufferSize;
            l.hostAddedSamples = m.latencySamples - (s.inputLatencySamples + s.outputLatencySamples);
            l.confidenceDb = m.confidenceDb;
            l.peakDb = m.peakDb;
            l.noiseFloorDb = m.noiseFloorDb;
            l.repetitions = m.repetitions;
            l.measurementsSamples.assign(m.lagsSamples.begin(), m.lagsSamples.begin() + m.repetitions);
            l.spreadSamples = m.spreadSamples;
            const double ms = s.sampleRate > 0.0 ? 1000.0 * m.latencySamples / s.sampleRate : 0.0;
            notice(NoticeLevel::Info, "audio.loopback",
                   engine_texts::audioLoopbackMeasured(l.output, l.input, ms, m.latencySamples, l.reportedInputSamples,
                                                       l.reportedOutputSamples, l.hostAddedSamples));
            break;
        }
        case LoopbackOutcome::NoSignal:
            l.phase = LoopbackPhase::NoSignal;
            l.peakDb = m.peakDb;
            l.noiseFloorDb = m.noiseFloorDb;
            l.confidenceDb = m.confidenceDb;
            notice(NoticeLevel::Warning, "audio.loopback", engine_texts::audioLoopbackNoSignal(l.output, l.input));
            break;
        case LoopbackOutcome::Cancelled:
            abandonLoopback(engine_texts::causeLoopbackCancelled());
            break;
        case LoopbackOutcome::Aborted:
            abandonLoopback(engine_texts::causeLoopbackDeviceClosed());
            break;
        case LoopbackOutcome::ChannelClosed:
            abandonLoopback(engine_texts::causeLoopbackChannelClosed());
            break;
        }
    }

    AudioHostOptions options;
    PluginCatalog& catalog;
    std::shared_ptr<int> alive = std::make_shared<int>(0); ///< los callbacks diferidos comprueban que el host vive
    PluginFormatRegistry formats;
    std::unique_ptr<graph_detail::AudioGraphImpl> graph;
    std::unique_ptr<AudioEngine> audio;
    // --- WS-086 (b): miniaturas (antes que `editors`: su gancho las usa y se destruyen después) ---
    std::unique_ptr<plugins_detail::ThumbnailStore> thumbnails;
    plugins_detail::ThumbnailScheduler thumbnailSchedule;
    std::map<std::uint32_t, plugins_detail::ThumbnailMeta> publishedLive;
    std::shared_ptr<const plugins_detail::ThumbnailStore::CatalogIndex> publishedCatalog;
    bool thumbnailsDirty = false;
    ThumbnailCaptureStats captureStats;
    std::unordered_set<std::uint32_t> blankThumbnailNoticed; // WS-120: un aviso por plugin
    // --- fin WS-086 (b) ---
    std::unique_ptr<plugins_detail::JucePluginEditorHost> editors;
    bool shutDown = false;

    std::map<std::uint32_t, Instance> instances;
    std::unordered_map<const PluginInstance*, std::uint32_t> instanceIds;
    std::map<std::uint32_t, Rejected> rejected;
    std::vector<Arrival> arrivals;
    std::uint64_t nextToken = 0;
    bool loading = false;
    bool needsReconcile = false;
    bool needsReconcileAfterFailure = false;

    std::map<std::uint32_t, ChannelControl> pushedChannels;
    std::map<std::uint32_t, ChannelStageControl> pushedStages; ///< WS-211
    std::map<std::uint32_t, SendControl> pushedSends;
    std::map<std::uint32_t, bool> pushedBypass; ///< bypass EFECTIVO ya empujado (WS-220: guardado O escuchado)
    std::vector<std::uint32_t> listenBypass;    ///< WS-220 (a): plugins escuchados sin plugin (estado de ejecución)
    std::optional<SnapshotId> lastRecalled;
    std::vector<ChannelId> soloedNow; ///< último solo recibido (reconcile() lo usa para los controles nuevos)
    // --- WS-252 (parte a): bus de escucha ---
    ListenConfig listen;              ///< designada por setListen() (vacía = sin escucha)
    ListenStatus listenStatusNow;     ///< la del último pump()
    ListenKey appliedListen;          ///< con qué se describió la escucha del grafo vigente (vacía = sin escucha)
    ListenKey targetListen;           ///< a2: lo que debe describirse (updateListenTargets)
    std::set<std::uint32_t> openTaps; ///< tomas descritas y abiertas (ChannelId::value del canal de origen)
    std::map<std::uint32_t, Clock::time_point> closingTaps; ///< a2: descritas y calladas desde ese momento
    std::map<std::uint32_t, std::uint64_t> retiredTaps; ///< a2: quitadas en esa generación; su bloque aún puede existir
    SoloDestination appliedRoute;                       ///< a2: por dónde suenan hoy los solos
    bool soloLatch = false;                             ///< a2: candado de solos (T6)
    std::string
        seenListenDevice; ///< WS-257: dispositivo de escucha de la última evaluación de soloRoute() ("" = ninguno)
    bool listenOutputsEdited =
        false; ///< WS-257: setListen() cambió las salidas o la designación; soloRoute() lo consume
    std::optional<std::string> pendingSoloCleared; ///< a2: motivo a entregar en el próximo AudioPumpResult
    std::optional<float> pushedListenLevelDb;      ///< b: último nivel empujado al trim del bus (pushListenLevel)
    // --- fin WS-252 ---
    std::uint64_t recallRetries = 0;
    RecallStats recallStats; // WS-112

    DevicePhase devicePhase = DevicePhase::Closed;
    ProbeId probe = 0;
    std::optional<DeviceProbeResult> probeResult;
    AudioDeviceSetup wanted;
    bool wantedExplicitChannels = false;
    AudioDeviceSetup opening;
    AudioDeviceSetup openedSetup;
    std::optional<AudioDeviceDescription> describedForOpen;
    std::optional<AudioDeviceDescription> deviceDescription;
    DeviceFault deviceError; ///< WS-334 (3a): texto y causa del último fallo de apertura
    std::vector<std::function<void(std::optional<ErrorInfo>)>> waiters;
    // --- WS-060 (b) ---
    bool wantedStrict = false;        ///< audio.setDevice: lo que no existe falla, no se sustituye
    std::optional<Previous> previous; ///< al que se vuelve si el pedido falla
    std::optional<DeviceRequest> queued;
    std::vector<std::function<void(std::optional<ErrorInfo>)>> queuedWaiters;
    std::shared_ptr<EngineGate> gate = std::make_shared<EngineGate>();
    std::unique_ptr<DeviceThread> deviceThread;
    std::shared_ptr<DeviceJob> job; ///< open() en curso en el hilo de dispositivos
    std::optional<double> lastOpenMs;
    bool abandoned = false;

    AudioEngineStatus latestStatus;
    AudioEngineStatus publishedStatus;
    bool statusDirty = false;
    bool stateDirty = false;
    bool sessionChanged = false;
    std::vector<PluginId> stateFailureNotified; ///< WS-101: plugins ya avisados de que no entregan estado
    std::vector<Notice> notices;
    /// WS-264 (a): avisos `plugin.exception` de guardPlugin(); mutable porque runtime() (const) también llama al plugin
    /// (hasEditor). pump() los suma a `notices`.
    mutable std::vector<Notice> guardNotices;
    // WS-268 y WS-271 (a1). Invariante de hilo (sin candado): estos dos conjuntos y los cambios del grafo que los
    // llenan (AudioGraphImpl::prepareChanges_) sólo se tocan en el hilo de mensajes de JUCE. Quien llega a
    // prepareToRender() fuera de una orden es siempre un juce::Timer de ese hilo: el de EngineRunner (Engine::pump() ->
    // AudioHost::pump) y el de JuceAudioEngine (el reintento tras perder el dispositivo). El hilo de dispositivos
    // (WS-060 b) nunca llega: dispatchOpen() suelta antes el renderer (detachEngine()), así que su open()/close() no
    // prepara ni libera el grafo; main lo vuelve a poner en finishOpen() (attachEngine()).
    std::set<std::uint32_t> resendParams; ///< WS-268: plugins recuperados a los que falta reenviar sus parámetros
    /// WS-274 (D-1; antes `resendInFlight`, WS-271 R2): plugins con parámetros del último plan entregado al grafo
    /// preparado, de cualquier origen (recall del usuario, WS-014, reparación de WS-264, reenvío de WS-268). Si otro
    /// plan llega mientras éste sigue sin tomar, puede sustituirlo (AudioGraph::submitRecall) o, con el grafo suelto,
    /// aplicarse antes que él: submitRecall() los devuelve a `resendParams`. notePrepareChanges() lo vacía cuando el
    /// grafo ya no tiene recalls en vuelo (se aplicó); retire() y un nuevo fallo de preparación le quitan su id.
    /// WS-275: el modo (b) de flushResendParams() lo incluye en el plan que sustituye al pendiente y lo vacía antes de
    /// entregarlo (si no, el envoltorio lo reencolaría y cada pump sustituiría otra vez).
    std::set<std::uint32_t> planInFlight;
    /// WS-264 (a): líneas para el informe sin difundir (reparación que falló). Mutable (c1): notePluginException()
    /// (const) anota ahí el detalle de la excepción (`plugin.exceptionDetail`).
    mutable std::vector<Notice> pendingLog;
    std::vector<PluginId> pluginStateDirty;
    std::vector<std::pair<PluginId, EditorAction>> editorActions;
    std::map<std::uint32_t, EditorState> editorStates;
    std::vector<EditorMeasureRecord> editorMeasurements; ///< WS-115
    std::set<std::uint32_t> layoutChanged;
    std::vector<std::pair<std::uint32_t, std::uint64_t>> restarted;
    std::uint64_t lastGeneration = 0;
    std::uint64_t lastNonFinite = 0;
    std::uint64_t lastOversize = 0;

    Clock::time_point lastMaintenance{};
    Clock::time_point lastMeters{};
    Clock::time_point lastStatusRefresh{};
    std::vector<MeterReading> meterBuffer;
    std::uint64_t meterSeq = 0;

    // --- WS-054: medida de loopback ---
    audio_detail::LoopbackProbe loopbackStage; ///< renderer del motor: reenvía al grafo y, armado, mide
    LoopbackRuntime loopbackState;
    std::uint32_t loopbackTicket = 0;
    bool loopbackWaiting = false; ///< se espera el resultado de la medida `loopbackState.id`
    Clock::time_point loopbackStartedAt{};

    // --- WS-153: cortes de audio (historial, desde cuándo cuentan y registro en disco; todo en main) ---
    XrunHistory xrunHistory;
    std::optional<XrunSince> xrunSince;
    std::uint64_t xrunSinceSerial = 0; ///< sube cada vez que cambia `since` (para no fijarlo dos veces en un paso)
    std::unique_ptr<XrunDiskLog> xrunDiskLog;
    std::vector<std::string> xrunLogLines; ///< líneas por escribir en el próximo lote
    std::vector<XrunCut> xrunScratch;
    /// WS-153 (QA): máximo visto de AudioEngineStatus::lostXruns (monótono aunque un open() deje el estado a cero).
    mutable std::uint64_t xrunLostSeen = 0;
    /// WS-153 (QA): líneas del registro en disco que no se pudieron escribir (XrunDiskLog::append() == false).
    std::uint64_t xrunLogLinesNotWritten = 0;

    void noteXrunLost(std::uint64_t value) const
    {
        xrunLostSeen = std::max(xrunLostSeen, value);
    }
    std::chrono::steady_clock::time_point hostStart = std::chrono::steady_clock::now();

    /// Reloj del motor (`pong.clockMs`) o, sin él, ms desde que se creó el host.
    std::uint64_t engineMs() const
    {
        if (options.engineClockMs)
            return options.engineClockMs();
        return static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - hostStart)
                .count());
    }

    static std::int64_t wallNowMs()
    {
        return static_cast<std::int64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
                .count());
    }

    void addXrunEntry(XrunEntry entry)
    {
        entry.seq = xrunHistory.add(entry);
        xrunLogLines.push_back(xrunLogLine(entry));
        stateDirty = true;
    }

    /// Recoge los cortes clasificados del motor (nunca con un trabajo del hilo de dispositivos en curso).
    void pullXrunCuts()
    {
        if (!audio || job || shutDown)
            return;
        xrunScratch.clear();
        if (audio->takeXrunCuts(xrunScratch) == 0)
            return;
        const auto nowNs =
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
                .count();
        const auto nowMs = engineMs();
        for (const auto& cut : xrunScratch)
        {
            XrunEntry entry;
            entry.kind = XrunEntryKind::Cut;
            entry.cut = cut;
            entry.wallTimeMs = cut.wallTimeMs;
            if (options.topProcesses) // WS-159: en main, al registrar el corte; vacío sin monitor de procesos activo
                entry.topProcesses = options.topProcesses();
            const auto agoMs = std::max<std::int64_t>(0, (nowNs - cut.monotonicNs) / 1'000'000);
            entry.atMs = nowMs > static_cast<std::uint64_t>(agoMs) ? nowMs - static_cast<std::uint64_t>(agoMs) : 0;
            addXrunEntry(std::move(entry));
            if (options.cutAdded) // WS-260 (e4): main; el corte recién añadido, ya con `seq` y procesos
                if (const XrunEntry* added = xrunHistory.lastCut())
                    options.cutAdded(*added);
        }
    }

    /// Marca de dispositivo (abierto, perdido o recuperado) con lo que publica el motor.
    // --- WS-153: `since` y los contadores de cortes se publican siempre juntos
    // ---------------------------------------- runtime() publica `since`, `last`/`lastSeq` del historial y los
    // contadores de publishedStatus. Quien cambia uno (reinicio, recogida de cortes, apertura) deja los otros al día en
    // el mismo paso, sin esperar al refresco de pump().

    /// Los contadores de cortes de `from` (en bruto y clasificados); el resto del estado no se toca.
    static void copyXrunCounters(AudioEngineStatus& to, const AudioEngineStatus& from) noexcept
    {
        to.driverXruns = from.driverXruns;
        to.overruns = from.overruns;
        to.callbackGaps = from.callbackGaps;
        to.peakGapNs = from.peakGapNs;
        to.peakCallbackNs = from.peakCallbackNs;
        to.overloads = from.overloads;
        to.lateCallbacks = from.lateCallbacks;
        to.driverCuts = from.driverCuts;
        to.startupXruns = from.startupXruns;
        to.interruptions = from.interruptions;
    }

    /// ¿Bajó algún contador? Sólo pasa cuando el motor los pone a cero.
    static bool xrunCountersWentDown(const AudioEngineStatus& before, const AudioEngineStatus& after) noexcept
    {
        return after.overloads < before.overloads || after.lateCallbacks < before.lateCallbacks ||
               after.driverCuts < before.driverCuts || after.startupXruns < before.startupXruns ||
               after.interruptions < before.interruptions || after.overruns < before.overruns ||
               after.callbackGaps < before.callbackGaps || after.driverXruns < before.driverXruns;
    }

    void setXrunSince(XrunSince since)
    {
        xrunSince = std::move(since);
        ++xrunSinceSerial;
        stateDirty = true;
    }

    /// `engine` va a sustituir a publishedStatus. Si el motor puso sus contadores a cero por su cuenta (un open() que
    /// falló, un reintento tras perder el dispositivo, el panel del driver) y nadie fijó `since` desde `serialBefore`,
    /// `since` pasa a ahora con motivo "open": contadores y `since` siguen juntos.
    void adoptEngineCounters(const AudioEngineStatus& engine, std::uint64_t serialBefore)
    {
        if (xrunSinceSerial == serialBefore && xrunCountersWentDown(publishedStatus, engine))
            setXrunSince(XrunSince{engineMs(), wallNowMs(), "open"});
    }

    /// Contadores publicados al día tras recoger cortes o reiniciar fuera del refresco de pump(). `sinceSet`: quien
    /// llama acaba de fijar `since` (audio.resetXruns); si no, un reinicio del propio motor lo fija aquí.
    void syncXrunCounters(bool sinceSet)
    {
        if (!audio || job || shutDown)
            return;
        const auto fresh = audio->status();
        noteXrunLost(fresh.lostXruns);
        if (!sinceSet)
            adoptEngineCounters(fresh, xrunSinceSerial);
        copyXrunCounters(publishedStatus, fresh);
        gate->status = publishedStatus;
        stateDirty = true;
    }

    void markDevice(XrunEntryKind kind, const AudioEngineStatus& status, std::string reason = {},
                    std::string reasonCause = {})
    {
        XrunEntry entry;
        entry.kind = kind;
        entry.atMs = engineMs();
        entry.wallTimeMs = wallNowMs();
        entry.backend = status.backend;
        entry.device = status.deviceName;
        entry.sampleRate = status.sampleRate;
        entry.bufferSize = status.bufferSize;
        entry.reason = std::move(reason);
        entry.reasonCause = std::move(reasonCause); // fase 4: la misma causa que `lastError`
        if (kind != XrunEntryKind::DeviceLost)      // abrir y recuperar ponen los contadores del motor a cero
            setXrunSince(XrunSince{entry.atMs, entry.wallTimeMs,
                                   kind == XrunEntryKind::DeviceOpened ? "open" : "deviceRestored"});
        addXrunEntry(std::move(entry));
    }

    void flushXrunLog()
    {
        // Un fallo de disco no para el audio ni el estado, pero se cuenta (sale en el informe de diagnóstico).
        if (xrunDiskLog && !xrunLogLines.empty() && !xrunDiskLog->append(xrunLogLines))
            xrunLogLinesNotWritten += xrunLogLines.size();
        xrunLogLines.clear();
    }
};

//======================================================================================================================

AudioHost::AudioHost(AudioHostOptions options, PluginCatalog& catalog)
    : impl_(std::make_unique<Impl>(std::move(options), catalog))
{
}

AudioHost::~AudioHost() = default;

AudioEngine& AudioHost::engine() noexcept
{
    return *impl_->audio;
}

std::unique_ptr<AudioEngine> AudioHost::borrowEngine()
{
    return std::make_unique<BorrowedAudioEngine>(*impl_->audio, impl_->gate);
}

AudioGraph& AudioHost::graph() noexcept
{
    return *impl_->graph;
}

void AudioHost::begin(SessionModel& session)
{
    (void)session;
    impl_->loading = true;
    impl_->stateDirty = true;
}

void AudioHost::replaceSession(SessionModel& session, std::span<const ChannelId> soloed)
{
    auto& d = *impl_;
    // WS-264 (a, ronda 2): la sesión nueva ya es la del modelo (EngineImpl la puso antes de llamar). Si algo lanza, la
    // carga termina hacia delante: se retira todo (dropAllAfterException), se sigue con el dispositivo y el pump
    // siguiente reconcilia el grafo entero con la sesión nueva. La excepción se relanza al final para que EngineImpl la
    // anote; la orden contesta `ok` igual (la carga ocurrió).
    std::exception_ptr failure;
    try
    {
        d.editors->closeAll();
        d.graph->clearInputListen(); // WS-219 (ADR-0018): la sesión nueva reutiliza ids (ch1…); nadie escucha en ella
        d.listenBypass.clear();      // WS-220 (a): ídem con «Escuchar sin plugin» (pl1…)
        (void)d.graph->commit(GraphDescription{}); // nada en la descripción: todas las instancias se pueden retirar
        for (auto& [id, entry] : d.instances)
            if (entry.status == InstanceStatus::Ready)
                d.retire(id);
        d.instances.clear();
        d.rejected.clear();
        d.lastRecalled.reset();
        d.loading = false;
        d.soloedNow.assign(soloed.begin(), soloed.end());
        // La sesión nueva reutiliza ids (ch1, pl1…): todo se vuelve a empujar al grafo.
        d.pushedChannels.clear();
        d.pushedStages.clear(); // WS-211
        d.pushedSends.clear();
        d.pushedBypass.clear();
        // WS-252: el commit vacío de arriba quitó el bus de escucha y sus tomas sin su rampa de cierre (a2): se callan
        // y no vuelven a describirse hasta que se destruya su bloque de control (la sesión nueva reutiliza los ids
        // ch1…).
        for (const auto id : d.openTaps)
        {
            d.graph->setSendControl({listenTapId(ChannelId{id}), 0.0f, true});
            d.retiredTaps[id] = d.graph->committer().generation();
        }
        for (const auto& [id, since] : d.closingTaps)
            d.retiredTaps[id] = d.graph->committer().generation();
        d.openTaps.clear();
        d.closingTaps.clear();
        d.targetListen = {};
        d.appliedListen = {};
        const auto reconciled = d.reconcile(session, Impl::Mode::Tolerant, -1);
        d.sessionChanged = d.sessionChanged || reconciled.modelChanged;
        d.syncControls(session, soloed, false);
    }
    catch (...)
    {
        failure = std::current_exception();
        d.dropAllAfterException();
    }
    try
    {
        if (d.options.openDevice)
        {
            const auto setup = d.setupFromSession(session);
            const bool sameDevice = setup.backend == d.wanted.backend && setup.inputDevice == d.wanted.inputDevice &&
                                    setup.outputDevice == d.wanted.outputDevice &&
                                    setup.sampleRate == d.wanted.sampleRate && setup.bufferSize == d.wanted.bufferSize;
            if (!sameDevice || d.devicePhase == Impl::DevicePhase::Failed || d.devicePhase == Impl::DevicePhase::Closed)
                d.requestOpen(setup, false, false);
        }
    }
    catch (...)
    {
        if (!failure)
            failure = std::current_exception();
    }
    if (failure)
        std::rethrow_exception(failure);
}

// WS-264 (a, capa 2): contrato exacto con excepciones (AudioHost.h, «modifica `session` sólo si sale bien», vale para
// las órdenes de estructura). Una excepción que escape de la capa 1 (un fallo del host, std::bad_alloc) sale de aquí
// después de reparar el invariante «el audio es igual que el modelo»: en un control o un recall el modelo puede quedar
// con la orden aplicada (el editor de sesión la aplica entera antes de llamar al plugin) y el audio se iguala a él; en
// una orden de estructura la sesión no cambió (copia) y el pump siguiente reconcilia. Qué se contesta lo decide
// EngineImpl.
EditOutcome AudioHost::applyEdit(SessionModel& session, const Command& command, ChangeSource source,
                                 std::span<const ChannelId> soloed)
{
    auto& d = *impl_;
    d.soloedNow.assign(soloed.begin(), soloed.end());
    const bool structural = isStructuralCommand(command);
    bool applied = false; // el editor de sesión ya aplicó la orden al modelo vivo
    try
    {
        d.flushParamUpdates(session); // snapshot.save/update leen los valores reales
        if (structural)
        {
            auto outcome = applyStructural(
                session,
                [&](SessionModel& candidate)
                {
                    SessionEditor editor(candidate, d.options.limits);
                    return editor.apply(command);
                },
                soloed);
            if (outcome.ok() && std::holds_alternative<PluginLoad>(command))
            {
                // WS-264 (a, ronda 2, H3): la carga ya se aplicó (punto de no retorno): si anotarla lanza, el
                // `result` sigue `ok`, sin `latencySamples` (nunca `internal`: un reintento cargaría otro plugin).
                std::string plain;
                try
                {
                    plain = outcome.data;
                    d.annotatePluginLoad(session, outcome); // WS-048 (a)
                }
                catch (...)
                {
                    if (!plain.empty())
                        outcome.data = std::move(plain);
                }
            }
            return outcome;
        }
        // WS-112: recall por diferencias: qué tiene ya su valor, antes de que el editor de sesión reescriba el modelo.
        std::optional<Impl::RecallBaseline> baseline;
        if (const auto* recall = std::get_if<SnapshotRecall>(&command))
            baseline = d.recallBaseline(session, recall->snapshotId);
        SessionEditor editor(session, d.options.limits);
        auto outcome = editor.apply(command);
        if (!outcome.handled || !outcome.ok())
            return outcome;
        applied = true;
        if (const auto* set = std::get_if<ParamSet>(&command))
            d.applyParam(session, set->nodeId, set->paramId, source);
        else if (const auto* recall = std::get_if<SnapshotRecall>(&command))
            d.recallSnapshot(session, recall->snapshotId, soloed, std::nullopt, baseline ? &*baseline : nullptr);
        d.syncControls(session, soloed, false);
        d.stateDirty = true;
        return outcome;
    }
    catch (...)
    {
        if (!structural) // la de estructura ya se reparó en applyStructural()
        {
            const auto* recall = std::get_if<SnapshotRecall>(&command);
            d.repairAfterException(session, soloed,
                                   recall != nullptr && applied ? std::optional(recall->snapshotId) : std::nullopt);
        }
        throw;
    }
}

// WS-264 (a, ronda 2, H3): el punto de no retorno de applyStructural es un `move` que no puede lanzar.
static_assert(std::is_nothrow_move_assignable_v<SessionModel>, "session = std::move(candidate) no debe lanzar");

EditOutcome AudioHost::applyStructural(SessionModel& session, const std::function<EditOutcome(SessionModel&)>& edit,
                                       std::span<const ChannelId> soloed)
{
    auto& d = *impl_;
    d.soloedNow.assign(soloed.begin(), soloed.end());
    try
    {
        SessionModel candidate = session;
        auto outcome = edit(candidate);
        if (!outcome.handled || !outcome.ok())
            return outcome;
        d.syncControls(candidate, soloed, true); // canales, envíos y plugins nuevos empiezan en su nivel
        const auto reconciled = d.reconcile(candidate, Impl::Mode::Strict, -1);
        if (reconciled.error)
        {
            d.syncControls(session, soloed, false);
            outcome.error = reconciled.error;
            outcome.data.clear();
            return outcome;
        }
        // WS-264 (a, ronda 2, H3): todo lo que puede lanzar va antes del punto de no retorno; el `move` (sin
        // excepciones) es lo último, así que una excepción siempre deja la sesión sin cambiar y una orden aplicada
        // nunca lanza.
        d.syncControls(candidate, soloed, false);
        d.checkDeviceChannels(candidate);
        d.stateDirty = true;
        session = std::move(candidate);
        return outcome;
    }
    catch (...)
    {
        // WS-264 (a, capa 2): la sesión no cambió (se editaba una copia); el grafo y las instancias pudieron quedar a
        // medias con la candidata. El pump siguiente los reconcilia con la sesión real y reenvía todos los controles.
        d.needsReconcile = true;
        d.pushedChannels.clear();
        d.pushedStages.clear();
        d.pushedSends.clear();
        d.pushedBypass.clear();
        d.stateDirty = true;
        throw;
    }
}

void AudioHost::setListenBypass(std::span<const PluginId> listening, const SessionModel& session,
                                std::span<const ChannelId> soloed)
{
    auto& d = *impl_;
    d.listenBypass.clear();
    for (const auto id : listening)
        d.listenBypass.push_back(id.value);
    d.syncControls(session, soloed, false);
}

void AudioHost::syncControls(const SessionModel& session, std::span<const ChannelId> soloed)
{
    impl_->syncControls(session, soloed, false);
}

void AudioHost::gesture(PluginId plugin, ParamId param, GesturePhase phase)
{
    impl_->thumbnailSchedule.clientGesture(plugin, param, phase, impl_->options.clock()); // WS-086 (b)
    if (PluginInstance* instance = impl_->graph->findPlugin(plugin))
        if (const auto index = instance->parameters().find(param))
            impl_->guardPlugin( // WS-264 (a): código del envoltorio, por la barrera; aviso sin `reason` (ronda 2, H2)
                plugin, nullptr, kGestureNotPassed,
                [&] { instance->parameters().gesture(*index, phase, ChangeSource::Client); }, [] {});
}

void AudioHost::flushParamUpdates(SessionModel& session)
{
    impl_->flushParamUpdates(session);
}

StateCaptureResult AudioHost::captureStates(SessionModel& session, std::span<const PluginId> plugins)
{
    return impl_->captureStates(session, plugins);
}

StateCaptureResult AudioHost::captureAllStates(SessionModel& session)
{
    std::vector<PluginId> all;
    for (const auto& [id, entry] : impl_->instances)
        if (entry.status == InstanceStatus::Ready)
            all.push_back(PluginId{id});
    return impl_->captureStates(session, all);
}

std::optional<PluginState> AudioHost::probeState(PluginId plugin)
{
    auto& d = *impl_;
    const auto entry = d.instances.find(plugin.value);
    if (entry == d.instances.end() || entry->second.status != InstanceStatus::Ready)
        return std::nullopt;
    PluginInstance* instance = d.graph->findPlugin(plugin);
    if (instance == nullptr)
        return std::nullopt;
    try
    {
        auto state = instance->getState();
        if (state && !state->data.empty())
            return state;
    }
    catch (...) // como captureStates (WS-101): una excepción del plugin es «no entregó su estado»
    {
    }
    return std::nullopt;
}

std::vector<PluginId> AudioHost::openEditors() const
{
    std::vector<PluginId> open;
    for (const auto& [id, state] : impl_->editorStates)
        if (state.visibility != EditorVisibility::Closed)
            open.push_back(PluginId{id});
    return open;
}

void AudioHost::catalogChanged()
{
    impl_->needsReconcile = true;
}

EditOutcome AudioHost::editorCommand(const Command& command, const SessionModel& session, bool localClient)
{
    auto& d = *impl_;
    plugins_detail::EditorCommandContext context;
    context.nodeExists = [&](PluginId id) { return findPlugin(session, id) != nullptr; };
    context.hasEditor = [&](PluginId id)
    {
        PluginInstance* instance = d.graph->findPlugin(id);
        return instance != nullptr && d.pluginHasEditor(id, *instance, findPlugin(session, id)); // WS-264 (a)
    };
#if defined(_WIN32)
    if (localClient) // WS-086 (b): `window` (HWND) sólo para la UI local y sólo en Windows (ADR-0009 anexo B)
        context.windowHandle = [&](PluginId id)
        { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(d.editors->nativeWindowHandle(id))); };
#elif defined(__APPLE__)
    if (localClient) // WS-242: en macOS, el número de ventana (global en el servidor de ventanas), no el NSView*
        context.windowHandle = [&](PluginId id)
        { return macwin::windowNumberForView(d.editors->nativeWindowHandle(id)); };
#else
    (void)localClient;
#endif
    context.ownerAllowed = localClient; // WS-123: `ownerWindow` sólo de la UI local (fuera de Windows se ignora igual)
    const auto applied = plugins_detail::applyEditorCommand(*d.editors, command, context);
    EditOutcome outcome;
    outcome.handled = applied.handled;
    outcome.error = applied.error;
    outcome.data = applied.data;
    d.stateDirty = true;
    return outcome;
}

// --- WS-086 (b) ---
void AudioHost::requestThumbnail(const PluginThumbnail& request, const SessionModel& session,
                                 std::function<void(EditOutcome)> done)
{
    impl_->requestThumbnail(request, session, std::move(done));
}

void AudioHost::commitThumbnails()
{
    auto& d = *impl_;
    d.publishedLive = d.thumbnails->liveIndex();
    d.publishedCatalog = d.thumbnails->catalogIndex();
    d.thumbnailsDirty = false;
}

std::optional<plugins_detail::ThumbnailMeta> AudioHost::catalogThumbnail(PluginFormatId format,
                                                                         std::string_view uid) const
{
    return impl_->thumbnails->catalog(format, uid);
}

std::vector<EditorMeasureRecord> AudioHost::editorMeasurements() const
{
    return impl_->editorMeasurements;
}

ThumbnailCaptureStats AudioHost::thumbnailStats() const
{
    auto stats = impl_->captureStats;
    stats.store = impl_->thumbnails->stats();
    return stats;
}

bool AudioHost::waitThumbnails(std::chrono::milliseconds timeout)
{
    return impl_->thumbnails->waitIdle(timeout);
}
// --- fin WS-086 (b) ---

void AudioHost::requestDevice(const AudioDeviceSetup& setup, std::function<void(std::optional<ErrorInfo>)> done)
{
    auto& d = *impl_;
    if (d.job) // WS-060 (b): espera al open() en curso con su propio result
        d.queuedWaiters.push_back(std::move(done));
    else
        d.waiters.push_back(std::move(done));
    const bool explicitChannels = !setup.inputChannels.empty() || !setup.outputChannels.empty();
    d.requestOpen(setup, explicitChannels, true);
}

bool AudioHost::resetXruns()
{
    auto& d = *impl_;
    if (d.devicePhase != Impl::DevicePhase::Open)
        return false;
    d.pullXrunCuts(); // WS-153: lo ocurrido antes del reinicio queda antes de su marca
    d.audio->resetCounters();
    // WS-153: el historial no se borra: la marca dice desde dónde cuenta la medida nueva.
    XrunEntry mark;
    mark.kind = XrunEntryKind::Reset;
    mark.atMs = d.engineMs();
    mark.wallTimeMs = Impl::wallNowMs();
    mark.reason = "user";
    d.setXrunSince(XrunSince{mark.atMs, mark.wallTimeMs, "user"});
    d.addXrunEntry(std::move(mark));
    // WS-153: los contadores publicados pasan a cero en este mismo paso. Antes esperaban al refresco de pump() y el
    // estado podía salir con `since` = ahora y los cortes de antes («3 cortes desde ahora»).
    d.syncXrunCounters(true);
    d.flushXrunLog();
    d.statusDirty = true;
    return true;
}

XrunHistory::Slice AudioHost::xrunLog(std::uint64_t sinceSeq)
{
    impl_->pullXrunCuts();          // WS-153: con lo que el motor ya clasificó (sin esperar al refresco del estado)
    impl_->syncXrunCounters(false); // y los contadores publicados con ellos (`last` nunca por delante del total)
    impl_->flushXrunLog();
    return impl_->xrunHistory.since(sinceSeq);
}

std::vector<XrunEntry> AudioHost::recentXruns(std::size_t count) const
{
    return impl_->xrunHistory.latest(count); // WS-153
}

std::optional<XrunSince> AudioHost::xrunSince() const
{
    return impl_->xrunSince; // WS-153
}

std::uint64_t AudioHost::xrunLostEvents() const
{
    // WS-153 (QA): monótono desde que arrancó el motor. Del motor si no hay un open() en curso; si lo hay (o el motor
    // ya no está), el máximo visto, que no baja aunque el estado publicado durante la reapertura vaya a cero.
    const auto& d = *impl_;
    if (d.audio && !d.job && !d.shutDown)
        d.noteXrunLost(d.audio->status().lostXruns);
    return d.xrunLostSeen;
}

std::uint64_t AudioHost::xrunLogLinesNotWritten() const
{
    return impl_->xrunLogLinesNotWritten; // WS-153 (QA)
}

// --- WS-050 (a) ---
void AudioHost::setPanic(bool on)
{
    impl_->graph->setPanic(on);
}
// --- fin WS-050 (a) ---

// --- WS-211 ---
void AudioHost::setStageMeters(bool on)
{
    impl_->graph->setStageMeters(on);
}

bool AudioHost::stageMeters() const
{
    return impl_->graph->stageMeters();
}
// --- fin WS-211 ---

// --- WS-219 (ADR-0018) ---
void AudioHost::setInputListen(ChannelId channel, bool on)
{
    impl_->graph->setInputListen(channel, on);
}

void AudioHost::clearInputListen()
{
    impl_->graph->clearInputListen();
}

InputListenKind AudioHost::inputListenKind(ChannelId channel) const
{
    return impl_->graph->inputListenKind(channel);
}
// --- fin WS-219 ---

// --- WS-252 (parte a): bus de escucha ---
void AudioHost::setListen(const ListenConfig& config)
{
    auto& d = *impl_;
    if (config == d.listen)
        return;
    if (config.outputs != d.listen.outputs)
        d.listenOutputsEdited = true; // WS-257: la causa de un `solo.cleared` posterior (no el nivel ni el punto)
    d.listen = config;
    // El trim del bus de escucha (control, sin recompilar; vale aunque aún no esté descrito). WS-252 (b, condición 1 de
    // la QA): si el bus sólo se está apagando (escucha quitada, otras salidas o sólo tomas que se cierran), su nivel y
    // su punto no se mueven hasta que termina: el nivel de fábrica de un ListenConfig{} no llega a los auriculares.
    d.pushListenLevel();
    d.stateDirty = true; // el pump() siguiente reevalúa la disponibilidad y, si hace falta, describe la escucha
}

const ListenConfig& AudioHost::listen() const noexcept
{
    return impl_->listen;
}

ListenStatus AudioHost::listenStatus() const
{
    return impl_->listenStatusNow;
}

SoloRouting AudioHost::soloRouting() const
{
    return impl_->listenStatusNow.state == ListenState::Ok ? SoloRouting::Listen : SoloRouting::InPlace;
}
// --- fin WS-252 ---

// --- WS-054 ---
EditOutcome AudioHost::startLoopback(const AudioLoopbackStart& request)
{
    return impl_->startLoopback(request);
}

bool AudioHost::cancelLoopback()
{
    return impl_->cancelLoopback();
}
// --- fin WS-054 ---

AudioPumpResult AudioHost::pump(SessionModel& session, std::span<const ChannelId> soloed)
{
    try
    {
        return impl_->pump(session, soloed);
    }
    catch (...)
    {
        // WS-264 (b): la etapa de audio de Engine::pump() lanzó (lo anota la red por etapa de EngineImpl). La vuelta
        // pudo quedar a medias: el pump siguiente reconcilia grafo e instancias con la sesión y reenvía todos los
        // controles. Sin línea en pendingLog: si fallara en cada vuelta crecería sin límite (sólo sale con un pump que
        // termina).
        auto& d = *impl_;
        d.needsReconcile = true;
        d.pushedChannels.clear();
        d.pushedStages.clear();
        d.pushedSends.clear();
        d.pushedBypass.clear();
        d.stateDirty = true;
        throw;
    }
}

AudioRuntime AudioHost::runtime() const
{
    return impl_->runtime();
}

InstanceStatus AudioHost::instanceStatus(PluginId plugin) const
{
    const auto it = impl_->instances.find(plugin.value);
    return it == impl_->instances.end() ? InstanceStatus::None : it->second.status;
}

std::uint64_t AudioHost::recallRetries() const noexcept
{
    return impl_->recallRetries;
}

RecallStats AudioHost::recallStats() const noexcept
{
    return impl_->recallStats; // WS-112
}

void AudioHost::shutdown()
{
    impl_->shutdown();
}

std::size_t liveAudioHostDeviceThreads() noexcept
{
    return gLiveDeviceThreads.load(std::memory_order_relaxed);
}
} // namespace backlinedsp
