#pragma once

// AudioEngine sin hardware (WS-056): un único dispositivo dúplex "BacklineDSP Simulated I/O" en el backend "Simulated".
// El cuerpo del callback es el mismo AudioCallbackCore que usa el motor JUCE (medidores físicos, xruns y cpuLoad
// reales sobre el renderer), así que el grafo y el motor se prueban igual que con un driver. Dos modos:
//  - tiempo real (`--headless --audio=simulated`, checklist sin interfaz): un hilo propio entrega un bloque por periodo
//    del buffer con un temporizador de alta resolución; hace de hilo de audio.
//  - manual (tests): no hay hilo; el test llama a renderBlocks() desde el hilo que hace de audio, mientras main manda
//    comandos, y puede grabar las salidas en un buffer preasignado.
// Las entradas llevan una señal sintética (por defecto una senoide distinta por canal a -18 dBFS). Sondas: probeAsync
// entrega en el pumpProbes() siguiente, nunca dentro de la llamada. No es API pública.
//
// WS-060 (b): open()/close() pueden llamarse desde el hilo de dispositivos del AudioHost (con el renderer y el listener
// ya soltados por main); `openDelayMs` simula lo que tarda un driver real en abrir (WASAPI y la sonda de cadencia de
// WS-010: 1,5-5 s). En modo manual, renderBlocks() no se cruza con open()/close()/setRenderer(): si uno está en curso
// devuelve 0, como un driver que aún no entrega bloques.
// WS-065: y les cede el paso. open()/close()/setRenderer() se anuncian antes de esperar el candado y renderBlocks() no
// empieza bloques mientras haya alguno anunciado, así que esperan como mucho el bloque en curso. Sin eso, un hilo de
// audio que entrega bloques sin pausa (el driver manual de los tests) recuperaba el candado nada más soltarlo
// (std::mutex no es justo) y main o el hilo de dispositivos esperaban segundos: hasta 5,7 s por un open() de 20 ms.

#include "audio/AudioCallbackCore.h"
#include "audio/XrunTracker.h" // WS-153
#include "backlinedsp/audio/AudioEngine.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace backlinedsp::audio_detail
{
/// Nombre del backend y del dispositivo simulados.
inline constexpr std::string_view kSimulatedBackend = "Simulated";
inline constexpr std::string_view kSimulatedDevice = "BacklineDSP Simulated I/O";
/// WS-230 (b): nombre que tenía antes de renombrar el producto. Las sesiones y las preferencias guardadas con él siguen
/// resolviendo este dispositivo (se acepta como alias; el nombre que se publica es siempre el nuevo).
inline constexpr std::string_view kLegacySimulatedDevice = "Workstage Simulated I/O";
[[nodiscard]] constexpr bool isSimulatedDeviceName(std::string_view name) noexcept
{
    return name == kSimulatedDevice || name == kLegacySimulatedDevice;
}
/// WS-252 (a2): segundo dispositivo de SALIDA simulado (sólo si SimulatedAudioOptions::secondDeviceOutputs > 0), para
/// probar sin hardware el cambio de dispositivo de salida con la escucha designada.
inline constexpr std::string_view kSimulatedDeviceB = "BacklineDSP Simulated I/O B";

/// Señal de una entrada simulada: (canal físico desde 1, muestra absoluta desde que se abrió) -> valor. Se llama en el
/// hilo de audio: no debe asignar ni bloquear. @thread audio @owner valor @blocking rt
using SimulatedInputFn = std::function<float(int channel, std::int64_t sample)>;

/// WS-054: cable simulado de una salida física a una entrada física (medida de loopback sin hardware). Modela un
/// dispositivo dúplex: lo escrito en la salida en el bloque k suena durante el periodo siguiente y se entrega en la
/// entrada un periodo después, así que la vuelta es 2 x buffer + conversores declarados + `extraDelaySamples`. Con el
/// bucle activo el simulado informa la latencia como JUCE (buffer + conversores por lado; ver JUCE WASAPI y CoreAudio),
/// de modo que lo medido menos lo informado es `extraDelaySamples`. La entrada del bucle sustituye a la señal sintética
/// de ese canal: ganancia del cable, paso alto de primer orden (acoplamiento en alterna), ruido uniforme determinista y
/// offset DC del conversor. Todo se reserva en open(); el hilo de audio no asigna. @thread main @owner valor
/// @blocking no
struct SimulatedLoopback
{
    bool enabled = false;
    int output = 1;                ///< salida física (desde 1) conectada...
    int input = 1;                 ///< ...a esta entrada física (desde 1); si alguna no está abierta, no hay bucle
    int extraDelaySamples = 0;     ///< retardo que nadie declara (lo que la medida debe ver como añadido)
    int reportedInputSamples = 0;  ///< conversor de entrada declarado por el "driver", además del buffer
    int reportedOutputSamples = 0; ///< conversor de salida declarado, además del buffer
    float gain = 1.0f;             ///< ganancia lineal del cable
    float noiseLevel = 0.0f;       ///< pico del ruido uniforme sumado en la entrada (lineal; 0 = sin ruido)
    float dcOffset = 0.0f;         ///< offset DC del conversor de entrada
    double highPassHz = 0.0;       ///< corte del paso alto; 0 = sin filtro
    std::uint32_t noiseSeed = 0x2545F491u;
    /// Cambios del retardo extra programados: desde la muestra de entrada absoluta `first` vale `second` (ordenados).
    /// Simulan un driver que pierde o repite un bloque (el valor atípico de la mediana).
    std::vector<std::pair<std::int64_t, int>> delayChanges;
};

/// WS-153: fallo provocado en el dispositivo simulado, para probar los cortes de audio sin hardware (tests y
/// `BACKLINEDSP_SIM_FAULTS`). Sólo el simulado: el motor real nunca lo usa. @thread main @owner valor @blocking no
struct SimulatedFault
{
    enum class Kind : std::uint8_t
    {
        Overload, ///< el bloque tarda `valueMs` de más dentro del callback (espera activa: como un plugin pesado)
        Late,     ///< el bloque empieza `valueMs` tarde (el hilo duerme antes del callback: como el sistema)
        Driver    ///< el contador de xruns del "driver" sube `valueMs` (1 si es 0)
    };
    Kind kind = Kind::Overload;
    int atMs = 0;    ///< desde el primer arranque del stream (opciones) o desde injectFaults(); 0 = el próximo bloque
    int valueMs = 0; ///< ver Kind
};

/// Configuración del dispositivo simulado. @thread main @owner valor @blocking no
struct SimulatedAudioOptions
{
    int inputs = 8;
    int outputs = 8;
    std::vector<double> sampleRates{44100.0, 48000.0, 96000.0};
    std::vector<int> bufferSizes{32, 64, 128, 256, 480, 512};
    bool realtime = true;   ///< hilo propio a la cadencia del buffer; false = renderBlocks() desde el test
    SimulatedInputFn input; ///< vacío = senoide de 110 Hz x canal a -18 dBFS
    int openDelayMs = 0;    ///< WS-060 (b): open() tarda esto (tras parar el stream anterior), en el hilo que la llame
    SimulatedLoopback loopback; ///< WS-054: cable salida -> entrada (desactivado por defecto)
    /// WS-153: fallos programados desde el primer arranque del stream (cada uno una sola vez en la vida del motor).
    std::vector<SimulatedFault> faults;
    /// WS-252 (a2): salidas del segundo dispositivo de salida (kSimulatedDeviceB); 0 = no existe. Sus entradas son las
    /// del primero (se abre con la entrada de kSimulatedDevice y la salida de éste).
    int secondDeviceOutputs = 0;
};

/// WS-153: máximo de fallos armados a la vez (huecos fijos: el hilo de audio no asigna).
inline constexpr std::size_t kSimulatedFaultSlots = 32;

/// @thread main salvo renderBlocks() (hilo de audio del test) @owner composition root del motor o el test
/// @blocking ver AudioEngine
class SimulatedAudioEngine final : public AudioEngine
{
public:
    explicit SimulatedAudioEngine(SimulatedAudioOptions options = {});
    ~SimulatedAudioEngine() override;

    SimulatedAudioEngine(const SimulatedAudioEngine&) = delete;
    SimulatedAudioEngine& operator=(const SimulatedAudioEngine&) = delete;

    // --- AudioEngine ------------------------------------------------------------------------------------------------
    std::vector<std::string> listBackends() override;
    std::vector<AudioDeviceInfo> listDevices(std::string_view backend) override;
    AudioBackendDevices listDeviceNames(std::string_view backend) override;
    AudioDeviceDescription describeDevice(const AudioDeviceSetup& setup) override;
    ProbeId probeAsync(const AudioDeviceSetup& setup, DeviceProbeCallback callback) override;
    bool cancelProbe(ProbeId id) override;
    std::size_t pumpProbes() override;
    OpenResult open(const AudioDeviceSetup& setup) override;
    void close() override;
    void setRenderer(AudioRenderer* renderer) override;
    AudioEngineStatus status() const override;
    void resetCounters() override;
    void setListener(AudioEngineListener* listener) override;
    MeterSource& physicalMeters() override;
    bool hasControlPanel() const override;
    void showControlPanel() override;
    std::size_t takeXrunCuts(std::vector<XrunCut>& out) override; // WS-153

    // --- Tests ------------------------------------------------------------------------------------------------------
    /// WS-153: arma `faults` con `atMs` contado desde ahora (0 = el próximo bloque). Los que no quepan en
    /// kSimulatedFaultSlots se ignoran; devuelve cuántos se armaron. @thread main @blocking no
    std::size_t injectFaults(const std::vector<SimulatedFault>& faults);

    /// WS-153: xruns del "driver" simulado acumulados (los fallos Driver). @thread any @blocking rt
    [[nodiscard]] std::int64_t driverXrunCount() const noexcept
    {
        return driverXruns_.load(std::memory_order_acquire);
    }

    /// Modo manual: procesa `count` bloques de `numSamples` muestras (0 = el buffer abierto). Devuelve cuántos procesó
    /// (0 si el dispositivo no está abierto o se está abriendo, cerrando o cambiando de renderer en otro hilo). No
    /// asigna ni espera (`try_lock`). WS-065: si un open()/close()/setRenderer() espera el candado, no empieza ningún
    /// bloque (para tras el que está en curso, así que puede devolver menos de `count`).
    /// @thread audio (un solo hilo a la vez) @blocking rt
    std::uint64_t renderBlocks(int count, int numSamples = 0) noexcept;

    /// Reserva `samplesPerChannel` muestras por salida abierta y empieza a grabar desde el próximo bloque; al llenarse
    /// deja de grabar. @thread main, sin bloques en curso @owner reserva la memoria @blocking no (asigna)
    void startCapture(std::size_t samplesPerChannel);

    /// Muestras grabadas de la salida física `channel` (desde 1; vacío si no está abierta). @thread main, sin bloques
    /// en curso @owner copia @blocking no
    std::vector<float> captured(int channel) const;

    /// Las próximas aperturas fallan con `error` (vacío = vuelven a funcionar). @thread main, sin open() en curso
    /// @blocking no
    void failNextOpens(std::string error);

    /// Aperturas y cierres hechos (tests de fugas). @thread any @blocking no
    [[nodiscard]] int openCount() const noexcept
    {
        return opens_.load(std::memory_order_acquire);
    }
    [[nodiscard]] int closeCount() const noexcept
    {
        return closes_.load(std::memory_order_acquire);
    }
    /// WS-060 (b): ¿hay un open() en curso (dentro del retardo o configurando)? @thread any @blocking no
    [[nodiscard]] bool opening() const noexcept
    {
        return opening_.load(std::memory_order_acquire);
    }
    /// WS-065: ¿hay un open()/close()/setRenderer() esperando el candado o dentro? Mientras tanto renderBlocks() no
    /// empieza bloques. @thread any @blocking no
    [[nodiscard]] bool reconfiguring() const noexcept
    {
        return reconfiguring_.load(std::memory_order_acquire) > 0;
    }
    /// WS-112: ¿el hilo de tiempo real está registrado en MMCSS «Pro Audio»? false en modo manual, fuera de Windows o
    /// si MMCSS no está disponible (el hilo queda en TIME_CRITICAL). @thread any @blocking rt
    [[nodiscard]] bool mmcssActive() const noexcept
    {
        return mmcssActive_.load(std::memory_order_acquire);
    }
    /// Configuración con la que está abierto. @thread main @blocking no
    [[nodiscard]] const AudioDeviceSetup& openedSetup() const noexcept
    {
        return setup_;
    }
    /// Bloques entregados al renderer desde la última apertura. @thread any @blocking rt
    [[nodiscard]] std::uint64_t blocksProcessed() const noexcept
    {
        return core_.blocksProcessed();
    }
    /// Muestra absoluta del próximo bloque (la que recibirá SimulatedInputFn). @thread main, sin bloques en curso
    [[nodiscard]] std::int64_t samplePosition() const noexcept
    {
        return position_;
    }

private:
    struct Pending
    {
        AudioDeviceSetup setup;
        DeviceProbeCallback callback;
        bool seen = false; ///< ya pasó un pumpProbes(): se entrega en el siguiente
    };

    /// WS-153: un fallo armado. Main escribe los campos y después `armed` (release); el audio lo lee (acquire), lo
    /// aplica y lo suelta (release). @thread main / audio
    struct FaultSlot
    {
        std::atomic<bool> armed{false};
        SimulatedFault::Kind kind = SimulatedFault::Kind::Overload;
        std::int64_t atNs = 0; ///< steadyClockNs() a partir del cual se aplica
        int valueMs = 0;
    };

    /// WS-153: renderer intermedio del core: reenvía al de verdad y, si hay una sobrecarga armada, espera dentro del
    /// callback (así la mide el XrunDetector como un plugin pesado). @thread audio salvo setInner (callback parado)
    class FaultStage final : public AudioRenderer
    {
    public:
        void prepareToRender(const RenderSpec&) override
        {
        }
        void releaseRender() override
        {
        }
        void render(const DeviceBlock& block) noexcept override;
        std::atomic<AudioRenderer*> inner{nullptr};
        std::atomic<std::int64_t> spinNs{0};
    };

    AudioDeviceDescription describeSimulated(const AudioDeviceSetup& setup) const;
    void stopStream();
    void startStream();
    void processOne(int numSamples) noexcept;
    void threadLoop();
    void notify();
    void prepareLoop(); // WS-054
    void loopInput(float* dst, int n) noexcept;
    void loopOutput(int n) noexcept;
    void setCoreRenderer(AudioRenderer* renderer) noexcept; // WS-153: siempre a través de faultStage_
    std::size_t armFaults(const std::vector<SimulatedFault>& faults, std::int64_t originNs);
    void applyDueFaults() noexcept; // WS-153: audio, antes de cada bloque

    SimulatedAudioOptions options_;
    AudioCallbackCore core_;
    FaultStage faultStage_; ///< WS-153
    std::array<FaultSlot, kSimulatedFaultSlots> faultSlots_{};
    bool optionFaultsArmed_ = false;           ///< WS-153: los de las opciones se arman en el primer arranque
    std::atomic<std::int64_t> driverXruns_{0}; ///< WS-153: contador del "driver"
    std::int64_t driverReference_ = 0;         ///< WS-153: driverXruns desde la apertura o resetCounters()
    mutable std::mutex xrunMutex_;             ///< WS-153: el tracker (main y el hilo de dispositivos)
    XrunTracker tracker_;                      ///< WS-153
    std::atomic<std::uint64_t> lostBase_{0};   ///< WS-153: eventos que tiró la cola antes de cada prepare()
    AudioEngineListener* listener_ = nullptr;
    AudioRenderer* renderer_ = nullptr;
    bool rendererPrepared_ = false;
    AudioDeviceSetup setup_;
    AudioEngineStatus base_;
    RenderSpec spec_{};
    std::string openError_;
    std::atomic<int> opens_{0};
    std::atomic<int> closes_{0};
    std::atomic<bool> opening_{false};
    std::atomic<double> openedRate_{0.0}; ///< tasa abierta para describeSimulated() desde main (sondas)
    /// WS-060 (b): open()/close()/setRenderer() lo toman; renderBlocks() lo intenta (modo manual, sin esperar).
    std::mutex streamMutex_;
    /// WS-065: open()/close()/setRenderer() que esperan streamMutex_ o lo tienen (StreamLock en el .cpp): con alguno,
    /// renderBlocks() no empieza bloques y el que espera entra tras el bloque en curso.
    std::atomic<int> reconfiguring_{0};

    // Buffers del "driver": canales activos compactados, como los entrega JUCE.
    std::vector<int> activeInputs_; ///< físicos desde 0
    std::vector<int> activeOutputs_;
    std::vector<std::vector<float>> inBuffers_;
    std::vector<std::vector<float>> outBuffers_;
    std::vector<const float*> inPtrs_;
    std::vector<float*> outPtrs_;
    std::int64_t position_ = 0; ///< sólo audio
    std::vector<std::vector<float>> capture_;
    std::size_t captureFill_ = 0; ///< sólo audio mientras se graba
    std::atomic<bool> capturing_{false};

    std::atomic<bool> streaming_{false};
    std::atomic<bool> stopThread_{false};
    std::atomic<bool> mmcssActive_{false}; ///< WS-112
    std::thread thread_;

    std::map<ProbeId, Pending> probes_;
    ProbeId nextProbe_ = 1;

    // --- WS-054: cable salida -> entrada (open() lo prepara; el hilo de audio sólo lee y escribe el anillo) ---
    int loopInIndex_ = -1;        ///< índice en activeInputs_ de la entrada del bucle; -1 = sin bucle
    int loopOutIndex_ = -1;       ///< índice en activeOutputs_ de la salida del bucle
    int loopBaseDelay_ = 0;       ///< 2 x buffer + conversores declarados
    std::vector<float> loopRing_; ///< historia de la salida del bucle, potencia de 2
    std::size_t loopMask_ = 0;
    std::size_t loopChange_ = 0; ///< siguiente cambio de retardo programado
    int loopExtra_ = 0;
    float loopHpX_ = 0.0f;
    float loopHpY_ = 0.0f;
    float loopHpR_ = 1.0f;
    std::uint32_t loopNoise_ = 1;
};

/// WS-054: `--audio=simulated-loopback[=<salida>:<entrada>:<extra>]` (canales físicos desde 1, extra en muestras;
/// por defecto 1:1:0), con ruido de -84 dBFS y paso alto de 5 Hz. nullopt si `audio` no es esa forma.
/// @thread any @owner valor @blocking no
std::optional<SimulatedLoopback> parseSimulatedLoopback(std::string_view audio);

/// WS-153: `BACKLINEDSP_SIM_FAULTS`: lista separada por comas de `<tipo>@<ms>[:<valor>]`, con tipo `overload`, `late` o
/// `driver` y los ms contados desde el primer arranque del stream (p. ej. `overload@300:6,late@4000:40,driver@8000`).
/// nullopt si algo no encaja; vacío si `text` está vacío. @thread any @owner valor @blocking no
std::optional<std::vector<SimulatedFault>> parseSimulatedFaults(std::string_view text);

/// Motor simulado en tiempo real (`--audio=simulated`). @thread main @owner el llamante @blocking no
std::unique_ptr<AudioEngine> createSimulatedAudioEngine(SimulatedAudioOptions options = {});
} // namespace backlinedsp::audio_detail
