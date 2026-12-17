// AudioEngine simulado (WS-056). Ver SimulatedAudioEngine.h.

#include "audio/SimulatedAudioEngine.h"

#include "audio/DeviceFault.h" // WS-334 (3a)

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <numbers>
#include <thread>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

#if defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#include <pthread.h>
#endif

namespace backlinedsp::audio_detail
{
namespace
{
/// Mayor bloque que acepta renderBlocks() (los bloques mayores que el buffer los trocea AudioCallbackCore).
constexpr int kMaxSimulatedBlock = 8192;
/// Nivel de la senoide por defecto: -18 dBFS.
constexpr float kDefaultInputLevel = 0.12589254f;

std::string channelName(const char* prefix, int index)
{
    return std::string(prefix) + " " + std::to_string(index);
}

// --- WS-252 (a2): segundo dispositivo de salida ---
/// ¿Es el segundo dispositivo de salida y existe en estas opciones?
bool isSecondDevice(const SimulatedAudioOptions& options, std::string_view name) noexcept
{
    return options.secondDeviceOutputs > 0 && name == kSimulatedDeviceB;
}

/// Salidas del dispositivo de salida `name` (el segundo, si es él; si no, el principal).
int outputsOf(const SimulatedAudioOptions& options, std::string_view name) noexcept
{
    return isSecondDevice(options, name) ? options.secondDeviceOutputs : options.outputs;
}
// --- fin WS-252 (a2) ---

/// Canales activos (físicos desde 0) a partir de los pedidos (desde 1). Vacío = los dos primeros. `error` si alguno no
/// existe, con el mismo texto que el motor JUCE.
std::vector<int> activeFrom(const std::vector<int>& oneBased, int available, bool input, DeviceFault& error)
{
    std::vector<int> result;
    if (oneBased.empty())
    {
        for (int ch = 0; ch < std::min(2, available); ++ch)
            result.push_back(ch);
        return result;
    }
    for (const int ch : oneBased)
    {
        if (ch < 1 || ch > available)
        {
            error = DeviceFault::of(engine_texts::causeDeviceNoChannel(input, ch, available));
            return {};
        }
        if (std::find(result.begin(), result.end(), ch - 1) == result.end())
            result.push_back(ch - 1);
    }
    std::sort(result.begin(), result.end()); // JUCE entrega los activos en orden ascendente
    return result;
}

/// Espera de alta resolución hasta `deadline` (WS-056: con el temporizador por defecto de Windows, 15,6 ms, el hilo
/// entregaría ráfagas de bloques y el detector de xruns vería huecos que no son del grafo).
class PeriodTimer
{
public:
    PeriodTimer()
    {
#if defined(_WIN32)
        handle_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
#endif
    }

    ~PeriodTimer()
    {
#if defined(_WIN32)
        if (handle_ != nullptr)
            CloseHandle(handle_);
#endif
    }

    PeriodTimer(const PeriodTimer&) = delete;
    PeriodTimer& operator=(const PeriodTimer&) = delete;

    void waitUntil(std::chrono::steady_clock::time_point deadline)
    {
        const auto remaining = deadline - std::chrono::steady_clock::now();
        if (remaining <= std::chrono::nanoseconds::zero())
            return;
#if defined(_WIN32)
        if (handle_ != nullptr)
        {
            LARGE_INTEGER due;
            due.QuadPart = -static_cast<LONGLONG>(
                std::max<long long>(1, std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count() / 100));
            if (SetWaitableTimer(handle_, &due, 0, nullptr, nullptr, FALSE) != 0)
            {
                WaitForSingleObject(handle_, INFINITE);
                return;
            }
        }
#endif
        std::this_thread::sleep_until(deadline);
    }

private:
#if defined(_WIN32)
    HANDLE handle_ = nullptr;
#endif
};

#if defined(__APPLE__)
/// WS-240: el hilo del simulado pasa a la política de tiempo restringido de Mach (THREAD_TIME_CONSTRAINT_POLICY), la
/// misma clase que el hilo de E/S de CoreAudio y que juce::Thread con RealtimeOptions: periodo = el del bloque,
/// cómputo = la mitad, plazo = el periodo (cómputo y plazo con tope de 50 ms, que el núcleo rechaza por encima). Sin
/// ella macOS agrupa los despertares de un hilo normal (timer coalescing) y el simulado entregaba bloques con varios ms
/// de retraso que el detector contaba como cortes «tarde» que no eran del grafo. Se llama una vez al arrancar el hilo,
/// antes del primer bloque. Si el núcleo la rechaza, el hilo sigue con la prioridad normal (como antes). @thread el del
/// simulado
bool applyTimeConstraintPolicy(std::chrono::nanoseconds period) noexcept
{
    mach_timebase_info_data_t timebase{};
    if (mach_timebase_info(&timebase) != KERN_SUCCESS || timebase.numer == 0)
        return false;
    const double ticksPerNs = static_cast<double>(timebase.denom) / static_cast<double>(timebase.numer);
    const auto toAbsolute = [ticksPerNs](double ns) { return static_cast<std::uint32_t>(ns * ticksPerNs); };
    constexpr double kMaxNs = 50.0e6;
    const auto periodNs = static_cast<double>(period.count());
    thread_time_constraint_policy_data_t policy{};
    policy.period = toAbsolute(periodNs);
    policy.computation = toAbsolute(std::min(periodNs * 0.5, kMaxNs));
    policy.constraint = toAbsolute(std::min(periodNs, kMaxNs));
    policy.preemptible = 1;
    return thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY,
                             reinterpret_cast<thread_policy_t>(&policy),
                             THREAD_TIME_CONSTRAINT_POLICY_COUNT) == KERN_SUCCESS;
}
#endif

#if defined(_WIN32)
/// WS-112: MMCSS (Multimedia Class Scheduler Service) de avrt.dll, resuelto en tiempo de ejecución como hace el hilo
/// WASAPI de JUCE (juce_WASAPI_windows.cpp, setMMThreadPriority): sin dependencia de enlace nueva. Se resuelve en el
/// hilo que abre (main o el de dispositivos del AudioHost, en startStream) la primera vez; el de audio sólo los llama.
struct MmcssApi
{
    using SetCharacteristics = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
    using SetPriority = BOOL(WINAPI*)(HANDLE, int); ///< AVRT_PRIORITY (avrt.h): NORMAL = 0
    using Revert = BOOL(WINAPI*)(HANDLE);
    SetCharacteristics setCharacteristics = nullptr;
    SetPriority setPriority = nullptr;
    Revert revert = nullptr;
};
constexpr int kAvrtPriorityNormal = 0;

template <typename Fn> Fn loadFunction(HMODULE module, const char* name)
{
    return reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(module, name)));
}

const MmcssApi& mmcssApi()
{
    static const MmcssApi api = []
    {
        MmcssApi a;
        if (const HMODULE avrt = LoadLibraryW(L"avrt.dll")) // se queda cargada: la usa cada stream
        {
            a.setCharacteristics = loadFunction<MmcssApi::SetCharacteristics>(avrt, "AvSetMmThreadCharacteristicsW");
            a.setPriority = loadFunction<MmcssApi::SetPriority>(avrt, "AvSetMmThreadPriority");
            a.revert = loadFunction<MmcssApi::Revert>(avrt, "AvRevertMmThreadCharacteristics");
        }
        return a;
    }();
    return api;
}
#endif

/// WS-065: streamMutex_ para open()/close()/setRenderer() con prioridad sobre renderBlocks(). Se anuncia en `waiting`
/// antes de esperar y se retira antes de soltar; renderBlocks() no empieza bloques mientras haya anuncios. std::mutex
/// (SRWLOCK en Windows, pthread en macOS) no es justo: un hilo que suelta y vuelve a tomar sin pausa gana casi siempre
/// al que despierta, y el driver manual de los tests entrega bloques así.
class StreamLock
{
public:
    StreamLock(std::mutex& mutex, std::atomic<int>& waiting) : waiting_(waiting)
    {
        waiting_.fetch_add(1, std::memory_order_acq_rel);
        try
        {
            lock_ = std::unique_lock<std::mutex>(mutex);
        }
        catch (...)
        {
            waiting_.fetch_sub(1, std::memory_order_acq_rel); // sin candado no se retiene al hilo de audio
            throw;
        }
    }

    ~StreamLock()
    {
        waiting_.fetch_sub(1, std::memory_order_acq_rel); // lock_ se suelta después (miembro)
    }

    StreamLock(const StreamLock&) = delete;
    StreamLock& operator=(const StreamLock&) = delete;

private:
    std::atomic<int>& waiting_;
    std::unique_lock<std::mutex> lock_;
};
} // namespace

SimulatedAudioEngine::SimulatedAudioEngine(SimulatedAudioOptions options) : options_(std::move(options))
{
    options_.inputs = std::max(0, options_.inputs);
    options_.outputs = std::max(0, options_.outputs);
    if (!options_.input)
        options_.input = [](int channel, std::int64_t sample)
        {
            const double hz = 110.0 * static_cast<double>(channel);
            return kDefaultInputLevel *
                   static_cast<float>(std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(sample) / 48000.0));
        };
}

SimulatedAudioEngine::~SimulatedAudioEngine()
{
    close();
}

// --- Listar y describir
// -----------------------------------------------------------------------------------------------

std::vector<std::string> SimulatedAudioEngine::listBackends()
{
    return {std::string(kSimulatedBackend)};
}

std::vector<AudioDeviceInfo> SimulatedAudioEngine::listDevices(std::string_view backend)
{
    if (backend != kSimulatedBackend)
        return {};
    const auto d = describeSimulated({std::string(kSimulatedBackend),
                                      std::string(kSimulatedDevice),
                                      std::string(kSimulatedDevice),
                                      48000.0,
                                      64,
                                      {},
                                      {}});
    AudioDeviceInfo info;
    info.backend = d.backend;
    info.name = std::string(kSimulatedDevice);
    info.inputNames = d.inputNames;
    info.outputNames = d.outputNames;
    info.sampleRates = d.sampleRates;
    info.bufferSizes = d.bufferSizes;
    info.defaultSampleRate = d.defaultSampleRate;
    info.defaultBufferSize = d.defaultBufferSize;
    info.isInput = options_.inputs > 0;
    info.isOutput = options_.outputs > 0;
    std::vector<AudioDeviceInfo> devices{info};
    if (options_.secondDeviceOutputs > 0) // WS-252 (a2): sólo salida
    {
        const auto b = describeSimulated(
            {std::string(kSimulatedBackend), std::string(), std::string(kSimulatedDeviceB), 48000.0, 64, {}, {}});
        AudioDeviceInfo second = info;
        second.name = std::string(kSimulatedDeviceB);
        second.inputNames.clear();
        second.outputNames = b.outputNames;
        second.isInput = false;
        second.isOutput = true;
        devices.push_back(std::move(second));
    }
    return devices;
}

AudioBackendDevices SimulatedAudioEngine::listDeviceNames(std::string_view backend)
{
    AudioBackendDevices names;
    if (backend != kSimulatedBackend)
        return names;
    names.backend = std::string(kSimulatedBackend);
    names.separateInputsAndOutputs = false;
    names.inputs = {std::string(kSimulatedDevice)};
    names.outputs = {std::string(kSimulatedDevice)};
    if (options_.secondDeviceOutputs > 0) // WS-252 (a2)
    {
        names.separateInputsAndOutputs = true;
        names.outputs.push_back(std::string(kSimulatedDeviceB));
    }
    names.defaultInput = std::string(kSimulatedDevice);
    names.defaultOutput = std::string(kSimulatedDevice);
    return names;
}

AudioDeviceDescription SimulatedAudioEngine::describeSimulated(const AudioDeviceSetup& setup) const
{
    AudioDeviceDescription d;
    d.backend = std::string(kSimulatedBackend);
    if (!setup.backend.empty() && setup.backend != kSimulatedBackend)
        addWarning(d, engine_texts::causeDeviceSimulated("backend", setup.backend, {}, kSimulatedBackend));
    const auto resolve = [&](const std::string& wanted, const char* side) -> std::string
    {
        if (wanted.empty() && setup.backend == kSimulatedBackend)
            return {};
        if (side == std::string_view("salida") && isSecondDevice(options_, wanted)) // WS-252 (a2)
            return std::string(kSimulatedDeviceB);
        if (!wanted.empty() && !isSimulatedDeviceName(wanted) && setup.backend == kSimulatedBackend)
            addWarning(d, engine_texts::causeDeviceSimulated(side == std::string_view("entrada") ? "input" : "output",
                                                             wanted, kSimulatedBackend, kSimulatedDevice));
        return std::string(kSimulatedDevice);
    };
    d.inputDevice = options_.inputs > 0 ? resolve(setup.inputDevice, "entrada") : std::string();
    d.outputDevice = options_.outputs > 0 ? resolve(setup.outputDevice, "salida") : std::string();
    if (!d.inputDevice.empty())
        for (int i = 1; i <= options_.inputs; ++i)
            d.inputNames.push_back(channelName("Sim In", i));
    if (!d.outputDevice.empty())
        for (int i = 1; i <= outputsOf(options_, d.outputDevice); ++i) // WS-252 (a2): el segundo tiene las suyas
            d.outputNames.push_back(channelName("Sim Out", i));
    d.sampleRates = options_.sampleRates;
    d.bufferSizes = options_.bufferSizes;
    d.defaultSampleRate = 48000.0;
    d.defaultBufferSize = 64;
    for (int i = 1; i <= std::min<int>(2, static_cast<int>(d.inputNames.size())); ++i)
        d.defaultInputChannels.push_back(i);
    for (int i = 1; i <= std::min<int>(2, static_cast<int>(d.outputNames.size())); ++i)
        d.defaultOutputChannels.push_back(i);
    // WS-060 (b): las sondas se describen en main mientras open() puede correr en el hilo de dispositivos: sólo
    // atómicos, nunca spec_.
    const double openedRate = openedRate_.load(std::memory_order_acquire);
    d.method = streaming_.load(std::memory_order_acquire) && openedRate > 0.0 ? DescribeMethod::OpenDevice
                                                                              : DescribeMethod::DeviceObject;
    if (d.method == DescribeMethod::OpenDevice)
        d.currentSampleRate = openedRate;
    return d;
}

AudioDeviceDescription SimulatedAudioEngine::describeDevice(const AudioDeviceSetup& setup)
{
    return describeSimulated(setup);
}

ProbeId SimulatedAudioEngine::probeAsync(const AudioDeviceSetup& setup, DeviceProbeCallback callback)
{
    const ProbeId id = nextProbe_++;
    probes_[id] = Pending{setup, std::move(callback), false};
    return id;
}

bool SimulatedAudioEngine::cancelProbe(ProbeId id)
{
    return probes_.erase(id) > 0;
}

std::size_t SimulatedAudioEngine::pumpProbes()
{
    std::vector<std::pair<DeviceProbeCallback, DeviceProbeResult>> ready;
    for (auto it = probes_.begin(); it != probes_.end();)
    {
        if (!it->second.seen)
        {
            it->second.seen = true; // se entrega en la vuelta siguiente, nunca dentro de probeAsync()
            ++it;
            continue;
        }
        DeviceProbeResult result;
        result.id = it->first;
        result.description = describeSimulated(it->second.setup);
        result.status = result.description.error.empty() ? ProbeStatus::Ok : ProbeStatus::Failed;
        ready.emplace_back(std::move(it->second.callback), std::move(result));
        it = probes_.erase(it);
    }
    for (auto& [callback, result] : ready)
        if (callback)
            callback(result);
    return ready.size();
}

// --- Abrir y cerrar
// -----------------------------------------------------------------------------------------------------

OpenResult SimulatedAudioEngine::open(const AudioDeviceSetup& setup)
{
    // WS-060 (b): renderBlocks() no se cruza; WS-065: ni lo retrasa.
    const StreamLock lock(streamMutex_, reconfiguring_);
    opening_.store(true, std::memory_order_release);
    stopStream();
    openedRate_.store(0.0, std::memory_order_release);
    if (options_.openDelayMs > 0) // WS-060 (b): driver lento (WASAPI + sonda de cadencia), en el hilo que llama
        std::this_thread::sleep_for(std::chrono::milliseconds(options_.openDelayMs));
    base_ = AudioEngineStatus{};
    base_.backend = setup.backend;
    base_.deviceName = !setup.outputDevice.empty() ? setup.outputDevice : setup.inputDevice;
    base_.sampleRate = setup.sampleRate;
    base_.bufferSize = setup.bufferSize;
    base_.state = EngineState::Starting;
    notify();

    DeviceFault error;
    const auto isDevice = [](const std::string& name) { return name.empty() || isSimulatedDeviceName(name); };
    if (setup.backend != kSimulatedBackend)
        error = DeviceFault::of(engine_texts::causeDeviceBackendUnavailable(setup.backend));
    else if (setup.inputDevice.empty() && setup.outputDevice.empty())
        error = DeviceFault::of(engine_texts::causeDeviceNoneGiven());
    else if (!isDevice(setup.outputDevice) && !isSecondDevice(options_, setup.outputDevice)) // WS-252 (a2)
        error = DeviceFault::of(engine_texts::causeDeviceNoOutput(setup.outputDevice, setup.backend));
    else if (!isDevice(setup.inputDevice))
        error = DeviceFault::of(engine_texts::causeDeviceNoInput(setup.inputDevice, setup.backend));
    else if (!openError_.empty())
        error = DeviceFault::unformedText(openError_); // inyectado por un test como si fuera del motor: sin forma
    else if (std::find(options_.sampleRates.begin(), options_.sampleRates.end(), setup.sampleRate) ==
             options_.sampleRates.end())
        error = DeviceFault::of(engine_texts::causeDeviceRateUnsupported(static_cast<int>(setup.sampleRate)));
    else if (setup.bufferSize < 1 || setup.bufferSize > kMaxSimulatedBlock)
        error = DeviceFault::of(engine_texts::causeDeviceBufferInvalid(setup.bufferSize));

    std::vector<int> inputs;
    std::vector<int> outputs;
    if (error.empty() && !setup.inputDevice.empty())
        inputs = activeFrom(setup.inputChannels, options_.inputs, true, error);
    const int availableOutputs = outputsOf(options_, setup.outputDevice); // WS-252 (a2)
    if (error.empty() && !setup.outputDevice.empty())
        outputs = activeFrom(setup.outputChannels, availableOutputs, false, error);

    if (!error.empty())
    {
        if (rendererPrepared_ && renderer_ != nullptr)
            renderer_->releaseRender();
        rendererPrepared_ = false;
        // Como JuceAudioEngine: sin dispositivo, fuera el formato pedido (WS-060 b: la barra superior enseñaba la tasa
        // rechazada como si sonara); quedan backend, nombre y error.
        base_.sampleRate = 0.0;
        base_.bufferSize = 0;
        base_.state = EngineState::Error;
        base_.lastError = error.text;
        base_.lastErrorCause = error.cause;
        notify();
        opening_.store(false, std::memory_order_release);
        return OpenResult{false, error.text, status(), error.cause};
    }

    setup_ = setup;
    activeInputs_ = std::move(inputs);
    activeOutputs_ = std::move(outputs);
    spec_ = RenderSpec{setup.sampleRate, setup.bufferSize, options_.inputs, availableOutputs};
    {
        // WS-153: lo que quede en la cola del stream anterior pasa al tracker (prepare() la vacía sin mirar) y, si
        // nadie lo pidió, el restart() de abajo lo cuenta como perdido. Con streamMutex_ tomado: un solo consumidor.
        const auto now = XrunTracker::now();
        const std::lock_guard<std::mutex> xrunLock(xrunMutex_);
        EngineEvent event;
        while (core_.popEvent(event))
            tracker_.onEvent(event, now);
    }
    lostBase_.fetch_add(core_.droppedEvents(), std::memory_order_relaxed); // WS-153: prepare() las pone a cero
    core_.prepare(spec_, activeInputs_, activeOutputs_);
    inBuffers_.assign(activeInputs_.size(), std::vector<float>(kMaxSimulatedBlock, 0.0f));
    outBuffers_.assign(activeOutputs_.size(), std::vector<float>(kMaxSimulatedBlock, 0.0f));
    inPtrs_.clear();
    outPtrs_.clear();
    for (auto& buffer : inBuffers_)
        inPtrs_.push_back(buffer.data());
    for (auto& buffer : outBuffers_)
        outPtrs_.push_back(buffer.data());
    capture_.clear();
    capturing_.store(false, std::memory_order_relaxed);
    prepareLoop(); // WS-054

    if (renderer_ != nullptr)
    {
        if (rendererPrepared_)
            renderer_->releaseRender();
        renderer_->prepareToRender(spec_);
        rendererPrepared_ = true;
    }
    setCoreRenderer(renderer_);
    {
        // WS-153: contadores del driver desde esta apertura; sin cortes pendientes del stream anterior.
        driverReference_ = driverXruns_.load(std::memory_order_acquire);
        const std::lock_guard<std::mutex> xrunLock(xrunMutex_);
        tracker_.restart(driverReference_, XrunTracker::now(), XrunTracker::PendingCuts::CountAsLost);
    }

    base_.effectiveBufferSize = setup.bufferSize;
    base_.measuredPeriodMs = static_cast<float>(1000.0 * setup.bufferSize / setup.sampleRate);
    base_.numInputs = static_cast<int>(activeInputs_.size());
    base_.numOutputs = static_cast<int>(activeOutputs_.size());
    if (options_.loopback.enabled) // WS-054: como JUCE, un buffer por lado más el conversor declarado
    {
        base_.inputLatencySamples = setup.bufferSize + options_.loopback.reportedInputSamples;
        base_.outputLatencySamples = setup.bufferSize + options_.loopback.reportedOutputSamples;
    }
    base_.state = EngineState::Running;
    opens_.fetch_add(1, std::memory_order_acq_rel);
    openedRate_.store(setup.sampleRate, std::memory_order_release);
    startStream();
    notify();
    opening_.store(false, std::memory_order_release);
    return OpenResult{true, {}, status()};
}

void SimulatedAudioEngine::close()
{
    const StreamLock lock(streamMutex_, reconfiguring_); // WS-060 (b), WS-065
    const bool wasOpen = base_.state != EngineState::Closed;
    stopStream();
    openedRate_.store(0.0, std::memory_order_release);
    core_.setRenderer(nullptr);
    if (rendererPrepared_ && renderer_ != nullptr)
        renderer_->releaseRender();
    rendererPrepared_ = false;
    core_.xruns().resetCounters();
    {
        // WS-153: lo que quede en la cola pasa al tracker; lo que nadie pidió (stream ya en marcha) cuenta como
        // perdido.
        const auto now = XrunTracker::now();
        const std::lock_guard<std::mutex> xrunLock(xrunMutex_);
        EngineEvent event;
        while (core_.popEvent(event))
            tracker_.onEvent(event, now);
        tracker_.restart(driverXruns_.load(std::memory_order_acquire), now, XrunTracker::PendingCuts::CountAsLost);
    }
    if (!wasOpen)
        return;
    if (base_.state == EngineState::Running)
        closes_.fetch_add(1, std::memory_order_acq_rel);
    base_ = AudioEngineStatus{};
    notify();
}

void SimulatedAudioEngine::startStream()
{
    position_ = 0;
    // WS-054: el bucle empieza vacío con cada stream (la posición vuelve a 0).
    std::fill(loopRing_.begin(), loopRing_.end(), 0.0f);
    loopChange_ = 0;
    loopExtra_ = options_.loopback.extraDelaySamples;
    loopHpX_ = 0.0f;
    loopHpY_ = 0.0f;
    loopNoise_ = options_.loopback.noiseSeed != 0 ? options_.loopback.noiseSeed : 1u;
    if (!optionFaultsArmed_) // WS-153: los fallos de las opciones cuentan desde el primer arranque del stream
    {
        optionFaultsArmed_ = true;
        armFaults(options_.faults, steadyClockNs());
    }
    core_.aboutToStart();
    streaming_.store(true, std::memory_order_release);
    if (options_.realtime)
    {
#if defined(_WIN32)
        (void)mmcssApi(); // WS-112: LoadLibrary en el hilo que abre, nunca en el de audio
#endif
        mmcssActive_.store(false, std::memory_order_release);
        stopThread_.store(false, std::memory_order_release);
        thread_ = std::thread([this] { threadLoop(); });
    }
}

void SimulatedAudioEngine::stopStream()
{
    streaming_.store(false, std::memory_order_release);
    if (thread_.joinable())
    {
        stopThread_.store(true, std::memory_order_release);
        thread_.join();
        stopThread_.store(false, std::memory_order_release);
    }
}

void SimulatedAudioEngine::setRenderer(AudioRenderer* renderer)
{
    const StreamLock lock(streamMutex_, reconfiguring_); // WS-060 (b): como JUCE, espera al bloque en curso (WS-065)
    if (renderer == renderer_)
        return;
    const bool streaming = streaming_.load(std::memory_order_acquire);
    if (streaming)
        stopStream(); // como JUCE: para el callback, cambia y rearranca
    core_.setRenderer(nullptr);
    if (rendererPrepared_ && renderer_ != nullptr)
        renderer_->releaseRender();
    rendererPrepared_ = false;
    renderer_ = renderer;
    if (streaming && renderer_ != nullptr)
    {
        renderer_->prepareToRender(spec_);
        rendererPrepared_ = true;
    }
    setCoreRenderer(renderer_);
    if (streaming)
        startStream();
}

// --- Estado
// --------------------------------------------------------------------------------------------------------------

AudioEngineStatus SimulatedAudioEngine::status() const
{
    auto s = base_;
    const auto x = core_.xruns().snapshot();
    s.overruns = x.overruns;
    s.callbackGaps = x.gaps;
    s.cpuLoad = x.cpuLoad;
    s.maxGapNs = x.windowMaxGapNs; // WS-112
    s.maxCallbackNs = x.windowMaxCallbackNs;
    s.peakGapNs = x.maxGapNs;
    s.peakCallbackNs = x.maxCallbackNs;
    // WS-153: el "driver" simulado (fallos Driver) y los clasificados
    if (s.state == EngineState::Running)
        s.driverXruns = static_cast<std::uint64_t>(
            std::max<std::int64_t>(0, driverXruns_.load(std::memory_order_acquire) - driverReference_));
    s.overloads = x.overloads;
    s.lateCallbacks = x.lateCallbacks;
    s.interruptions = x.interruptions;
    const std::lock_guard<std::mutex> xrunLock(xrunMutex_);
    s.driverCuts = tracker_.driverCuts();
    s.startupXruns = x.startupXruns + tracker_.startupDriverXruns();
    s.lostXruns = lostBase_.load(std::memory_order_relaxed) + core_.droppedEvents() + tracker_.lostCuts();
    return s;
}

void SimulatedAudioEngine::resetCounters()
{
    core_.xruns().resetCounters();
    driverReference_ = driverXruns_.load(std::memory_order_acquire); // WS-153
    const std::lock_guard<std::mutex> xrunLock(xrunMutex_);
    tracker_.resetCounters();
}

std::size_t SimulatedAudioEngine::takeXrunCuts(std::vector<XrunCut>& out)
{
    // WS-153: aquí se vacía la cola del callback (el simulado no tiene temporizador propio), en main. La cola tiene un
    // solo consumidor: open()/close() también la vacían (core_.prepare()) con streamMutex_ tomado, así que sólo se
    // vacía si el candado está libre (try_to_lock, como el motor JUCE con el de enumeración); si no, se entregan los
    // ya clasificados y el resto llega en la llamada siguiente.
    const auto now = XrunTracker::now();
    const std::unique_lock<std::mutex> stream(streamMutex_, std::try_to_lock);
    const std::lock_guard<std::mutex> xrunLock(xrunMutex_);
    if (stream.owns_lock())
    {
        EngineEvent event;
        while (core_.popEvent(event))
            tracker_.onEvent(event, now);
        if (streaming_.load(std::memory_order_acquire))
            tracker_.onDriverCount(driverXruns_.load(std::memory_order_acquire), now);
    }
    tracker_.settle(now);
    return tracker_.take(out);
}

// --- WS-153: fallos provocados
// --------------------------------------------------------------------------------------------

void SimulatedAudioEngine::FaultStage::render(const DeviceBlock& block) noexcept
{
    const auto startNs = steadyClockNs();
    if (auto* renderer = inner.load(std::memory_order_acquire))
        renderer->render(block);
    const auto spin = spinNs.exchange(0, std::memory_order_acq_rel);
    if (spin > 0) // espera activa: el XrunDetector la mide como un callback largo (sobrecarga)
        while (steadyClockNs() - startNs < spin)
        {
        }
}

void SimulatedAudioEngine::setCoreRenderer(AudioRenderer* renderer) noexcept
{
    faultStage_.inner.store(renderer, std::memory_order_release);
    core_.setRenderer(&faultStage_);
}

std::size_t SimulatedAudioEngine::armFaults(const std::vector<SimulatedFault>& faults, std::int64_t originNs)
{
    std::size_t armed = 0;
    std::size_t slot = 0;
    for (const auto& fault : faults)
    {
        while (slot < faultSlots_.size() && faultSlots_[slot].armed.load(std::memory_order_acquire))
            ++slot;
        if (slot >= faultSlots_.size())
            break;
        auto& s = faultSlots_[slot];
        s.kind = fault.kind;
        s.atNs = originNs + static_cast<std::int64_t>(std::max(0, fault.atMs)) * 1'000'000;
        s.valueMs = std::max(0, fault.valueMs);
        s.armed.store(true, std::memory_order_release);
        ++armed;
    }
    return armed;
}

std::size_t SimulatedAudioEngine::injectFaults(const std::vector<SimulatedFault>& faults)
{
    return armFaults(faults, steadyClockNs());
}

void SimulatedAudioEngine::applyDueFaults() noexcept
{
    const auto now = steadyClockNs();
    for (auto& slot : faultSlots_)
    {
        if (!slot.armed.load(std::memory_order_acquire) || slot.atNs > now)
            continue;
        switch (slot.kind)
        {
        case SimulatedFault::Kind::Overload:
            faultStage_.spinNs.fetch_add(static_cast<std::int64_t>(slot.valueMs) * 1'000'000,
                                         std::memory_order_acq_rel);
            break;
        case SimulatedFault::Kind::Late:
            // Fallo provocado, sólo en el simulado: el hilo no corre durante `valueMs`, como un sistema que no lo
            // despierta a tiempo.
            std::this_thread::sleep_for(std::chrono::milliseconds(slot.valueMs));
            break;
        case SimulatedFault::Kind::Driver:
            driverXruns_.fetch_add(std::max(1, slot.valueMs), std::memory_order_acq_rel);
            break;
        }
        slot.armed.store(false, std::memory_order_release);
    }
}

void SimulatedAudioEngine::setListener(AudioEngineListener* listener)
{
    listener_ = listener;
}

MeterSource& SimulatedAudioEngine::physicalMeters()
{
    return core_.meters();
}

bool SimulatedAudioEngine::hasControlPanel() const
{
    return false;
}

void SimulatedAudioEngine::showControlPanel()
{
}

void SimulatedAudioEngine::notify()
{
    if (listener_ != nullptr)
        listener_->audioEngineStatusChanged(status());
}

void SimulatedAudioEngine::failNextOpens(std::string error)
{
    openError_ = std::move(error);
}

// --- Audio
// ---------------------------------------------------------------------------------------------------------------

void SimulatedAudioEngine::processOne(int numSamples) noexcept
{
    applyDueFaults(); // WS-153: sólo hace algo con fallos armados (tests, BACKLINEDSP_SIM_FAULTS)
    const int n = std::clamp(numSamples, 1, kMaxSimulatedBlock);
    for (std::size_t i = 0; i < activeInputs_.size(); ++i)
    {
        float* dst = inBuffers_[i].data();
        if (static_cast<int>(i) == loopInIndex_) // WS-054: lo que vuelve por el cable
        {
            loopInput(dst, n);
            continue;
        }
        const int channel = activeInputs_[i] + 1;
        for (int s = 0; s < n; ++s)
            dst[s] = options_.input(channel, position_ + s);
    }
    core_.process(inPtrs_.data(), static_cast<int>(inPtrs_.size()), outPtrs_.data(), static_cast<int>(outPtrs_.size()),
                  n, 0);
    loopOutput(n); // WS-054
    if (capturing_.load(std::memory_order_acquire))
    {
        const std::size_t room = capture_.empty() ? 0 : capture_.front().size() - captureFill_;
        const std::size_t count = std::min<std::size_t>(room, static_cast<std::size_t>(n));
        for (std::size_t c = 0; c < capture_.size() && c < outBuffers_.size(); ++c)
            std::copy_n(outBuffers_[c].data(), count, capture_[c].data() + captureFill_);
        captureFill_ += count;
        if (captureFill_ >= (capture_.empty() ? 0 : capture_.front().size()))
            capturing_.store(false, std::memory_order_release);
    }
    position_ += n;
}

std::uint64_t SimulatedAudioEngine::renderBlocks(int count, int numSamples) noexcept
{
    if (options_.realtime)
        return 0;
    // WS-060 (b): open()/close()/setRenderer() en otro hilo reconfiguran los buffers: sin esperar, ningún bloque.
    // WS-065: y tienen prioridad: si alguno espera el candado, ni se intenta tomarlo (se le dejaría fuera).
    if (reconfiguring_.load(std::memory_order_acquire) > 0)
        return 0;
    const std::unique_lock<std::mutex> lock(streamMutex_, std::try_to_lock);
    if (!lock.owns_lock() || !streaming_.load(std::memory_order_acquire))
        return 0;
    const int n = numSamples > 0 ? numSamples : spec_.maxBlockSize;
    std::uint64_t done = 0;
    for (int b = 0; b < count; ++b)
    {
        // WS-065: también entre bloques (y antes del primero, por si se anunció justo tras la comprobación de arriba).
        if (reconfiguring_.load(std::memory_order_acquire) > 0)
            break;
        processOne(n);
        ++done;
    }
    return done;
}

void SimulatedAudioEngine::threadLoop()
{
#if defined(_WIN32)
    // WS-112: como un driver real, el hilo se registra en MMCSS («Pro Audio», prioridad normal de la tarea, igual que
    // el hilo WASAPI de JUCE); WS-107 vio saltos aislados del hilo simulado con sólo TIME_CRITICAL. Si MMCSS no está
    // (servicio parado), se queda en TIME_CRITICAL.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    const auto& mmcss = mmcssApi();
    HANDLE mmcssTask = nullptr;
    if (mmcss.setCharacteristics != nullptr)
    {
        DWORD taskIndex = 0;
        mmcssTask = mmcss.setCharacteristics(L"Pro Audio", &taskIndex);
        if (mmcssTask != nullptr && mmcss.setPriority != nullptr)
            mmcss.setPriority(mmcssTask, kAvrtPriorityNormal);
    }
    mmcssActive_.store(mmcssTask != nullptr, std::memory_order_release);
#endif
    PeriodTimer timer;
    const auto period = std::chrono::nanoseconds(
        static_cast<long long>(1.0e9 * static_cast<double>(spec_.maxBlockSize) / spec_.sampleRate));
#if defined(__APPLE__)
    // WS-240: el equivalente en macOS de MMCSS (ver applyTimeConstraintPolicy). No se une a ningún audio workgroup: el
    // simulado no tiene dispositivo.
    (void)applyTimeConstraintPolicy(period);
#endif
    auto next = std::chrono::steady_clock::now();
    while (!stopThread_.load(std::memory_order_acquire))
    {
        processOne(spec_.maxBlockSize);
        next += period;
        const auto now = std::chrono::steady_clock::now();
        if (next + 8 * period < now)
            next = now; // muy atrasado (depurador, suspensión): no recuperar a ráfagas
        timer.waitUntil(next);
    }
#if defined(_WIN32)
    if (mmcssTask != nullptr && mmcss.revert != nullptr)
        mmcss.revert(mmcssTask);
#endif
    mmcssActive_.store(false, std::memory_order_release);
}

void SimulatedAudioEngine::startCapture(std::size_t samplesPerChannel)
{
    capturing_.store(false, std::memory_order_release);
    capture_.assign(outBuffers_.size(), std::vector<float>(samplesPerChannel, 0.0f));
    captureFill_ = 0;
    capturing_.store(samplesPerChannel > 0 && !capture_.empty(), std::memory_order_release);
}

std::vector<float> SimulatedAudioEngine::captured(int channel) const
{
    for (std::size_t i = 0; i < activeOutputs_.size() && i < capture_.size(); ++i)
        if (activeOutputs_[i] + 1 == channel)
            return std::vector<float>(capture_[i].begin(),
                                      capture_[i].begin() + static_cast<std::ptrdiff_t>(captureFill_));
    return {};
}

// --- WS-054: cable salida -> entrada
// ------------------------------------------------------------------------------------

void SimulatedAudioEngine::prepareLoop()
{
    loopInIndex_ = -1;
    loopOutIndex_ = -1;
    loopRing_.clear();
    loopMask_ = 0;
    const auto& loop = options_.loopback;
    if (!loop.enabled)
        return;
    for (std::size_t i = 0; i < activeInputs_.size(); ++i)
        if (activeInputs_[i] + 1 == loop.input)
            loopInIndex_ = static_cast<int>(i);
    for (std::size_t i = 0; i < activeOutputs_.size(); ++i)
        if (activeOutputs_[i] + 1 == loop.output)
            loopOutIndex_ = static_cast<int>(i);
    if (loopInIndex_ < 0 || loopOutIndex_ < 0)
    {
        loopInIndex_ = -1; // sin los dos extremos abiertos no hay cable
        loopOutIndex_ = -1;
        return;
    }
    loopBaseDelay_ =
        2 * spec_.maxBlockSize + std::max(0, loop.reportedInputSamples) + std::max(0, loop.reportedOutputSamples);
    int maxExtra = std::max(0, loop.extraDelaySamples);
    for (const auto& change : loop.delayChanges)
        maxExtra = std::max(maxExtra, change.second);
    std::size_t size = 1;
    while (size < static_cast<std::size_t>(loopBaseDelay_ + maxExtra + kMaxSimulatedBlock + 1))
        size <<= 1;
    loopRing_.assign(size, 0.0f);
    loopMask_ = size - 1;
    loopHpR_ =
        loop.highPassHz > 0.0
            ? static_cast<float>(std::exp(-2.0 * std::numbers::pi * loop.highPassHz / std::max(1.0, spec_.sampleRate)))
            : 1.0f;
}

void SimulatedAudioEngine::loopInput(float* dst, int n) noexcept
{
    const auto& loop = options_.loopback;
    const auto& changes = loop.delayChanges;
    for (int s = 0; s < n; ++s)
    {
        const std::int64_t t = position_ + s;
        while (loopChange_ < changes.size() && changes[loopChange_].first <= t)
            loopExtra_ = changes[loopChange_++].second;
        const std::int64_t source = t - std::max<std::int64_t>(1, loopBaseDelay_ + loopExtra_);
        // Sólo lo ya escrito en esta vuelta del stream (con un bloque mayor que la vuelta, lo que aún no salió es 0).
        float x = source >= 0 && source < position_ ? loopRing_[static_cast<std::size_t>(source) & loopMask_] : 0.0f;
        x *= loop.gain;
        if (loop.highPassHz > 0.0)
        {
            const float y = x - loopHpX_ + loopHpR_ * loopHpY_;
            loopHpX_ = x;
            loopHpY_ = y;
            x = y;
        }
        if (loop.noiseLevel > 0.0f)
        {
            loopNoise_ ^= loopNoise_ << 13; // xorshift32: determinista y sin asignar
            loopNoise_ ^= loopNoise_ >> 17;
            loopNoise_ ^= loopNoise_ << 5;
            const float uniform = static_cast<float>(loopNoise_) * (2.0f / 4294967296.0f) - 1.0f;
            x += loop.noiseLevel * uniform;
        }
        dst[s] = x + loop.dcOffset;
    }
}

void SimulatedAudioEngine::loopOutput(int n) noexcept
{
    if (loopOutIndex_ < 0)
        return;
    const float* src = outBuffers_[static_cast<std::size_t>(loopOutIndex_)].data();
    for (int s = 0; s < n; ++s)
        loopRing_[static_cast<std::size_t>(position_ + s) & loopMask_] = src[s];
}

std::optional<SimulatedLoopback> parseSimulatedLoopback(std::string_view audio)
{
    constexpr std::string_view kPrefix = "simulated-loopback";
    if (audio.substr(0, kPrefix.size()) != kPrefix)
        return std::nullopt;
    auto rest = audio.substr(kPrefix.size());
    if (!rest.empty() && rest.front() != '=')
        return std::nullopt;
    SimulatedLoopback loop;
    loop.enabled = true;
    loop.noiseLevel = 0.0000631f; // -84 dBFS de pico: el fondo de un conversor real
    loop.highPassHz = 5.0;        // acoplamiento en alterna de la entrada
    if (rest.empty())
        return loop;
    rest.remove_prefix(1);
    int values[3] = {loop.output, loop.input, loop.extraDelaySamples};
    for (int i = 0; i < 3 && !rest.empty(); ++i)
    {
        const auto colon = rest.find(':');
        const auto part = rest.substr(0, colon);
        int value = 0;
        const auto [end, ec] = std::from_chars(part.data(), part.data() + part.size(), value);
        if (ec != std::errc{} || end != part.data() + part.size() || value < (i < 2 ? 1 : 0))
            return std::nullopt;
        values[i] = value;
        rest = colon == std::string_view::npos ? std::string_view{} : rest.substr(colon + 1);
    }
    if (!rest.empty())
        return std::nullopt;
    loop.output = values[0];
    loop.input = values[1];
    loop.extraDelaySamples = values[2];
    return loop;
}

std::optional<std::vector<SimulatedFault>> parseSimulatedFaults(std::string_view text)
{
    std::vector<SimulatedFault> faults;
    const auto number = [](std::string_view part, int& value)
    {
        const auto [end, ec] = std::from_chars(part.data(), part.data() + part.size(), value);
        return !part.empty() && ec == std::errc{} && end == part.data() + part.size() && value >= 0;
    };
    while (!text.empty())
    {
        const auto comma = text.find(',');
        const auto item = text.substr(0, comma);
        text = comma == std::string_view::npos ? std::string_view{} : text.substr(comma + 1);
        if (item.empty())
            continue;
        const auto at = item.find('@');
        if (at == std::string_view::npos)
            return std::nullopt;
        SimulatedFault fault;
        const auto kind = item.substr(0, at);
        if (kind == "overload")
            fault.kind = SimulatedFault::Kind::Overload;
        else if (kind == "late")
            fault.kind = SimulatedFault::Kind::Late;
        else if (kind == "driver")
            fault.kind = SimulatedFault::Kind::Driver;
        else
            return std::nullopt;
        auto rest = item.substr(at + 1);
        const auto colon = rest.find(':');
        if (!number(rest.substr(0, colon), fault.atMs))
            return std::nullopt;
        if (colon != std::string_view::npos && !number(rest.substr(colon + 1), fault.valueMs))
            return std::nullopt;
        if (colon == std::string_view::npos)
            fault.valueMs = fault.kind == SimulatedFault::Kind::Driver ? 1 : 0;
        if (fault.kind != SimulatedFault::Kind::Driver && fault.valueMs <= 0)
            return std::nullopt; // una sobrecarga o un retraso de 0 ms no provoca nada
        faults.push_back(fault);
    }
    return faults;
}

std::unique_ptr<AudioEngine> createSimulatedAudioEngine(SimulatedAudioOptions options)
{
    return std::make_unique<SimulatedAudioEngine>(std::move(options));
}
} // namespace backlinedsp::audio_detail
