#pragma once

// Controles de host del grafo (ADR-0006 §5 y anexo A): bloques estables por ChannelId (trim), NodeId (Send) y PluginId
// (bypass) que posee AudioGraph y que los CompiledGraph sólo referencian. Main publica el valor destino en una palabra
// atómica con número de secuencia; el audio lo sigue con una rampa lineal corta y escribe los medidores del punto.
// Cambiar un control no recompila y un grafo nuevo hereda el bloque sin copiarlo. No es API pública.

#include "graph/GainRange.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define BACKLINEDSP_GRAPH_SSE2 1
#else
#define BACKLINEDSP_GRAPH_SSE2 0
#endif

namespace backlinedsp::graph_detail
{
/// Duración de la rampa de ganancia, mute y bypass de host ("rampa corta", ADR-0006 anexo A). Es independiente del
/// tamaño de bloque. Ajustar tras WS-020.
inline constexpr int kHostControlRampMs = 10;

/// Constante de tiempo del RMS de los medidores de canal y plugin (Meters.h: "ventana de ~300 ms"). Media exponencial
/// de los cuadrados, sin tramos: cabe en un float por lane.
inline constexpr double kMeterRmsTimeConstantMs = 300.0;

/// Muestras de la rampa de host a `sampleRate`. @thread any @blocking rt
[[nodiscard]] inline int hostRampSamples(double sampleRate) noexcept
{
    return std::max(1, static_cast<int>(std::lround(sampleRate * kHostControlRampMs / 1000.0)));
}

// --- WS-050 ---
/// Duración del cruce seco/procesado del botón de pánico (AudioGraph::setPanic) en cada plugin y del silenciado de los
/// envíos a bus. Más corta que la rampa de host: el pánico tiene que sonar "al instante" pero sin clic (a 48 kHz, 240
/// muestras: una diferencia de 1,0 entre seco y procesado da saltos de 0,004 por muestra en lugar de 1,0).
inline constexpr int kPanicRampMs = 5;

/// Muestras de la rampa del pánico a `sampleRate`. @thread any @blocking rt
[[nodiscard]] inline int panicRampSamples(double sampleRate) noexcept
{
    return std::max(1, static_cast<int>(std::lround(sampleRate * kPanicRampMs / 1000.0)));
}

/// Destino efectivo del bypass de un plugin: con el pánico, seco (1) sea cual sea su bypass propio.
/// @thread any @blocking rt
[[nodiscard]] constexpr float effectiveBypass(float own, bool panic) noexcept
{
    return panic ? 1.0f : own;
}

/// Destino efectivo de la ganancia de un envío a bus: con el pánico, silencio (0). @thread any @blocking rt
[[nodiscard]] constexpr float effectiveSendGain(float own, bool panic) noexcept
{
    return panic ? 0.0f : own;
}
// --- fin WS-050 ---

// WS-186: el fondo de las ganancias de host (kSilentGainDb) vive en GainRange.h junto al tope de WS-188 (kMaxGainDb).

/// Ganancia lineal de un control: 0 con mute o con `gainDb` <= kSilentGainDb (WS-186; también con NaN, que así nunca
/// llega al audio); si no, 10^(min(gainDb, kMaxGainDb)/20). WS-188: el tope es la red de seguridad de lo que no pasó
/// por el editor de sesión (un valor absurdo de +1000 dB daría 10^50, infinito en float): como mucho 10^(6/20), finito.
/// Se calcula en main al publicar la palabra de control (y al preparar un recall): el audio sólo sigue la rampa de host
/// hacia ese valor, así que entrar y salir del silencio no hace clic. @thread any @blocking rt
[[nodiscard]] inline float linearGain(float gainDb, bool mute) noexcept
{
    if (mute || !(gainDb > kSilentGainDb))
        return 0.0f;
    return static_cast<float>(std::pow(10.0, static_cast<double>(std::min(gainDb, kMaxGainDb)) / 20.0));
}

/// Valor publicado por main: número de secuencia en los 32 bits altos y los bits del float en los 32 bajos. Main hace
/// store con su secuencia más nueva al mover un control. Los valores de un recall se escriben con CAS y sólo si su
/// secuencia es más nueva que la publicada: el audio al aplicarlo y main al reconciliar uno que el audio no pudo
/// aplicar entero. Así un control movido después del recall gana a éste, uno anterior pierde y la palabra nunca
/// retrocede. @thread main escribe (store y CAS), audio lee (y CAS en recall) @owner bloque de control @blocking rt
class ControlWord
{
public:
    [[nodiscard]] static constexpr std::uint64_t pack(std::uint32_t seq, float value) noexcept
    {
        return (std::uint64_t{seq} << 32) | std::bit_cast<std::uint32_t>(value);
    }

    [[nodiscard]] static constexpr std::uint32_t seqOf(std::uint64_t word) noexcept
    {
        return static_cast<std::uint32_t>(word >> 32);
    }

    [[nodiscard]] static constexpr float valueOf(std::uint64_t word) noexcept
    {
        return std::bit_cast<float>(static_cast<std::uint32_t>(word & 0xFFFF'FFFFull));
    }

    /// ¿La secuencia `a` es posterior a `b`? (aritmética modular: soporta la vuelta de 32 bits).
    [[nodiscard]] static constexpr bool newer(std::uint32_t a, std::uint32_t b) noexcept
    {
        return static_cast<std::int32_t>(a - b) > 0;
    }

    /// @thread main @blocking rt
    void store(std::uint64_t word) noexcept
    {
        word_.store(word, std::memory_order_release);
    }

    /// @thread any @blocking rt
    [[nodiscard]] std::uint64_t load() const noexcept
    {
        return word_.load(std::memory_order_acquire);
    }

    /// Recall: publica `word` si su secuencia es más nueva que la vigente. Devuelve si la aplicó.
    /// @thread audio o main @blocking rt (CAS lock-free; sólo reintenta si la palabra cambió entre medias)
    bool applyIfNewer(std::uint64_t word) noexcept
    {
        std::uint64_t current = load();
        while (newer(seqOf(word), seqOf(current)))
            if (word_.compare_exchange_weak(current, word, std::memory_order_acq_rel, std::memory_order_acquire))
                return true;
        return false;
    }

private:
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free, "la palabra de control debe ser lock-free");
    std::atomic<std::uint64_t> word_{pack(0, 1.0f)};
};

/// Rampa lineal por muestra hacia un destino; un destino nuevo a mitad de rampa arranca desde el valor actual.
/// @thread audio (main sólo con el callback parado) @owner bloque de control @blocking rt
struct LinearRamp
{
    float current = 1.0f;
    float target = 1.0f;
    float step = 0.0f;
    int remaining = 0;

    void reset(float value) noexcept
    {
        current = value;
        target = value;
        step = 0.0f;
        remaining = 0;
    }

    void retarget(float value, int rampSamples) noexcept
    {
        target = value;
        if (rampSamples <= 0 || value == current)
        {
            reset(value);
            return;
        }
        remaining = rampSamples;
        step = (value - current) / static_cast<float>(rampSamples);
    }

    [[nodiscard]] bool steady() const noexcept
    {
        return remaining == 0;
    }

    /// Avanza una muestra y devuelve el valor de esa muestra (llega exacto al destino en la última de la rampa).
    float next() noexcept
    {
        if (remaining > 0)
        {
            current = --remaining == 0 ? target : current + step;
        }
        return current;
    }
};

/// Pico (máximo de |x|) y suma de cuadrados de `numSamples` muestras. Es el bucle que más pesa del render: el
/// escenario del anexo F mide 1184 lanes por bloque. Con un solo acumulador cada muestra espera a la anterior y los
/// compiladores no vectorizan la reducción sin -ffast-math, así que en x86-64 va con SSE2 (dos acumuladores de 4) y
/// en el resto con ocho acumuladores escalares. Un NaN no cuenta para el pico (como std::max) y sí para la suma.
/// @thread audio @blocking rt
inline void peakAndSumOfSquares(const float* samples, int numSamples, float& peakOut, float& sumOut) noexcept
{
    int i = 0;
    float blockPeak = 0.0f;
    float sum = 0.0f;
#if BACKLINEDSP_GRAPH_SSE2
    const __m128 absMask = _mm_castsi128_ps(_mm_set1_epi32(0x7FFF'FFFF));
    __m128 peak0 = _mm_setzero_ps();
    __m128 peak1 = _mm_setzero_ps();
    __m128 sum0 = _mm_setzero_ps();
    __m128 sum1 = _mm_setzero_ps();
    for (; i + 8 <= numSamples; i += 8)
    {
        const __m128 a = _mm_loadu_ps(samples + i);
        const __m128 b = _mm_loadu_ps(samples + i + 4);
        // MAXPS devuelve el segundo operando si el primero es NaN: el acumulador nunca recibe un NaN.
        peak0 = _mm_max_ps(_mm_and_ps(a, absMask), peak0);
        peak1 = _mm_max_ps(_mm_and_ps(b, absMask), peak1);
        sum0 = _mm_add_ps(sum0, _mm_mul_ps(a, a));
        sum1 = _mm_add_ps(sum1, _mm_mul_ps(b, b));
    }
    alignas(16) float peaks[4];
    alignas(16) float sums[4];
    _mm_store_ps(peaks, _mm_max_ps(peak0, peak1));
    _mm_store_ps(sums, _mm_add_ps(sum0, sum1));
    blockPeak = std::max(std::max(peaks[0], peaks[1]), std::max(peaks[2], peaks[3]));
    sum = (sums[0] + sums[1]) + (sums[2] + sums[3]);
#else
    constexpr int kWays = 8;
    float peaks[kWays] = {};
    float sums[kWays] = {};
    for (; i + kWays <= numSamples; i += kWays)
        for (int j = 0; j < kWays; ++j)
        {
            const float x = samples[i + j];
            peaks[j] = std::max(peaks[j], std::fabs(x));
            sums[j] += x * x;
        }
    for (int j = 0; j < kWays; ++j)
    {
        blockPeak = std::max(blockPeak, peaks[j]);
        sum += sums[j];
    }
#endif
    for (; i < numSamples; ++i)
    {
        const float x = samples[i];
        blockPeak = std::max(blockPeak, std::fabs(x));
        sum += x * x;
    }
    peakOut = blockPeak;
    sumOut = sum;
}

/// ¿Es `x` NaN o infinito? Por los bits del exponente, así no depende de las opciones de coma flotante del compilador.
/// @thread any @blocking rt
[[nodiscard]] inline bool isNonFinite(float x) noexcept
{
    return (std::bit_cast<std::uint32_t>(x) & 0x7F80'0000u) == 0x7F80'0000u;
}

/// Sustituye por 0 las muestras NaN o infinitas de `samples` (saneado de la salida de un nodo Plugin, ADR-0006 anexo I
/// punto 5) y devuelve cuántas cambió. Con SSE2, cuatro muestras por paso: sólo escribe los grupos que tienen alguna.
/// @thread audio @blocking rt
inline int replaceNonFinite(float* samples, int numSamples) noexcept
{
    int replaced = 0;
    int i = 0;
#if BACKLINEDSP_GRAPH_SSE2
    const __m128i exponent = _mm_set1_epi32(0x7F80'0000);
    for (; i + 4 <= numSamples; i += 4)
    {
        const __m128 x = _mm_loadu_ps(samples + i);
        const __m128 bad = _mm_castsi128_ps(_mm_cmpeq_epi32(_mm_and_si128(_mm_castps_si128(x), exponent), exponent));
        const int mask = _mm_movemask_ps(bad);
        if (mask != 0)
        {
            _mm_storeu_ps(samples + i, _mm_andnot_ps(bad, x));
            replaced += std::popcount(static_cast<unsigned>(mask));
        }
    }
#endif
    for (; i < numSamples; ++i)
        if (isNonFinite(samples[i]))
        {
            samples[i] = 0.0f;
            ++replaced;
        }
    return replaced;
}

/// Medidor de una lane: pico (fetch-max; main lo pone a cero al leer) y cuadrado medio publicado. El RMS es su raíz,
/// que calcula main al leer (rms()): el audio se ahorra una raíz por lane y bloque (1184 en el escenario del anexo F).
/// @thread audio escribe, main lee @owner bloque de control @blocking rt
struct MeterLane
{
    std::atomic<float> peak{0.0f};
    std::atomic<float> power{0.0f}; ///< cuadrado medio (media exponencial) publicado
    float meanSquare = 0.0f;        ///< estado del audio (main sólo con el callback parado)

    static_assert(std::atomic<float>::is_always_lock_free, "los medidores necesitan atómicos float sin lock");

    void reset() noexcept
    {
        peak.store(0.0f, std::memory_order_relaxed);
        power.store(0.0f, std::memory_order_relaxed);
        meanSquare = 0.0f;
    }

    /// RMS publicado. @thread main @blocking rt
    [[nodiscard]] float rms() const noexcept
    {
        return std::sqrt(std::max(power.load(std::memory_order_relaxed), 0.0f));
    }

    /// Mide `numSamples` muestras. `alpha` = peso del bloque en la media exponencial (0: sólo pico).
    /// @thread audio @blocking rt
    void write(const float* samples, int numSamples, float alpha) noexcept
    {
        float blockPeak = 0.0f;
        float sum = 0.0f;
        peakAndSumOfSquares(samples, numSamples, blockPeak, sum);
        commit(blockPeak, sum, numSamples, alpha);
    }

    /// WS-211: como write(), pero empezando de cero: el pico de este bloque sustituye al publicado y la media del RMS
    /// arranca en el cuadrado medio del bloque. Para el primer bloque tras encender la medición de las etapas: ni un
    /// pico ni una media de un encendido anterior llegan a la lectura. @thread audio @blocking rt
    void restart(const float* samples, int numSamples) noexcept
    {
        float blockPeak = 0.0f;
        float sum = 0.0f;
        peakAndSumOfSquares(samples, numSamples, blockPeak, sum);
        peak.store(blockPeak, std::memory_order_relaxed);
        meanSquare = numSamples > 0 ? sum / static_cast<float>(numSamples) : 0.0f;
        power.store(meanSquare, std::memory_order_relaxed);
    }

    /// Publica un pico y una suma de cuadrados ya medidos con peakAndSumOfSquares() (el nodo Plugin mide antes de
    /// publicar para sanear NaN/Inf sin que lleguen al RMS). @thread audio @blocking rt
    void commit(float blockPeak, float sum, int numSamples, float alpha) noexcept
    {
        float current = peak.load(std::memory_order_relaxed);
        while (blockPeak > current && !peak.compare_exchange_weak(current, blockPeak, std::memory_order_relaxed))
        {
        }
        if (numSamples > 0)
        {
            meanSquare += alpha * (sum / static_cast<float>(numSamples) - meanSquare);
            power.store(meanSquare, std::memory_order_relaxed);
        }
    }
};

/// Ganancia y mute de un canal (ChannelTrim) o de un envío (Send). `meters` sólo se usa en los trims (ChannelPost).
/// @thread `word`: main escribe; el resto, audio (main con el callback parado o antes de publicar el bloque)
/// @owner AudioGraph (pool con retiro por generación) @blocking rt
struct GainControlBlock
{
    ControlWord word;
    std::uint32_t seenSeq = 0; ///< secuencia que la rampa ya sigue (audio)
    LinearRamp ramp;           ///< audio
    MeterLane meters[2];
    bool seenPanic = false;      ///< WS-050: pánico que la rampa ya sigue (sólo envíos a bus; audio)
    bool boundPanicMute = false; ///< WS-050: último PlanStep::panicMute enlazado (sólo main: resets sin callback)
};

/// Bypass de host de un plugin (valor 1 = seco retrasado, 0 = procesado), su medidor PluginOutput, si la instancia
/// procesó desde su último prepare() (estado interno "sucio": al reincorporarse se funde también su salida) y cuántos
/// bloques entregó con NaN o Inf (saneados a 0 por el ejecutor, ADR-0006 anexo I punto 5).
/// @thread `word`: main escribe; `nonFiniteBlocks`: audio suma, main lee; el resto, audio (main con el callback parado
/// o antes de publicar el bloque) @owner AudioGraph (pool con retiro por generación) @blocking rt
struct PluginControlBlock
{
    ControlWord word{};
    std::uint32_t seenSeq = 0;
    LinearRamp mix{0.0f, 0.0f, 0.0f, 0};
    MeterLane meters[2];
    std::atomic<bool> processed{false};
    std::atomic<std::uint64_t> nonFiniteBlocks{0};
    bool seenPanic = false; ///< WS-050: pánico que `mix` ya sigue (audio)
    /// WS-050 (c): último PlanStep::panicBypass enlazado (sólo main: resets con el callback parado). Un plugin detrás
    /// del cruce de su canal no pasa a seco por su cuenta con el pánico.
    bool boundPanicBypass = true;

    /// ¿El bypass suena o está en rampa? @thread audio @blocking rt
    [[nodiscard]] bool bypassAudible() const noexcept
    {
        return mix.current != 0.0f || !mix.steady();
    }
};

// --- WS-050 (c) ---
/// Cruce del pánico en el pre de un canal: `mix` 0 = la suma de sus ramas, 1 = el seco de la entrada del canal
/// (retrasado la ruta más larga hasta el pre). Lo posee AudioGraph por NodeId del pre, así una recompilación no corta
/// la rampa. WS-219 (ADR-0018): el destino es el seco con el pánico o con «Escuchar entrada» del canal (`inputListen`).
/// @thread `inputListen`: main escribe, el audio lee; el resto, audio (main al crearlo, antes de que un grafo lo vea, o
/// con el callback parado) @owner AudioGraph (pool con retiro por generación) @blocking rt
struct ChannelPanicBlock
{
    LinearRamp mix{0.0f, 0.0f, 0.0f, 0};
    bool seenPanic = false; ///< destino que `mix` ya sigue: pánico o (WS-219) escucha
    /// WS-219 (ADR-0018): «Escuchar entrada» de este canal. Main la escribe (AudioGraph::setInputListen) y el audio la
    /// lee con orden relajado una vez por bloque en crossPanic(), en la misma línea de caché que `seenPanic` y `mix`.
    /// Va en el relleno tras `seenPanic`: el bloque no crece (static_assert de abajo).
    std::atomic<bool> inputListen{false};

    /// ¿Suena el seco o está en rampa? @thread audio @blocking rt
    [[nodiscard]] bool audible() const noexcept
    {
        return mix.current != 0.0f || !mix.steady();
    }

    /// Destino en el acto, sin rampa (callback parado o bloque nuevo): el seco con el pánico `panic` o con la escucha
    /// del canal (WS-219). @thread main @blocking rt
    void reset(bool panic) noexcept
    {
        const bool on = panic || inputListen.load(std::memory_order_relaxed);
        seenPanic = on;
        mix.reset(on ? 1.0f : 0.0f);
    }
};
// --- WS-219 (ADR-0018): coste fijo nulo ---
static_assert(std::atomic<bool>::is_always_lock_free, "la escucha de la entrada necesita un atómico bool sin lock");
static_assert(sizeof(std::atomic<bool>) == 1, "inputListen debe ocupar un byte para caber en el relleno");
static_assert(sizeof(ChannelPanicBlock) == sizeof(LinearRamp) + alignof(LinearRamp),
              "WS-219: inputListen cabe en el relleno de ChannelPanicBlock (mismo tamaño que antes: rampa + bool)");
// --- fin WS-219 ---
// --- fin WS-050 (c) ---

// --- WS-211 (ADR-0017) ---
/// Ganancia de entrada de un canal: un control con su palabra, su rampa de host (kHostControlRampMs) y su medidor
/// (ChannelInput). Lo posee AudioGraph por ChannelId, así una recompilación no corta la rampa ni el medidor; el paso
/// de la entrada del canal sólo lo referencia (PlanStep::stageGain). Una palabra nueva vale 1 (0 dB): un canal que
/// nunca la movió no toca la señal. WS-215 retiró la ganancia de salida de la cadena (y su medidor).
/// @thread `word`: main escribe; el resto, audio (main al crearlo, antes de que un grafo lo vea, o con el callback
/// parado) @owner AudioGraph (pool con retiro por generación) @blocking rt
struct ChannelStageBlock
{
    GainControlBlock input; ///< ganancia de entrada (paso de la entrada del canal); medidor ChannelInput
};
// --- fin WS-211 ---

/// Sigue la palabra de un control: si main publicó una secuencia nueva, la rampa va hacia su valor.
/// @thread audio @blocking rt
template <typename Block> inline void syncControl(Block& block, LinearRamp& ramp, int rampSamples) noexcept
{
    const std::uint64_t word = block.word.load();
    const std::uint32_t seq = ControlWord::seqOf(word);
    if (seq != block.seenSeq)
    {
        block.seenSeq = seq;
        ramp.retarget(ControlWord::valueOf(word), rampSamples);
    }
}

// --- WS-050 ---
/// syncControl() con el pánico: en su flanco la rampa va al destino efectivo de `effective(propio, panic)` en
/// `panicRampSamples`; un control propio nuevo fuera del pánico sigue con `rampSamples`; dentro del pánico sólo se
/// anota (el destino no cambia y se aplica al salir). @thread audio @blocking rt
template <typename Block, typename Effective>
inline void syncControlWithPanic(Block& block, LinearRamp& ramp, int rampSamples, bool panic, int panicRampSamples,
                                 Effective effective) noexcept
{
    const std::uint64_t word = block.word.load();
    const std::uint32_t seq = ControlWord::seqOf(word);
    if (panic != block.seenPanic)
    {
        block.seenPanic = panic;
        block.seenSeq = seq;
        ramp.retarget(effective(ControlWord::valueOf(word), panic), panicRampSamples);
    }
    else if (seq != block.seenSeq)
    {
        block.seenSeq = seq;
        if (!panic)
            ramp.retarget(ControlWord::valueOf(word), rampSamples);
    }
}
// --- fin WS-050 ---
} // namespace backlinedsp::graph_detail
