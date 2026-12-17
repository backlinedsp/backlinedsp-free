// Implementación JUCE de AudioEngine (WS-010). Único archivo de core/src/audio que toca el driver por JUCE
// (AsioProbe.cpp consulta drivers ASIO sin JUCE): juce::AudioDeviceManager se usa sólo como registro de tipos (como
// ws-spike-host: no abre dispositivos por defecto ni carga drivers ASIO que no se piden) y el dispositivo se abre
// directamente con AudioIODeviceType::createDevice(). El cuerpo del callback vive en AudioCallbackCore, sin JUCE. Hilos
// (ADR-0005): todo lo público en main; el callback en audio; audioDeviceError en el hilo del driver; el temporizador de
// main vacía la cola de eventos, vigila el stream y reintenta tras DeviceLost.
//
// WS-022: listar y describir pasan por DeviceCatalog (serializado con enumerationMutex(), de proceso) y las sondas
// asíncronas por DeviceProber (hilo de dispositivos con COM STA). ASIO se describe con AsioProbe, sin createBuffers ni
// start: nunca se destruye un juce::ASIOAudioIODevice al que no se le haya llamado a open() (ver AsioProbe.h).
// Riesgo residual conocido: los tipos WASAPI/DirectSound de JUCE reescanean solos en el hilo de mensajes al conectar
// o quitar un dispositivo (DeviceChangeDetector, 500 ms después del aviso) y ese reescaneo no toma el candado; si
// coincide con una sonda que lee la lista del mismo tipo en el hilo de dispositivos hay una carrera de datos.
//
// WS-060 (b): open() y close() pueden llamarse desde el hilo de dispositivos del AudioHost. Las dos toman el candado
// de enumeración entero y el temporizador de main lo intenta con try_lock y se salta la vuelta si está ocupado, así
// nunca corre a la vez que un open()/close() de otro hilo. Quien llama desde otro hilo suelta antes el renderer y el
// listener (prepareToRender y los avisos siempre en main) y no toca el motor hasta que vuelve (AudioHost.cpp).

#include "audio/AsioProbe.h"
#include "audio/AudioCallbackCore.h"
#include "audio/CadenceProbe.h"
#include "audio/DeviceCatalog.h"
#include "audio/DeviceFault.h" // WS-334 (3a)
#include "audio/DeviceProber.h"
#include "audio/EngineDiagnostics.h"
#include "audio/EngineStateMachine.h"
#include "audio/ErrorMailbox.h"
#include "audio/XrunTracker.h" // WS-153
#include "backlinedsp/audio/AudioEngine.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace backlinedsp
{
namespace audio_detail
{
namespace
{
/// Periodo del temporizador de main: vacía eventos del audio, recoge errores del driver, vigila el stream y reintenta.
constexpr int kEnginePumpIntervalMs = 50;
/// Espera entre reintentos de apertura tras DeviceLost.
constexpr int kDeviceRetryIntervalMs = 1000;
/// WS-271 (a3, H3): tope de la espera creciente cuando el propio reintento lanza una y otra vez.
constexpr int kMaxDeviceRetryIntervalMs = 30000;

double msSince(std::int64_t startNs) noexcept
{
    return static_cast<double>(steadyClockNs() - startNs) / 1.0e6;
}

void sleepMs(int milliseconds)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

juce::String toJuce(const std::string& utf8)
{
    return juce::String::fromUTF8(utf8.c_str(), static_cast<int>(utf8.size()));
}

/// Máscara de canales a partir de canales físicos desde 1. Vacío = los dos primeros (WS-022; antes, todos: la Realtek
/// anuncia 64 salidas en WASAPI compartido y no abría). Rellena `error` si alguno no existe.
juce::BigInteger channelMask(const std::vector<int>& oneBased, int available, bool input, DeviceFault& error)
{
    juce::BigInteger mask;
    if (oneBased.empty())
    {
        for (const int ch : defaultChannels(static_cast<std::size_t>(std::max(0, available))))
            mask.setBit(ch - 1);
        return mask;
    }
    for (const int ch : oneBased)
    {
        if (ch < 1 || ch > available)
        {
            error = DeviceFault::of(engine_texts::causeDeviceNoChannel(input, ch, static_cast<int>(available)));
            return {};
        }
        mask.setBit(ch - 1);
    }
    return mask;
}

/// Canales físicos activos (desde 0) en orden ascendente: el orden en que JUCE los compacta en el callback.
std::vector<int> activeChannels(const juce::BigInteger& mask, int available)
{
    std::vector<int> result;
    for (int ch = 0; ch < available; ++ch)
        if (mask[ch])
            result.push_back(ch);
    return result;
}

/// ¿Están los canales pedidos (desde 1) dentro de `available`? Rellena `error` como channelMask().
bool channelsExist(const std::vector<int>& oneBased, std::size_t available, bool input, DeviceFault& error)
{
    for (const int ch : oneBased)
        if (ch < 1 || static_cast<std::size_t>(ch) > available)
        {
            error = DeviceFault::of(engine_texts::causeDeviceNoChannel(input, ch, static_cast<int>(available)));
            return false;
        }
    return true;
}

bool isAsioType(const juce::AudioIODeviceType& type)
{
    return type.getTypeName() == "ASIO";
}

/// Lo que ofrece un dispositivo JUCE (creado o abierto) para AudioDeviceDescription.
void readDeviceCapabilities(juce::AudioIODevice& device, bool withInputs, bool withOutputs, AudioDeviceDescription& d)
{
    if (withInputs)
        for (const auto& channel : device.getInputChannelNames())
            d.inputNames.push_back(channel.toStdString());
    if (withOutputs)
        for (const auto& channel : device.getOutputChannelNames())
            d.outputNames.push_back(channel.toStdString());
    for (const double rate : device.getAvailableSampleRates())
        d.sampleRates.push_back(rate);
    for (const int size : device.getAvailableBufferSizes())
        d.bufferSizes.push_back(size);
    d.defaultBufferSize = device.getDefaultBufferSize();
    d.defaultSampleRate = pickDefaultSampleRate(d.sampleRates);
}

/// DeviceBackend sobre un juce::AudioIODeviceType (WS-022). ASIO se describe con AsioProbe; el resto creando el objeto
/// de dispositivo, que no abre el stream (WASAPI exclusivo sólo pregunta formatos con IsFormatSupported).
class JuceTypeBackend final : public DeviceBackend
{
public:
    explicit JuceTypeBackend(juce::AudioIODeviceType& type) : type_(type), asio_(isAsioType(type))
    {
    }

    std::string name() const override
    {
        return type_.getTypeName().toStdString();
    }

    AudioBackendDevices scan() override
    {
        const std::lock_guard<std::mutex> lock(listsMutex_);
        type_.scanForDevices();
        return readNames();
    }

    AudioBackendDevices peek() const override
    {
        // Candado corto de las listas: peek() se usa desde main mientras el hilo de sondas tiene el de enumeración, y
        // ese hilo reescanea (escribe las listas) al empezar cada descripción.
        const std::lock_guard<std::mutex> lock(listsMutex_);
        return readNames();
    }

    AudioDeviceDescription describe(const std::string& input, const std::string& output) override
    {
        if (asio_)
            return describeAsioDriver(!output.empty() ? output : input);
        AudioDeviceDescription d;
        const auto t0 = steadyClockNs();
        std::unique_ptr<juce::AudioIODevice> device(type_.createDevice(toJuce(output), toJuce(input)));
        if (device == nullptr)
        {
            d.error = engine_texts::causeMessage(engine_texts::causeDeviceCreateFailed());
            d.errorCause = engine_texts::causeToText(engine_texts::causeDeviceCreateFailed());
            return d;
        }
        d.method = DescribeMethod::DeviceObject;
        readDeviceCapabilities(*device, !input.empty(), !output.empty(), d);
        device.reset();
        d.elapsedMs = msSince(t0);
        return d;
    }

private:
    AudioBackendDevices readNames() const
    {
        AudioBackendDevices names;
        names.backend = name();
        names.separateInputsAndOutputs = type_.hasSeparateInputsAndOutputs();
        for (const auto& device : type_.getDeviceNames(true))
            names.inputs.push_back(device.toStdString());
        for (const auto& device : type_.getDeviceNames(false))
            names.outputs.push_back(device.toStdString());
        // ASIO no tiene dispositivo del sistema (JUCE elegiría ASIO4ALL): sin defectos, resolveDevices() cae al
        // backend del sistema.
        if (!asio_)
        {
            const int in = type_.getDefaultDeviceIndex(true);
            const int out = type_.getDefaultDeviceIndex(false);
            if (in >= 0 && in < static_cast<int>(names.inputs.size()))
                names.defaultInput = names.inputs[static_cast<std::size_t>(in)];
            if (out >= 0 && out < static_cast<int>(names.outputs.size()))
                names.defaultOutput = names.outputs[static_cast<std::size_t>(out)];
        }
        return names;
    }

    juce::AudioIODeviceType& type_;
    bool asio_;
    mutable std::mutex listsMutex_; ///< scan() frente a peek(), entre main y el hilo de sondas
};

bool sameSpec(const RenderSpec& a, const RenderSpec& b) noexcept
{
    return a.sampleRate == b.sampleRate && a.maxBlockSize == b.maxBlockSize && a.numInputs == b.numInputs &&
           a.numOutputs == b.numOutputs;
}

std::uint64_t xrunsSince(int current, int reference) noexcept
{
    return current > reference ? static_cast<std::uint64_t>(current - reference) : 0;
}
} // namespace

class JuceAudioEngine final : public AudioEngine,
                              public EngineDiagnosticsSource,
                              private juce::AudioIODeviceCallback,
                              private juce::AudioIODeviceType::Listener,
                              private juce::Timer
{
public:
    JuceAudioEngine() = default;

    ~JuceAudioEngine() override
    {
        prober_.reset(); // espera a la sonda en curso: ninguna describe sobre un motor a medio destruir
        close();
        for (auto* type : listenedTypes_)
            type->removeListener(this);
    }

    // --- AudioEngine ----------------------------------------------------------------------------------------------

    std::vector<std::string> listBackends() override
    {
        ensureBackends();
        return catalog_.backendNames();
    }

    std::vector<AudioDeviceInfo> listDevices(std::string_view backend) override
    {
        ensureBackends();
        return catalog_.listDevices(backend);
    }

    // --- WS-022 ---

    AudioBackendDevices listDeviceNames(std::string_view backend) override
    {
        ensureBackends();
        return catalog_.names(backend);
    }

    AudioDeviceDescription describeDevice(const AudioDeviceSetup& setup) override
    {
        ensureBackends();
        return catalog_.describe(setup);
    }

    ProbeId probeAsync(const AudioDeviceSetup& setup, DeviceProbeCallback callback) override
    {
        ensureBackends(); // los tipos se crean en main, nunca en el hilo de dispositivos
        if (!prober_)
            prober_ = std::make_unique<DeviceProber>([this](const AudioDeviceSetup& s) { return catalog_.describe(s); },
                                                     kProbeTimeoutMs);
        return prober_->start(setup, std::move(callback));
    }

    bool cancelProbe(ProbeId id) override
    {
        return prober_ && prober_->cancel(id);
    }

    std::size_t pumpProbes() override
    {
        return prober_ ? prober_->deliver() : 0;
    }

    OpenResult open(const AudioDeviceSetup& setup) override
    {
        const std::lock_guard<std::recursive_mutex> lock(enumerationMutex()); // WS-060 (b): ver la cabecera
        return openInternal(setup, false);
    }

    void close() override
    {
        const std::lock_guard<std::recursive_mutex> lock(enumerationMutex()); // WS-060 (b)
        stopTimer();
        drainEvents(
            false); // WS-153: lo que quede en la cola pasa al tracker (y, si nadie lo pide, cuenta como perdido)
        stopAndCloseDevice();
        releaseRendererIfPrepared();
        hasSetup_ = false;
        core_.xruns().resetCounters();
        {
            const std::lock_guard<std::mutex> xrunLock(xrunMutex_); // WS-153: cortes reales sin entregar: perdidos
            tracker_.restart(0, XrunTracker::now(), XrunTracker::PendingCuts::CountAsLost);
        }
        base_ = AudioEngineStatus{};
        if (state_.state() != EngineState::Closed)
        {
            setState(EngineState::Closed);
            notifyListener();
        }
    }

    void setRenderer(AudioRenderer* renderer) override
    {
        if (renderer == renderer_)
            return;
        const bool streaming = device_ != nullptr;
        if (streaming)
        {
            stopRequested_.store(true, std::memory_order_release);
            device_->stop(); // JUCE espera a que acabe el bloque en curso
        }
        releaseRendererIfPrepared();
        renderer_ = renderer;
        core_.setRenderer(renderer);
        if (streaming)
        {
            ensureRendererPrepared();
            unexpectedStop_.store(false, std::memory_order_relaxed);
            stopRequested_.store(false, std::memory_order_release);
            device_->start(this);
        }
    }

    AudioEngineStatus status() const override
    {
        auto s = base_;
        s.state = state_.state();
        const auto x = core_.xruns().snapshot();
        s.overruns = x.overruns;
        s.callbackGaps = x.gaps;
        s.cpuLoad = x.cpuLoad;
        s.maxGapNs = x.windowMaxGapNs; // WS-112
        s.maxCallbackNs = x.windowMaxCallbackNs;
        s.peakGapNs = x.maxGapNs;
        s.peakCallbackNs = x.maxCallbackNs;
        if (device_ != nullptr)
            s.driverXruns = xrunsSince(device_->getXRunCount(), driverXrunReference_);
        // WS-153: clasificados (los del callback los cuenta el hilo de audio; los del driver, el tracker en main)
        s.overloads = x.overloads;
        s.lateCallbacks = x.lateCallbacks;
        s.interruptions = x.interruptions;
        const std::lock_guard<std::mutex> xrunLock(xrunMutex_);
        s.driverCuts = tracker_.driverCuts();
        s.startupXruns = x.startupXruns + tracker_.startupDriverXruns();
        // WS-153 (QA): lo que no llegó al historial (cola llena, tope de pendientes, descartado al reabrir)
        s.lostXruns = lostBase_.load(std::memory_order_relaxed) + core_.droppedEvents() + tracker_.lostCuts();
        return s;
    }

    void resetCounters() override
    {
        core_.xruns().resetCounters();
        driverXrunReference_ = device_ != nullptr ? std::max(0, device_->getXRunCount()) : 0;
        base_.driverXruns = 0;
        const std::lock_guard<std::mutex> xrunLock(xrunMutex_); // WS-153
        tracker_.resetCounters();
    }

    // WS-153: vacía la cola del callback (si el candado de enumeración está libre: nunca a la vez que un open() del
    // hilo de dispositivos) y entrega los cortes clasificados.
    std::size_t takeXrunCuts(std::vector<XrunCut>& out) override
    {
        {
            std::unique_lock<std::recursive_mutex> lock(enumerationMutex(), std::try_to_lock);
            if (lock.owns_lock())
                drainEvents(false);
        }
        const std::lock_guard<std::mutex> xrunLock(xrunMutex_);
        tracker_.settle(XrunTracker::now());
        return tracker_.take(out);
    }

    void setListener(AudioEngineListener* listener) override
    {
        listener_ = listener;
    }

    MeterSource& physicalMeters() override
    {
        return core_.meters();
    }

    bool hasControlPanel() const override
    {
        return device_ != nullptr && device_->hasControlPanel();
    }

    void showControlPanel() override
    {
        if (device_ == nullptr || !device_->hasControlPanel())
            return;
        // JUCE devuelve true si el driver se reinició (p. ej. otro buffer en el panel ASIO): se reabre con su buffer.
        if (device_->showControlPanel() && hasSetup_)
        {
            auto setup = setup_;
            if (device_ != nullptr)
                setup.bufferSize = device_->getDefaultBufferSize();
            openInternal(setup, false);
        }
    }

    // --- EngineDiagnosticsSource ----------------------------------------------------------------------------------

    OpenDiagnostics lastOpenDiagnostics() const override
    {
        return lastOpen_;
    }

    EngineRuntimeStats runtimeStats() const override
    {
        EngineRuntimeStats s;
        const auto x = core_.xruns().snapshot();
        s.callbacks = x.callbacks;
        s.samples = x.samples;
        s.blocks = core_.blocksProcessed();
        s.meterPublications = core_.meters().publications();
        s.samplesPerMeterPublication = core_.meters().samplesPerPublication();
        s.eventsDrained = eventsDrained_;
        s.eventsDropped = core_.droppedEvents();
        s.statusNotifications = notifications_;
        s.reopenAttempts = reopenAttempts_;
        s.driverErrors = driverErrors_.posted();
        s.maxGapNs = x.maxGapNs;
        s.maxCallbackNs = x.maxCallbackNs;
        return s;
    }

private:
    // --- juce::AudioIODeviceCallback (audio salvo aboutToStart/stopped, que llegan desde start()/stop() en main) -----

    void audioDeviceIOCallbackWithContext(const float* const* inputs, int numInputs, float* const* outputs,
                                          int numOutputs, int numSamples,
                                          const juce::AudioIODeviceCallbackContext& context) override
    {
        core_.process(inputs, numInputs, outputs, numOutputs, numSamples,
                      context.hostTimeNs != nullptr ? *context.hostTimeNs : 0);
    }

    void audioDeviceAboutToStart(juce::AudioIODevice*) override
    {
        core_.aboutToStart();
    }

    void audioDeviceStopped() override
    {
        // Si no lo pidió main, el driver paró el stream por su cuenta (WASAPI: sesión expirada o dispositivo quitado).
        if (!stopRequested_.load(std::memory_order_acquire))
            unexpectedStop_.store(true, std::memory_order_release);
    }

    void audioDeviceError(const juce::String& message) override
    {
        driverErrors_.post(message.toRawUTF8()); // hilo del driver: buzón atómico, sin locks
    }

    // --- juce::AudioIODeviceType::Listener (main) -------------------------------------------------------------------

    void audioDeviceListChanged() override
    {
        deviceListChanged_.store(true, std::memory_order_release);
    }

    // --- juce::Timer (main) ---------------------------------------------------------------------------------------

    void timerCallback() override
    {
        // WS-060 (b): un open()/close() en el hilo de dispositivos (o una sonda) tiene el candado: esta vuelta no toca
        // nada; la siguiente, a los kEnginePumpIntervalMs. Con el candado tomado aquí, el reintento tras DeviceLost
        // (openInternal en main) lo vuelve a tomar sin esperar: es recursivo.
        std::unique_lock<std::recursive_mutex> lock(enumerationMutex(), std::try_to_lock);
        if (!lock.owns_lock())
            return;
        // WS-271 (a2, D1): la red de este temporizador. Corre fuera de Engine::pump() y de su red por etapa (WS-264 b):
        // sin ella, un fallo del propio motor aquí (std::bad_alloc al reabrir y volver a preparar el grafo; el código
        // del plugin ya va contenido en el grafo, WS-268) terminaría el proceso (JUCE_CATCH_UNHANDLED_EXCEPTIONS = 0,
        // ADR-0003). Va DENTRO del candado: fuera, la recuperación podría cerrar el dispositivo que está abriendo el
        // hilo de dispositivos (WS-060 b). `retrying` dice si lanzó el reintento (openInternal) o el resto.
        bool retrying = false;
        try
        {
            timerRound(retrying);
            // WS-271 (a3, H3): una vuelta sin excepción corta la racha de fallos; el dispositivo sonando, también la
            // del reintento (y con ella la espera creciente).
            timerFailures_ = 0;
            if (state_.state() == EngineState::Running)
                retryFailures_ = 0;
        }
        catch (const std::exception& error)
        {
            recoverFromTimerException(retrying, error.what());
        }
        catch (...)
        {
            recoverFromTimerException(retrying, "excepción desconocida", true);
        }
    }

    /// Una vuelta del temporizador: vacía la cola de eventos, vigila el stream y reintenta tras DeviceLost. `retrying`
    /// pasa a true justo antes del reintento (WS-271 a2: lo usa la recuperación). @thread main, con el candado de
    /// enumeración tomado
    void timerRound(bool& retrying)
    {
        drainEvents(true);
        const auto state = state_.state();

        if (auto message = driverErrors_.take())
        {
            if (state == EngineState::Running)
            {
                handleDeviceLost(DeviceFault::of(engine_texts::causeDeviceDriverError(*message)));
                return;
            }
            base_.lastError = *message; // texto del driver: sin forma
            base_.lastErrorCause.clear();
            notifyListener();
        }
        if (state == EngineState::Running)
        {
            if (deviceListChanged_.load(std::memory_order_acquire) && deviceType_ != nullptr)
                if (const auto listed = trySetupDevicesListed(*deviceType_, false)) // ocupado: en la vuelta siguiente
                {
                    deviceListChanged_.store(false, std::memory_order_release);
                    if (!*listed)
                    {
                        handleDeviceLost(DeviceFault::of(engine_texts::causeDeviceNotListed()));
                        return;
                    }
                }
            if (unexpectedStop_.exchange(false, std::memory_order_acq_rel))
            {
                handleDeviceLost(DeviceFault::of(engine_texts::causeDeviceStreamStopped()));
                return;
            }
            if (device_ != nullptr && !device_->isPlaying())
            {
                handleDeviceLost(DeviceFault::of(engine_texts::causeDeviceStreamEnded()));
                return;
            }
        }
        if (state == EngineState::DeviceLost && hasSetup_ && steadyClockNs() >= nextRetryNs_)
        {
            nextRetryNs_ = steadyClockNs() + std::int64_t{kDeviceRetryIntervalMs} * 1'000'000;
            // Mientras el dispositivo no reaparezca en la lista no se reabre: así el listener no recibe
            // Starting/DeviceLost cada segundo.
            auto* type = findType(setup_.backend);
            // Candado ocupado por una sonda (nullopt): se reintenta en el intervalo siguiente sin parar main.
            if (type == nullptr || !trySetupDevicesListed(*type, true).value_or(false))
                return;
            ++reopenAttempts_;
            const auto setup = setup_;
            retrying = true;
            openInternal(setup, true);
        }
    }

    /// WS-271 (a2, D1): algo lanzó dentro de una vuelta del temporizador, con el candado de enumeración ya tomado. Sin
    /// aviso nuevo: el dispositivo ya está perdido (`audio.deviceLost`), `lastError` lleva el texto y el motor
    /// reintenta.
    /// - `retrying` (lanzó openInternal(setup, true)): se para y cierra el dispositivo, `lastError` con el texto,
    ///   estado DeviceLost y el siguiente reintento más tarde, como la rama `isRetry` de openInternal, con una
    ///   diferencia (WS-271 a3, C1 de la QA): aquélla deja el renderer preparado («el grafo y los plugins siguen
    ///   preparados») y ésta lo suelta (ANTES se para el callback, que lo usa) y baja `rendererPrepared_`, porque el
    ///   fallo pudo dejarlo a medio preparar: así el siguiente intento lo vuelve a preparar aunque el formato sea el
    ///   mismo (sin esto saldría por sameSpec) y un close()/setRenderer() posterior no deja el grafo creyéndose en
    ///   marcha. Tampoco limpia el formato ni los contadores de `base_`: los limpia la siguiente apertura buena. El
    ///   grafo queda suelto el resto de la pérdida: los recalls se aplican en main (AudioHost lo tiene en cuenta:
    ///   WS-271 a3, H7).
    /// - Si lanzó el resto de la vuelta (vaciar eventos, los textos de handleDeviceLost…): no se toca un dispositivo
    ///   que suena; sólo la línea en stderr, y la vuelta siguiente vuelve a mirar la lista de dispositivos (a3, H1: el
    ///   aviso de cambio de lista pudo bajarse antes de lanzar). Si handleDeviceLost() ya había cerrado el dispositivo
    ///   sin llegar a DeviceLost (estado Running sin dispositivo), se termina la pérdida: si no, nada lo volvería a
    ///   mirar.
    /// - WS-271 (a3, H3): una excepción que se repite no inunda stderr ni reabre el driver cada segundo. Sólo se
    ///   escriben los fallos seguidos número 1, 2, 4, 8… de cada racha, y la espera del reintento se duplica con cada
    ///   reintento que lanza (1, 2, 4, 8, 16 y 30 s como mucho) hasta que el dispositivo vuelve a sonar.
    /// Cada paso va en su try: aquí no puede escapar nada. @thread main
    void recoverFromTimerException(bool retrying, const char* what, bool unknown = false) noexcept
    {
        const std::uint64_t streak = retrying ? ++retryFailures_ : ++timerFailures_;
        int retryDelayMs = kDeviceRetryIntervalMs;
        if (retrying)
            retryDelayMs = std::min(kDeviceRetryIntervalMs << static_cast<int>(std::min<std::uint64_t>(streak - 1, 5)),
                                    kMaxDeviceRetryIntervalMs);
        if ((streak & (streak - 1)) == 0) // 1, 2, 4, 8…: potencia de dos
        {
            std::fprintf(stderr,
                         "[motor] error interno en el %s del dispositivo de audio (fallo %llu seguido): %s; el motor "
                         "sigue\n",
                         retrying ? "reintento" : "temporizador", static_cast<unsigned long long>(streak), what);
            std::fflush(stderr);
        }
        const bool halfLost = !retrying && device_ == nullptr && state_.state() == EngineState::Running;
        if (!retrying && !halfLost)
        {
            // H1: si lo que lanzó venía después de bajar el aviso de cambio de lista, ese aviso se habría perdido. Se
            // vuelve a mirar en la vuelta siguiente; si el dispositivo sigue en la lista, se baja solo.
            if (device_ != nullptr && state_.state() == EngineState::Running)
                deviceListChanged_.store(true, std::memory_order_release);
            return;
        }
        if (retrying)
        {
            try
            {
                stopAndCloseDevice();
            }
            catch (...)
            {
            }
            if (device_ == nullptr && renderer_ != nullptr) // con el callback parado; si no cerró, no se suelta
                try
                {
                    renderer_->releaseRender();
                }
                catch (...)
                {
                }
            rendererPrepared_ = false;
        }
        try
        {
            const auto fault = DeviceFault::of(unknown ? engine_texts::causeDeviceInternalUnknown(retrying)
                                                       : engine_texts::causeDeviceInternal(retrying, what));
            base_.lastError = fault.text;
            base_.lastErrorCause = fault.cause;
        }
        catch (...)
        {
            base_.lastError.clear();
            base_.lastErrorCause.clear();
        }
        setState(EngineState::DeviceLost);
        nextRetryNs_ = steadyClockNs() + std::int64_t{retryDelayMs} * 1'000'000;
        // El temporizador ya corre (estamos en su callback): fija el intervalo, como openInternal.
        try
        {
            startTimer(kEnginePumpIntervalMs);
        }
        catch (...)
        {
        }
        // Si esto lanza, AudioHost ve el estado DeviceLost por sondeo, pero sin el aviso `audio.deviceLost` ni la marca
        // del historial de cortes: sólo salen cuando el listener avisa (WS-271 a3, H2).
        try
        {
            notifyListener();
        }
        catch (...)
        {
        }
    }

    // --- apertura -------------------------------------------------------------------------------------------------

    const juce::OwnedArray<juce::AudioIODeviceType>& availableTypes()
    {
        // La primera vez JUCE crea los tipos y los escanea todos: con el candado. Después la lista es fija y
        // getAvailableDeviceTypes() ya no reescanea (listNeedsScanning sólo vale true al principio): basta leer, y main
        // no espera a ninguna sonda.
        if (!typesReady_)
        {
            const std::lock_guard<std::recursive_mutex> lock(enumerationMutex());
            for (auto* type : deviceManager_.getAvailableDeviceTypes())
                if (std::find(listenedTypes_.begin(), listenedTypes_.end(), type) == listenedTypes_.end())
                {
                    type->addListener(this);
                    listenedTypes_.push_back(type);
                }
            typesReady_ = true;
        }
        return deviceManager_.getAvailableDeviceTypes();
    }

    juce::AudioIODeviceType* findType(std::string_view backend)
    {
        const auto wanted = juce::String::fromUTF8(backend.data(), static_cast<int>(backend.size()));
        for (auto* type : availableTypes())
            if (type->getTypeName() == wanted)
                return type;
        return nullptr;
    }

    /// Crea (una vez, en el hilo del motor) un DeviceBackend por tipo de JUCE; el primero es el del sistema.
    void ensureBackends()
    {
        if (!backends_.empty()) // sólo main la llama y sólo crece aquí, antes de que exista el hilo de sondas
            return;
        const std::lock_guard<std::recursive_mutex> lock(enumerationMutex());
        for (auto* type : availableTypes())
            backends_.push_back(std::make_unique<JuceTypeBackend>(*type));
    }

    std::vector<DeviceBackend*> backendPointers() const
    {
        std::vector<DeviceBackend*> list;
        for (const auto& backend : backends_)
            list.push_back(backend.get());
        return list;
    }

    /// Crea y abre (sin arrancar) el dispositivo con `bufferSize`. Devuelve el error; vacío si abrió. Con el candado de
    /// enumeración: el hilo de sondas no lee las listas del tipo ni carga el mismo driver mientras tanto.
    DeviceFault openDevice(const AudioDeviceSetup& setup, int bufferSize, OpenAttempt& attempt)
    {
        const std::lock_guard<std::recursive_mutex> lock(enumerationMutex());
        auto* type = findType(setup.backend);
        if (type == nullptr)
            return DeviceFault::of(engine_texts::causeDeviceBackendUnavailable(setup.backend));

        type->scanForDevices();
        const auto outName = toJuce(setup.outputDevice);
        const auto inName = toJuce(setup.inputDevice);
        if (outName.isEmpty() && inName.isEmpty())
            return DeviceFault::of(engine_texts::causeDeviceNoneGiven());
        if (outName.isNotEmpty() && !type->getDeviceNames(false).contains(outName))
            return DeviceFault::of(engine_texts::causeDeviceNoOutput(setup.outputDevice, setup.backend));
        if (inName.isNotEmpty() && !type->getDeviceNames(true).contains(inName))
            return DeviceFault::of(engine_texts::causeDeviceNoInput(setup.inputDevice, setup.backend));

        // ASIO con canales explícitos: se validan con la sonda antes de crear el dispositivo de JUCE. Un
        // ASIOAudioIODevice destruido sin open() libera el driver sin disposeBuffers() (AsioProbe.h).
        if (isAsioType(*type) && (!setup.inputChannels.empty() || !setup.outputChannels.empty()))
        {
            const auto described =
                describeAsioDriver(!setup.outputDevice.empty() ? setup.outputDevice : setup.inputDevice);
            if (!described.error.empty())
                return {described.error, described.errorCause};
            DeviceFault channelError;
            if ((inName.isNotEmpty() &&
                 !channelsExist(setup.inputChannels, described.inputNames.size(), true, channelError)) ||
                (outName.isNotEmpty() &&
                 !channelsExist(setup.outputChannels, described.outputNames.size(), false, channelError)))
                return channelError;
        }

        device_.reset(type->createDevice(outName, inName));
        if (device_ == nullptr)
            return DeviceFault::of(engine_texts::causeDeviceCreateFailed());
        deviceType_ = type;

        DeviceFault error;
        juce::BigInteger inputs, outputs;
        if (inName.isNotEmpty())
            inputs = channelMask(setup.inputChannels, device_->getInputChannelNames().size(), true, error);
        if (error.empty() && outName.isNotEmpty())
            outputs = channelMask(setup.outputChannels, device_->getOutputChannelNames().size(), false, error);
        if (!error.empty())
        {
            jassert(!isAsioType(*type)); // ASIO ya se validó arriba: nunca se destruye sin open()
            device_.reset();
            return error;
        }

        const auto t0 = steadyClockNs();
        const auto openError = device_->open(inputs, outputs, setup.sampleRate, bufferSize);
        attempt.driverOpenMs = msSince(t0);
        if (openError.isNotEmpty())
        {
            device_.reset();
            return DeviceFault::plain(openError.toStdString()); // texto del driver: no se traduce
        }
        attempt.acceptedBufferSize = device_->getCurrentBufferSizeSamples();

        // Las sondas y los listados describen este dispositivo desde aquí, sin otra instancia del driver.
        AudioDeviceDescription opened;
        opened.backend = setup.backend;
        opened.inputDevice = setup.inputDevice;
        opened.outputDevice = setup.outputDevice;
        opened.method = DescribeMethod::OpenDevice;
        readDeviceCapabilities(*device_, inName.isNotEmpty(), outName.isNotEmpty(), opened);
        opened.currentSampleRate = device_->getCurrentSampleRate();
        catalog_.setOpenDevice(opened);
        return {};
    }

    /// Prepara core y renderer para el formato abierto y arranca el callback.
    void startStream(OpenAttempt& attempt)
    {
        const double sampleRate = device_->getCurrentSampleRate();
        const int bufferSize = device_->getCurrentBufferSizeSamples();
        const int physicalInputs = device_->getInputChannelNames().size();
        const int physicalOutputs = device_->getOutputChannelNames().size();
        const auto activeIn = activeChannels(device_->getActiveInputChannels(), physicalInputs);
        const auto activeOut = activeChannels(device_->getActiveOutputChannels(), physicalOutputs);

        currentSpec_ = RenderSpec{sampleRate, bufferSize, physicalInputs, physicalOutputs};
        lostBase_.fetch_add(core_.droppedEvents(), std::memory_order_relaxed); // WS-153: prepare() las pone a cero
        core_.prepare(currentSpec_, activeIn, activeOut);
        ensureRendererPrepared();
        core_.setRenderer(renderer_);

        base_.sampleRate = sampleRate;
        base_.bufferSize = bufferSize;
        base_.numInputs = static_cast<int>(activeIn.size());
        base_.numOutputs = static_cast<int>(activeOut.size());
        base_.inputLatencySamples = device_->getInputLatencyInSamples();
        base_.outputLatencySamples = device_->getOutputLatencyInSamples();

        unexpectedStop_.store(false, std::memory_order_relaxed);
        stopRequested_.store(false, std::memory_order_release);
        streamStartNs_ = 0;
        startCallNs_ = steadyClockNs();
        device_->start(this);
        attempt.startMs = msSince(startCallNs_);
    }

    /// Calentamiento + kCadenceProbeMs midiendo callbacks y muestras entregadas.
    CadenceVerdict probeCadence(OpenAttempt& attempt)
    {
        const auto probeStartNs = steadyClockNs();
        sleepMs(kCadenceWarmupMs);
        const auto before = core_.xruns().snapshot();
        const auto t0 = steadyClockNs();
        sleepMs(kCadenceProbeMs);
        const auto after = core_.xruns().snapshot();
        const auto t1 = steadyClockNs();
        drainEvents(false);

        attempt.probeMs = msSince(probeStartNs);
        attempt.firstCallbackMs =
            streamStartNs_ != 0 ? static_cast<double>(streamStartNs_ - startCallNs_) / 1.0e6 : -1.0;
        attempt.probeOverruns = after.overruns - before.overruns;
        attempt.probeGaps = after.gaps - before.gaps;
        attempt.cadence = evaluateCadence({after.callbacks - before.callbacks, after.samples - before.samples, t1 - t0},
                                          currentSpec_.sampleRate);
        return attempt.cadence;
    }

    OpenResult openInternal(const AudioDeviceSetup& setup, bool isRetry)
    {
        const auto openStartNs = steadyClockNs();
        drainEvents(false); // WS-153: los cortes del stream anterior pasan al tracker antes de cerrarlo
        stopAndCloseDevice();
        {
            // WS-153: los que nadie pidió eran de un stream ya dado por bueno: perdidos. Desde aquí, lo que llegue es
            // de la sonda de este open() y se descarta sin contar al terminar.
            const std::lock_guard<std::mutex> xrunLock(xrunMutex_);
            tracker_.restart(0, XrunTracker::now(), XrunTracker::PendingCuts::CountAsLost);
        }
        setup_ = setup;
        hasSetup_ = true;
        base_ = AudioEngineStatus{};
        base_.backend = setup.backend;
        base_.deviceName = !setup.outputDevice.empty() ? setup.outputDevice : setup.inputDevice;
        base_.sampleRate = setup.sampleRate;
        base_.bufferSize = setup.bufferSize;
        setState(EngineState::Starting);
        notifyListener();

        lastOpen_ = OpenDiagnostics{};
        lastOpen_.retry = isRetry;
        int bufferSize = setup.bufferSize;
        DeviceFault error;
        CadenceVerdict verdict;
        bool ok = false;

        for (int attemptNo = 0; attemptNo < kMaxBufferAttempts; ++attemptNo)
        {
            OpenAttempt attempt;
            attempt.requestedBufferSize = bufferSize;
            error = openDevice(setup, bufferSize, attempt);
            if (!error.empty())
            {
                attempt.error = error.text;
                lastOpen_.attempts.push_back(attempt);
                break;
            }

            startStream(attempt);
            verdict = probeCadence(attempt);
            lastOpen_.attempts.push_back(attempt);
            if (verdict.ok)
            {
                ok = true;
                break;
            }

            // El driver aceptó el buffer pero no lo cumple (SPIKE-juce-host, riesgo 1): probar el siguiente mayor.
            const int current = device_->getCurrentBufferSizeSamples();
            const int nativeSize = device_->getDefaultBufferSize();
            const auto available = device_->getAvailableBufferSizes();
            const auto cadence = engine_texts::causeDeviceCadenceFailed(current, verdict.deliveredRatio * 100.0);
            error =
                cadence.is_object() ? DeviceFault::of(cadence) : DeviceFault::unformedText(cadence.get<std::string>());
            stopAndCloseDevice();
            bufferSize =
                nextBufferSizeToTry(std::vector<int>(available.begin(), available.end()), current, verdict, nativeSize);
            if (bufferSize == 0)
                break;
        }

        if (ok)
        {
            base_.effectiveBufferSize = verdict.effectiveBufferSize;
            base_.measuredPeriodMs = verdict.measuredPeriodMs;
            core_.xruns().resetCounters(); // los contadores cuentan desde que el dispositivo se da por bueno
            driverXrunReference_ = std::max(0, device_->getXRunCount());
            {
                // WS-153: fuera los cortes de la sonda (nunca cuentan, tampoco como perdidos); el driver, desde la
                // misma referencia.
                const std::lock_guard<std::mutex> xrunLock(xrunMutex_);
                tracker_.restart(driverXrunReference_, XrunTracker::now(), XrunTracker::PendingCuts::DiscardProbe);
            }
            setState(EngineState::Running);
            startTimer(kEnginePumpIntervalMs);
        }
        else
        {
            stopAndCloseDevice();
            // Sin dispositivo: fuera los datos de formato y los contadores de las sondas fallidas (el desglose queda en
            // lastOpenDiagnostics()).
            core_.xruns().resetCounters();
            {
                const std::lock_guard<std::mutex> xrunLock(xrunMutex_); // WS-153: los de las sondas fallidas
                tracker_.restart(0, XrunTracker::now(), XrunTracker::PendingCuts::DiscardProbe);
            }
            const auto backend = base_.backend;
            const auto deviceName = base_.deviceName;
            base_ = AudioEngineStatus{};
            base_.backend = backend;
            base_.deviceName = deviceName;
            base_.lastError = error.text;
            base_.lastErrorCause = error.cause;
            if (isRetry)
            {
                // El grafo y los plugins siguen preparados; se reintenta más tarde.
                setState(EngineState::DeviceLost);
                nextRetryNs_ = steadyClockNs() + std::int64_t{kDeviceRetryIntervalMs} * 1'000'000;
                startTimer(kEnginePumpIntervalMs);
            }
            else
            {
                releaseRendererIfPrepared();
                setState(EngineState::Error);
                stopTimer();
            }
        }
        lastOpen_.totalOpenMs = msSince(openStartNs);
        notifyListener();

        OpenResult result;
        result.ok = ok;
        if (!ok)
            result.error = error.text;
        result.errorCause = error.cause;
        result.status = status();
        return result;
    }

    // --- parada, pérdida y renderer -------------------------------------------------------------------------------

    /// Para el callback (JUCE espera al bloque en curso) y cierra el dispositivo. El renderer sigue preparado.
    void stopAndCloseDevice()
    {
        if (device_ == nullptr)
            return;
        const std::lock_guard<std::recursive_mutex> lock(enumerationMutex());
        stopRequested_.store(true, std::memory_order_release);
        device_->stop();
        device_->close();
        device_.reset();
        catalog_.clearOpenDevice();
        unexpectedStop_.store(false, std::memory_order_relaxed);
    }

    void handleDeviceLost(const DeviceFault& reason)
    {
        if (device_ != nullptr)
            base_.driverXruns = xrunsSince(device_->getXRunCount(), driverXrunReference_);
        stopAndCloseDevice();
        base_.lastError = reason.text;
        base_.lastErrorCause = reason.cause;
        setState(EngineState::DeviceLost);
        nextRetryNs_ = steadyClockNs() + std::int64_t{kDeviceRetryIntervalMs} * 1'000'000;
        notifyListener();
    }

    /// setupDevicesListed() sin esperar: nullopt si el hilo de sondas tiene el candado (está escaneando o
    /// describiendo); el temporizador lo vuelve a mirar en la vuelta siguiente. Main nunca se queda parado tras una
    /// sonda. Con `rescan`, reescanea el tipo antes de mirar (reintentos tras DeviceLost).
    std::optional<bool> trySetupDevicesListed(juce::AudioIODeviceType& type, bool rescan) const
    {
        std::unique_lock<std::recursive_mutex> lock(enumerationMutex(), std::try_to_lock);
        if (!lock.owns_lock())
            return std::nullopt;
        if (rescan)
            type.scanForDevices();
        return setupDevicesListed(type);
    }

    /// ¿Están en la lista de `type` los dispositivos de setup_? Cuando el tipo avisa de un cambio, su lista ya está
    /// actualizada; en los reintentos se reescanea antes de llamar.
    bool setupDevicesListed(const juce::AudioIODeviceType& type) const
    {
        const bool outputOk =
            setup_.outputDevice.empty() || type.getDeviceNames(false).contains(toJuce(setup_.outputDevice));
        const bool inputOk =
            setup_.inputDevice.empty() || type.getDeviceNames(true).contains(toJuce(setup_.inputDevice));
        return outputOk && inputOk;
    }

    void ensureRendererPrepared()
    {
        if (renderer_ == nullptr)
            return;
        if (rendererPrepared_ && sameSpec(preparedSpec_, currentSpec_))
            return;
        if (rendererPrepared_)
            renderer_->releaseRender();
        renderer_->prepareToRender(currentSpec_);
        preparedSpec_ = currentSpec_;
        rendererPrepared_ = true;
    }

    void releaseRendererIfPrepared()
    {
        if (renderer_ != nullptr && rendererPrepared_)
            renderer_->releaseRender();
        rendererPrepared_ = false;
    }

    // --- estado y eventos -----------------------------------------------------------------------------------------

    void setState(EngineState next)
    {
        const bool changed = state_.transitionTo(next);
        jassert(changed || state_.state() == next);
        juce::ignoreUnused(changed);
    }

    void notifyListener()
    {
        ++notifications_;
        if (listener_ != nullptr)
            listener_->audioEngineStatusChanged(status());
    }

    /// Vacía la cola del callback. WS-153: cada evento pasa al tracker (clasificación, hora de pared y fusión con el
    /// contador del driver, que se lee aquí mismo). Main (temporizador, takeXrunCuts) o el hilo de dispositivos (sonda
    /// de open()), nunca a la vez: los dos con el candado de enumeración.
    void drainEvents(bool notify)
    {
        EngineEvent event;
        bool xrun = false;
        const auto now = XrunTracker::now();
        {
            const std::lock_guard<std::mutex> xrunLock(xrunMutex_); // suelto antes de avisar: status() lo toma
            while (core_.popEvent(event))
            {
                ++eventsDrained_;
                if (event.kind == EngineEventKind::StreamStarted)
                {
                    if (streamStartNs_ == 0)
                        streamStartNs_ = event.timeNs;
                }
                else
                {
                    xrun = true;
                }
                tracker_.onEvent(event, now);
            }
            if (device_ != nullptr)
                tracker_.onDriverCount(device_->getXRunCount(), now);
            tracker_.settle(now);
        }
        if (notify && xrun)
            notifyListener();
    }

    // Orden de declaración = orden inverso de destrucción: el dispositivo muere antes que core_ y que los tipos.
    juce::AudioDeviceManager deviceManager_; ///< sólo registro de tipos de dispositivo
    std::vector<juce::AudioIODeviceType*> listenedTypes_;
    AudioCallbackCore core_;
    EngineStateMachine state_;
    ErrorMailbox driverErrors_;
    std::atomic<bool> stopRequested_{true};
    std::atomic<bool> unexpectedStop_{false};
    std::atomic<bool> deviceListChanged_{false};

    AudioRenderer* renderer_ = nullptr;
    bool rendererPrepared_ = false;
    RenderSpec preparedSpec_{};
    RenderSpec currentSpec_{};
    AudioEngineListener* listener_ = nullptr;
    AudioDeviceSetup setup_;
    bool hasSetup_ = false;
    AudioEngineStatus base_; ///< campos que sólo cambia main
    int driverXrunReference_ = 0;
    std::int64_t nextRetryNs_ = 0;
    std::int64_t startCallNs_ = 0;
    std::int64_t streamStartNs_ = 0;
    OpenDiagnostics lastOpen_;
    // WS-153: cortes clasificados en main. El candado sólo lo toman main y el hilo de dispositivos (nunca el audio).
    mutable std::mutex xrunMutex_;
    XrunTracker tracker_;
    std::atomic<std::uint64_t> lostBase_{0}; ///< WS-153: eventos que tiró la cola antes de cada prepare()
    std::uint64_t eventsDrained_ = 0;
    std::uint64_t notifications_ = 0;
    std::uint64_t reopenAttempts_ = 0;
    // WS-271 (a3, H3): rachas de fallos internos del temporizador (main). `timerFailures_` vuelve a 0 en cada vuelta
    // que termina sin excepción; `retryFailures_`, en la primera vuelta limpia con el dispositivo sonando.
    std::uint64_t timerFailures_ = 0;
    std::uint64_t retryFailures_ = 0;

    juce::AudioIODeviceType* deviceType_ = nullptr;
    std::unique_ptr<juce::AudioIODevice> device_;

    // WS-022. Orden: el hilo de sondas (prober_) muere antes que el catálogo y los backends que usa, y éstos antes
    // que los tipos de deviceManager_.
    bool typesReady_ = false; ///< main: tipos de JUCE creados y escuchados
    std::vector<std::unique_ptr<JuceTypeBackend>> backends_;
    DeviceCatalog catalog_{[this] { return backendPointers(); }};
    std::unique_ptr<DeviceProber> prober_;
};
} // namespace audio_detail

std::unique_ptr<AudioEngine> createAudioEngine()
{
    return std::make_unique<audio_detail::JuceAudioEngine>();
}
} // namespace backlinedsp
