#pragma once

// WS-153: lado main de los cortes de audio. Recibe los eventos que el callback encola (ya clasificados por
// XrunDetector) y las lecturas del contador de xruns del driver, y entrega XrunCut con hora de pared a quien los pida
// (AudioEngine::takeXrunCuts). Lo usan JuceAudioEngine y SimulatedAudioEngine; nunca corre en el hilo de audio y no
// tiene candado propio (cada motor lo protege). Puro: el reloj llega como parámetro, así que se prueba sin dispositivo.
//
// Regla de deduplicación del driver (documentada en docs/protocol.md, `engine.audio.xruns`):
//  - El contador del driver sólo se lee de vez en cuando (al vaciar la cola), así que un incremento leído en T ocurrió
//    en algún momento de (lectura anterior, T]. Ese intervalo se ensancha kXrunDriverMergeWindowNs por cada lado.
//  - Si en ese intervalo ensanchado hay un corte del callback (sobrecarga, llamada tardía, arranque o interrupción), el
//    incremento es el mismo suceso: se funde en él (XrunCut::driverXruns) y no suma otra vez. Los cortes del callback
//    llegan en orden de tiempo y todos son anteriores a la lectura, así que basta el más reciente (lastCutNs_): no
//    depende de cuántos haya en la ventana.
//  - Si no lo hay cuando el intervalo ya ha pasado (el siguiente vaciado tras T + ventana), sale como corte propio de
//    clase Driver (o Startup si se leyó dentro de la ventana de gracia del arranque) y suma `driverCuts`.
// Un corte ya entregado a main sigue fundiendo incrementos posteriores (no vuelven a contar), aunque su `driverXruns`
// publicado ya no cambie. Lo que se pierde sin llegar a main (tope de pendientes, cortes reales sin entregar al
// reabrir o cerrar) se cuenta en lostCuts(); los de la sonda de apertura, no (PendingCuts::DiscardProbe).
// No es API pública.

#include "audio/AudioCallbackCore.h"
#include "backlinedsp/audio/AudioDevice.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace backlinedsp::audio_detail
{
/// Ventana de fusión de un xrun del driver con un corte del callback, por cada lado del intervalo de lectura.
inline constexpr std::int64_t kXrunDriverMergeWindowNs = 250'000'000;

/// Cortes clasificados que se guardan para main si nadie los pide; al pasar, se descartan los más antiguos.
inline constexpr std::size_t kXrunPendingCutsMax = 256;

/// Lecturas del driver pendientes de clasificar como mucho; al llegar al tope, la más antigua se clasifica en el acto
/// (corte propio salvo que la funda un corte del callback) y la nueva entra como otra: nadie hereda xruns ajenos.
inline constexpr std::size_t kXrunPendingDriverReadsMax = 32;

/// Una lectura del driver se une a la pendiente anterior (mismo parón) si juntas no abarcan más que esto.
inline constexpr std::int64_t kXrunDriverSpanMaxNs = 1'000'000'000;

/// @thread main (o el hilo de dispositivos dentro de open(), con el candado de cada motor) @owner el AudioEngine
/// @blocking no
class XrunTracker
{
public:
    /// Reserva los pendientes (cortes y lecturas del driver) de una vez: después no asigna.
    XrunTracker();

    /// Instante de una lectura: reloj monótono (el del callback) y hora de pared. @thread any @owner valor
    struct Now
    {
        std::int64_t monotonicNs = 0;
        std::int64_t wallTimeMs = 0;
    };

    /// steadyClockNs() y system_clock en ms. @thread any @blocking no
    static Now now() noexcept;

    /// Qué hacer con los cortes que restart() encuentra sin entregar. @thread any
    enum class PendingCuts : std::uint8_t
    {
        CountAsLost, ///< eran de un stream ya dado por bueno (cierre, reapertura): no llegaron a main y se cuentan
        DiscardProbe ///< son de la sonda de apertura (o de un intento fallido): nunca cuentan, ni como perdidos
    };

    /// Stream nuevo (apertura o cierre): sin cortes pendientes, contadores a cero y `driverCount` como referencia.
    void restart(std::int64_t driverCount, Now now, PendingCuts pending = PendingCuts::CountAsLost);

    /// audio.resetXruns: contadores a cero. Los cortes pendientes de entregar se conservan (ocurrieron antes) y los
    /// incrementos del driver aún sin clasificar se olvidan.
    void resetCounters();

    /// Primer callback de un arranque del stream (evento StreamStarted): rearma la gracia del driver.
    void onStreamStarted(std::int64_t monotonicNs);

    /// Overrun o hueco del callback. Los de clase None (consecuencia de una sobrecarga) no generan corte.
    void onEvent(const EngineEvent& event, Now now);

    /// Lectura del contador acumulado del driver (negativo = el driver no informa: se ignora y la referencia no
    /// cambia).
    void onDriverCount(std::int64_t count, Now now);

    /// Clasifica los incrementos del driver cuya ventana ya pasó.
    void settle(Now now);

    /// Mueve a `out` los cortes pendientes (de más antiguo a más reciente); devuelve cuántos.
    std::size_t take(std::vector<XrunCut>& out);

    /// Cortes propios del driver (sucesos: incrementos seguidos del mismo parón cuentan uno; cuántos hubo va en
    /// XrunCut::driverXruns) desde restart() o resetCounters().
    [[nodiscard]] std::uint64_t driverCuts() const noexcept
    {
        return driverCuts_;
    }
    /// Cortes del driver leídos dentro de la gracia (se suman a startupXruns).
    [[nodiscard]] std::uint64_t startupDriverXruns() const noexcept
    {
        return startupDriver_;
    }
    /// Cortes clasificados que no llegaron a main desde que se creó el tracker: los más antiguos al pasar de
    /// kXrunPendingCutsMax sin que nadie los pida y los pendientes que restart(CountAsLost) descarta. Nunca baja.
    [[nodiscard]] std::uint64_t lostCuts() const noexcept
    {
        return lostCuts_;
    }
    /// Incrementos del driver aún sin clasificar (tests).
    [[nodiscard]] std::size_t pendingDriverReads() const noexcept
    {
        return driver_.size();
    }

private:
    struct PendingDriver
    {
        std::int64_t fromNs = 0; ///< lectura anterior
        std::int64_t toNs = 0;   ///< esta lectura
        std::int64_t wallTimeMs = 0;
        std::uint32_t count = 0;
        bool startup = false;
    };
    struct RecentCut
    {
        std::int64_t monotonicNs = 0;
        std::uint64_t serial = 0; ///< para encontrarlo en cuts_ si aún no se entregó
    };

    void push(XrunCut cut, std::uint64_t serial);
    void emitDriver(const PendingDriver& pending); ///< corte propio del driver (o fundido, si hay corte en su ventana)
    bool absorb(const PendingDriver& pending);
    [[nodiscard]] bool inGrace(std::int64_t monotonicNs) const noexcept;

    std::vector<XrunCut> cuts_;
    std::vector<std::uint64_t> cutSerials_; ///< en paralelo con cuts_
    std::vector<PendingDriver> driver_;
    std::array<RecentCut, 16> recent_{}; ///< sólo para anotar driverXruns en el corte; decide lastCutNs_
    std::size_t recentCount_ = 0;
    std::size_t recentNext_ = 0;
    std::uint64_t nextSerial_ = 1;
    bool hasCut_ = false;        ///< hubo algún corte del callback desde restart()
    std::int64_t lastCutNs_ = 0; ///< el más reciente (llegan en orden de tiempo)
    bool hasStream_ = false;
    std::int64_t streamStartNs_ = 0;
    bool driverRead_ = false;
    std::int64_t lastDriverCount_ = 0;
    std::int64_t lastDriverReadNs_ = 0;
    std::uint64_t driverCuts_ = 0;
    std::uint64_t startupDriver_ = 0;
    std::uint64_t lostCuts_ = 0;
};

/// WS-153: clase pública de un evento ya clasificado (None no tiene). @thread any @blocking rt
[[nodiscard]] XrunKind toXrunKind(XrunClass xrunClass) noexcept;
} // namespace backlinedsp::audio_detail
