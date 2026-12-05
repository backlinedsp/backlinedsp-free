#pragma once

// Detección de xruns en el callback con la definición de WS-003 (SPIKE-juce-host): overrun = el callback tarda más que
// el periodo de su bloque; hueco = entre el inicio de dos callbacks pasan más de 2 periodos. El xrun del driver
// (getXRunCount) lo suma AudioEngine aparte. Contadores en atómicos relaxed: el audio escribe, cualquiera lee.
//
// WS-153: además de esos contadores en bruto (que no cambian), clasifica cada corte para las interfaces:
//  - sobrecarga (Overload): overrun fuera de la ventana de gracia;
//  - llamada tardía (Late): hueco de más de 2 periodos y de 1 s o menos, fuera de la gracia, que no es consecuencia
//    de la sobrecarga anterior (ver None);
//  - al arrancar (Startup): overrun o llamada tardía dentro de la ventana de gracia (kXrunStartupGraceNs desde el
//  primer
//    callback tras prepare() o restart(), es decir, tras CADA arranque del stream, también el rearranque al conectar
//    el grafo);
//  - interrupción (Interruption): hueco de más de kXrunInterruptionNs que no es consecuencia de la sobrecarga
//    anterior, también dentro de la gracia (suspensión, sistema parado);
//  - sin clase (None): el hueco que sigue a una sobrecarga es su consecuencia y no se cuenta dos veces, siempre que,
//    quitando lo que duró ese callback, la espera hasta el siguiente no pase de 2 periodos (si pasa, el sistema
//    también tardó y el hueco cuenta con su clase: tardía o interrupción).
// Todo con el reloj del callback, sin asignar ni bloquear. No es API pública.

#include <atomic>
#include <cstdint>

namespace backlinedsp::audio_detail
{
/// Constante de tiempo del suavizado de la carga del callback (cpuLoad).
inline constexpr double kCpuLoadSmoothingMs = 300.0;

/// WS-112: ventana de los máximos "del último segundo" (hueco entre callbacks y duración del callback). La lleva el
/// propio hilo de audio con el reloj del callback: al empezar un callback con la ventana ya cumplida, publica sus
/// máximos y empieza otra (que incluye ese callback y el hueco que lo precedió).
inline constexpr std::int64_t kXrunWindowNs = 1'000'000'000;

/// WS-153: ventana de gracia tras cada arranque del stream (ADR-0011 C.3 usa los mismos 2 s para el aviso). Lo que pasa
/// dentro cuenta como «al arrancar», no como corte. Ajustable con datos: cada corte lleva msSinceStreamStart.
inline constexpr std::int64_t kXrunStartupGraceNs = 2'000'000'000;

/// WS-153: un hueco mayor que esto es una interrupción del sistema, no un corte (también dentro de la gracia), salvo
/// que sea consecuencia de la sobrecarga anterior (ver XrunClass::None).
inline constexpr std::int64_t kXrunInterruptionNs = 1'000'000'000;

/// WS-153: clase de un overrun o de un hueco. @thread any @owner valor @blocking rt
enum class XrunClass : std::uint8_t
{
    None,        ///< no hubo, o el hueco es consecuencia de la sobrecarga del callback anterior
    Overload,    ///< overrun fuera de la gracia
    Late,        ///< hueco > 2 periodos y <= 1 s fuera de la gracia que no es consecuencia de una sobrecarga
    Startup,     ///< overrun o hueco tardío (<= 1 s) dentro de la gracia
    Interruption ///< hueco > 1 s (también en la gracia) que no es consecuencia de una sobrecarga
};

/// Copia de los contadores. @thread any @owner valor @blocking rt
struct XrunSnapshot
{
    std::uint64_t callbacks = 0;          ///< callbacks desde prepare() (no se ponen a cero con resetCounters)
    std::uint64_t samples = 0;            ///< muestras entregadas desde prepare()
    std::uint64_t overruns = 0;           ///< callbacks más largos que su periodo (en bruto)
    std::uint64_t gaps = 0;               ///< huecos entre callbacks > 2 periodos (en bruto)
    std::int64_t maxGapNs = 0;            ///< mayor intervalo entre inicios de callback desde resetCounters()
    std::int64_t maxCallbackNs = 0;       ///< callback más largo desde resetCounters()
    float cpuLoad = 0.0f;                 ///< duración del callback / periodo, suavizada
    std::int64_t windowMaxGapNs = 0;      ///< WS-112: mayor hueco de la última ventana completa (kXrunWindowNs)
    std::int64_t windowMaxCallbackNs = 0; ///< WS-112: callback más largo de la última ventana completa
    // --- WS-153: clasificados desde resetCounters() ---
    std::uint64_t overloads = 0;     ///< XrunClass::Overload
    std::uint64_t lateCallbacks = 0; ///< XrunClass::Late
    std::uint64_t startupXruns = 0;  ///< XrunClass::Startup
    std::uint64_t interruptions = 0; ///< XrunClass::Interruption
};

/// Qué detectó record() en este bloque. @thread audio @owner valor @blocking rt
struct XrunFlags
{
    bool overrun = false;
    bool gap = false;
    std::int64_t gapNs = 0; ///< intervalo medido si hubo callback anterior; 0 si no
    // --- WS-153 ---
    XrunClass overrunClass = XrunClass::None; ///< Overload o Startup si hubo overrun
    XrunClass gapClass = XrunClass::None;     ///< Late, Startup o Interruption; None sin hueco o tras una sobrecarga
    std::int64_t periodNs = 0;                ///< periodo de este bloque
    std::int64_t sinceStreamStartNs = 0;      ///< desde el primer callback de este arranque del stream
};

/// @thread ver métodos @owner AudioCallbackCore @blocking rt
class XrunDetector
{
public:
    /// Fija la tasa y pone todo a cero. @thread main, con el callback parado @owner sin transferencia @blocking rt
    void prepare(double sampleRate) noexcept;

    /// Olvida el callback anterior (el siguiente no cuenta hueco y rearma la ventana de gracia, WS-153). Se llama al
    /// (re)arrancar el stream.
    /// @thread main, con el callback parado (audioDeviceAboutToStart) @owner sin transferencia @blocking rt
    void restart() noexcept;

    /// Registra un callback que empezó en `startNs`, acabó en `endNs` y entregó `numSamples` muestras.
    /// @thread audio @owner sin transferencia @blocking rt
    XrunFlags record(std::int64_t startNs, std::int64_t endNs, int numSamples) noexcept;

    /// @thread any @owner devuelve una copia @blocking rt
    [[nodiscard]] XrunSnapshot snapshot() const noexcept;

    /// Pone a cero overruns, huecos, máximos y (WS-153) los clasificados (no callbacks ni muestras, que usa la sonda de
    /// cadencia, ni la ventana de gracia en curso). Los máximos de la ventana de 1 s (WS-112) no: caducan solos al
    /// cerrarse la ventana siguiente. @thread main @owner sin transferencia @blocking rt
    void resetCounters() noexcept;

private:
    static void storeMax(std::atomic<std::int64_t>& target, std::int64_t value) noexcept;

    double nsPerSample_ = 1.0e9 / 48000.0;
    std::atomic<bool> hasPrevious_{false};
    std::int64_t previousStartNs_ = 0; ///< sólo audio
    double cpuLoadState_ = 0.0;        ///< sólo audio
    std::atomic<std::uint64_t> callbacks_{0};
    std::atomic<std::uint64_t> samples_{0};
    std::atomic<std::uint64_t> overruns_{0};
    std::atomic<std::uint64_t> gaps_{0};
    std::atomic<std::int64_t> maxGapNs_{0};
    std::atomic<std::int64_t> maxCallbackNs_{0};
    std::atomic<float> cpuLoad_{0.0f};
    // --- WS-112: ventana de 1 s (los tres primeros, sólo audio; los publicados, atómicos relaxed) ---
    std::int64_t windowStartNs_ = 0;
    std::int64_t windowGapNs_ = 0;
    std::int64_t windowCallbackNs_ = 0;
    std::atomic<bool> windowStarted_{false};
    std::atomic<std::int64_t> lastWindowGapNs_{0};
    std::atomic<std::int64_t> lastWindowCallbackNs_{0};
    // --- WS-153: clasificación (los tres primeros, sólo audio; se rearman en el primer callback de cada arranque) ---
    std::int64_t streamStartNs_ = 0;
    std::int64_t graceUntilNs_ = 0;
    bool previousOverran_ = false;
    std::int64_t previousCallbackNs_ = 0;
    std::atomic<std::uint64_t> overloads_{0};
    std::atomic<std::uint64_t> lateCallbacks_{0};
    std::atomic<std::uint64_t> startupXruns_{0};
    std::atomic<std::uint64_t> interruptions_{0};
};
} // namespace backlinedsp::audio_detail
