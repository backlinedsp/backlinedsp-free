#pragma once

// Medida de loopback de latencia por el dispositivo (WS-054). Con un cable de una salida física a una entrada física,
// emite un impulso por la salida elegida y detecta su llegada en la entrada elegida dentro del callback; cuenta las
// muestras entre las dos con el mismo contador (entrada y salida de un bloque comparten posición), así que el retardo
// es la vuelta completa que ve el host: buffers, conversores, cable y lo que nadie declare.
//
// Es un AudioRenderer decorador: AudioHost lo instala como renderer del AudioEngine y envuelve al grafo (`inner`), sin
// tocarlo. En reposo sólo reenvía las tres llamadas al grafo. Armado (como mucho kLoopbackBudgetMs de salida ocupada):
//  - antes del grafo le pasa una tabla de entradas propia en la que la entrada elegida llega atenuada a 0 (el retorno
//    del impulso no entra en la sesión); tras el grafo sobrescribe la salida elegida con la señal de prueba. El resto
//    de canales sigue igual. Rampa de kLoopbackRampMs al entrar y al salir en esos dos canales.
//  - por repetición: kLoopbackPreSilenceMs de silencio (en su segunda mitad se mide el fondo: media = offset DC, pico
//    de |x - DC| = ruido), impulso de una muestra a `levelDb` (de -40 a -6 dBFS) y escucha hasta kLoopbackListenMs: la
//    llegada es el máximo de |x - DC| en los kLoopbackPeakWindowMs que siguen al primer cruce del umbral
//    max(kLoopbackThresholdOverNoise x pico de fondo, kLoopbackMinThreshold). Sin cruce: NoSignal.
//  - kLoopbackRepetitions repeticiones y mediana (con un número par, la menor de las dos centrales).
// Hilos: main arma con start() y recoge con poll(); el audio pasa Armed -> Running con CAS antes de leer la
// configuración y publica Finished tras escribir el resultado. prepareToRender()/releaseRender() (callback parado)
// abortan la medida en curso. Nada se asigna ni se bloquea en render(): los buffers se reservan en prepareToRender().
// No es API pública.

#include "backlinedsp/audio/AudioEngine.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <vector>

namespace backlinedsp::audio_detail
{
inline constexpr int kLoopbackRepetitions = 3;      ///< repeticiones por medida (mediana)
inline constexpr int kLoopbackMaxRepetitions = 5;   ///< tope de LoopbackConfig::repetitions
inline constexpr float kLoopbackMaxLevelDb = -6.0f; ///< nivel máximo del impulso (protege la salida)
inline constexpr float kLoopbackMinLevelDb = -40.0f;
inline constexpr int kLoopbackPreSilenceMs =
    100;                                        ///< silencio antes de cada impulso; el fondo se mide en su mitad final
inline constexpr int kLoopbackListenMs = 1000;  ///< sin llegada en este tiempo desde el impulso: NoSignal
inline constexpr int kLoopbackBudgetMs = 2000;  ///< tope de salida ocupada por toda la medida (sin la rampa final)
inline constexpr int kLoopbackPeakWindowMs = 2; ///< tras el primer cruce del umbral se busca el pico este tiempo
inline constexpr int kLoopbackRampMs = 5;       ///< rampa de entrada y salida en los dos canales de la prueba
inline constexpr float kLoopbackThresholdOverNoise = 4.0f; ///< umbral = 4 x pico del fondo (+12 dB)
inline constexpr float kLoopbackMinThreshold = 0.001f;     ///< umbral mínimo: -60 dBFS
inline constexpr float kLoopbackSilenceDb = -140.0f;       ///< valor en dB de un nivel nulo

/// Qué medir. @thread main @owner valor @blocking rt
struct LoopbackConfig
{
    std::uint32_t ticket = 0; ///< lo devuelve el resultado: main descarta los de medidas que ya dio por perdidas
    int outputChannel = 0;    ///< salida física desde 0
    int inputChannel = 0;     ///< entrada física desde 0
    float levelDb = kLoopbackMaxLevelDb;    ///< se recorta a [kLoopbackMinLevelDb, kLoopbackMaxLevelDb]
    int repetitions = kLoopbackRepetitions; ///< se recorta a [1, kLoopbackMaxRepetitions]
};

/// Cómo terminó una medida. @thread any @owner valor @blocking rt
enum class LoopbackOutcome : std::uint8_t
{
    Done,         ///< al menos una repetición con llegada
    NoSignal,     ///< no volvió el impulso en kLoopbackListenMs: falta el cable o la entrada es otra
    Cancelled,    ///< cancel() con la medida en marcha
    Aborted,      ///< el stream se paró (prepareToRender/releaseRender) o llegó un bloque mayor de lo preparado
    ChannelClosed ///< la salida o la entrada elegida no llega en el bloque del driver (canal no abierto)
};

/// Resultado de una medida (trivialmente copiable: viaja del audio a main). @thread any @owner valor @blocking rt
struct LoopbackMeasurement
{
    std::uint32_t ticket = 0;
    LoopbackOutcome outcome = LoopbackOutcome::Aborted;
    int outputChannel = 0; ///< físico desde 0
    int inputChannel = 0;
    int repetitions = 0;                                    ///< repeticiones con llegada
    std::array<int, kLoopbackMaxRepetitions> lagsSamples{}; ///< retardo de cada una, en orden
    int latencySamples = 0;                                 ///< mediana de lagsSamples (Done)
    int spreadSamples = 0;                                  ///< máximo - mínimo de lagsSamples
    float peakDb = kLoopbackSilenceDb;       ///< Done: el pico de llegada más bajo; NoSignal: el máximo recibido
    float noiseFloorDb = kLoopbackSilenceDb; ///< pico del fondo (sin DC) más alto medido, en dBFS
    float confidenceDb = 0.0f;               ///< Done: la peor relación pico/fondo de las repeticiones
    std::int64_t elapsedSamples = 0;         ///< muestras que la medida ocupó la salida (con las rampas)
};

/// Resultado de LoopbackProbe::cancel(). @thread main @owner valor @blocking rt
enum class LoopbackCancelResult : std::uint8_t
{
    NotRunning, ///< no había medida armada ni en marcha
    Cancelled,  ///< estaba armada y el audio aún no la había tomado: no habrá resultado
    Requested   ///< en marcha: el audio la cierra en el bloque siguiente y poll() da Cancelled
};

/// @thread start/cancel/poll y prepareToRender/releaseRender: main; render: audio @owner AudioHost (o el test)
/// @blocking ver métodos
class LoopbackProbe final : public AudioRenderer
{
public:
    /// @thread main @owner no toma la propiedad de `inner` @blocking no
    explicit LoopbackProbe(AudioRenderer* inner = nullptr) noexcept;

    LoopbackProbe(const LoopbackProbe&) = delete;
    LoopbackProbe& operator=(const LoopbackProbe&) = delete;

    /// Renderer al que se reenvía (el grafo). @thread main, sin el probe registrado en un motor que corre
    /// @owner préstamo; debe vivir mientras el probe esté registrado @blocking rt
    void setInner(AudioRenderer* inner) noexcept;

    // --- AudioRenderer ----------------------------------------------------------------------------------------------
    /// Aborta la medida en curso, reserva los buffers del formato y prepara `inner`. @thread main, callback parado
    /// @blocking sí (asigna; lo que tarde `inner`)
    void prepareToRender(const RenderSpec& spec) override;
    /// @thread audio @blocking rt
    void render(const DeviceBlock& block) noexcept override;
    /// Aborta la medida en curso y libera `inner`. @thread main, callback parado @blocking sí (lo que tarde `inner`)
    void releaseRender() override;

    // --- Medida -----------------------------------------------------------------------------------------------------
    /// Arma una medida; el audio la empieza en el bloque siguiente. false si no está preparado o ya hay una armada, en
    /// marcha o sin recoger. @thread main @owner copia `config` @blocking rt
    bool start(const LoopbackConfig& config) noexcept;

    /// Cancela la medida armada o en marcha. @thread main @blocking rt
    LoopbackCancelResult cancel() noexcept;

    /// Resultado de la medida terminada (y el probe vuelve a reposo); nullopt si no hay. @thread main @owner copia
    /// @blocking rt
    std::optional<LoopbackMeasurement> poll() noexcept;

    /// ¿Hay una medida armada, en marcha o sin recoger? @thread main @blocking rt
    [[nodiscard]] bool busy() const noexcept;

    /// ¿Se llamó a prepareToRender() sin releaseRender() después? @thread main @blocking rt
    [[nodiscard]] bool prepared() const noexcept
    {
        return prepared_;
    }

private:
    enum class Phase : std::uint8_t
    {
        Idle,
        Armed,
        Running,
        Finished
    };

    enum class Stage : std::uint8_t
    {
        PreSilence, ///< silencio; en la segunda mitad se mide el fondo
        Emit,       ///< la muestra siguiente lleva el impulso y empieza la escucha
        Listen,     ///< se busca la llegada
        FadeIn      ///< medida cerrada: la rampa devuelve los dos canales al grafo
    };

    void abortFromMain() noexcept;
    bool begin(const DeviceBlock& block) noexcept;
    void runBlock(const DeviceBlock& block) noexcept;
    void finishNoise() noexcept;
    void recordRepetition() noexcept;
    void endMeasurement(LoopbackOutcome outcome) noexcept;

    AudioRenderer* inner_ = nullptr;
    bool prepared_ = false; ///< sólo main

    // Formato (main, callback parado).
    int maxBlock_ = 0;
    std::int64_t preSilence_ = 0;
    std::int64_t noiseWindow_ = 0;
    std::int64_t listen_ = 0;
    std::int64_t budget_ = 0;
    std::int64_t peakWindow_ = 0;
    float rampStep_ = 1.0f;
    std::vector<const float*> inputTable_; ///< entradas que ve `inner` durante la medida
    std::vector<float> scratchInput_;      ///< la entrada elegida atenuada por la rampa
    std::vector<float> gains_;             ///< ganancia del grafo en los dos canales, por muestra
    std::vector<float> probeOut_;          ///< señal de prueba, por muestra

    // Traspaso main <-> audio (sin candados: el callback nunca espera a main).
    std::atomic<Phase> phase_{Phase::Idle};
    std::atomic<bool> cancel_{false};
    static_assert(std::atomic<Phase>::is_always_lock_free && std::atomic<bool>::is_always_lock_free);
    LoopbackConfig config_;      ///< lo escribe main en Idle; lo lee el audio tras el CAS Armed -> Running
    LoopbackMeasurement result_; ///< lo escribe el audio en Running; lo lee main tras ver Finished

    // Estado de la medida (sólo audio mientras Running; main con el callback parado).
    LoopbackConfig cfg_;
    Stage stage_ = Stage::PreSilence;
    float amplitude_ = 0.0f;
    float gain_ = 1.0f;
    std::int64_t pos_ = 0;          ///< muestras desde que empezó la medida
    std::int64_t stageSamples_ = 0; ///< muestras en el silencio en curso
    std::int64_t emitPos_ = 0;
    std::int64_t crossPos_ = 0;
    std::int64_t peakPos_ = 0;
    bool crossed_ = false;
    float peak_ = 0.0f;
    float maxSeen_ = 0.0f;
    double noiseSum_ = 0.0;
    float noiseMin_ = 0.0f;
    float noiseMax_ = 0.0f;
    std::int64_t noiseCount_ = 0;
    float dc_ = 0.0f;
    float noisePeak_ = 0.0f;
    float threshold_ = kLoopbackMinThreshold;
    float minPeak_ = 0.0f;  ///< el pico de llegada más bajo de las repeticiones
    float maxNoise_ = 0.0f; ///< el fondo más alto de las repeticiones
    float minConfidenceDb_ = 0.0f;
};

/// Nivel lineal en dBFS; kLoopbackSilenceDb para niveles nulos o no finitos. @thread any @blocking rt
[[nodiscard]] float loopbackLevelDb(float linear) noexcept;
} // namespace backlinedsp::audio_detail
