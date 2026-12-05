#pragma once

// Cuerpo del callback de audio sin JUCE (WS-010). El puente JUCE (JuceAudioEngine.cpp) sólo le pasa los punteros del
// driver; aquí se arma el DeviceBlock indexado por canal físico, se ponen las salidas a cero, se delega en el
// AudioRenderer, se miden pico/RMS y xruns y se encolan eventos hacia main. Los tests lo alimentan con bloques
// sintéticos y un reloj inyectado. No es API pública.

#include "audio/MeterBank.h"
#include "audio/SpscQueue.h"
#include "audio/XrunDetector.h"
#include "backlinedsp/audio/AudioBlock.h"
#include "backlinedsp/audio/AudioEngine.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace backlinedsp::audio_detail
{
/// Capacidad de la cola de eventos audio -> main. Con xruns en ráfaga se descartan (los contadores siguen exactos).
inline constexpr std::size_t kEngineEventQueueCapacity = 256;

/// Tipo de evento que el audio avisa a main. @thread any @owner valor @blocking rt
enum class EngineEventKind : std::uint8_t
{
    StreamStarted, ///< primer bloque tras (re)arrancar el stream
    Overrun,       ///< el callback tardó más que su periodo; valueNs = duración del callback
    CallbackGap    ///< hueco > 2 periodos desde el callback anterior; valueNs = intervalo
};

/// Evento del audio para main (trivialmente copiable: viaja por SpscQueue). @thread any @owner valor @blocking rt
struct EngineEvent
{
    EngineEventKind kind = EngineEventKind::StreamStarted;
    XrunClass xrunClass = XrunClass::None; ///< WS-153: clase del overrun o del hueco (None en StreamStarted)
    std::uint64_t blockIndex = 0;
    std::int64_t timeNs = 0;             ///< reloj monótono al inicio del callback
    std::int64_t valueNs = 0;            ///< según el tipo
    std::int64_t periodNs = 0;           ///< WS-153: periodo del bloque
    std::int64_t sinceStreamStartNs = 0; ///< WS-153: desde el primer callback de este arranque del stream
};

/// Reloj monótono en nanosegundos. Inyectable para los tests. @thread any @owner valor @blocking rt
using MonotonicClock = std::int64_t (*)() noexcept;

/// steady_clock en nanosegundos (QueryPerformanceCounter en Windows). @thread any @owner valor @blocking rt
std::int64_t steadyClockNs() noexcept;

/// @thread ver métodos @owner AudioEngine @blocking rt en process(), no en prepare()
class AudioCallbackCore
{
public:
    /// @thread main @owner reserva la cola de eventos @blocking no (asigna)
    explicit AudioCallbackCore(MonotonicClock clock = &steadyClockNs);

    /// Reserva tablas de punteros, medidores y contadores para el formato abierto. `activeInputs`/`activeOutputs` son
    /// los canales físicos (desde 0) que el driver entrega, en el mismo orden en que llegan al callback; se ignoran los
    /// que no quepan en spec.numInputs/numOutputs. Reinicia blockIndex.
    /// @thread main, con el callback parado @owner copia las listas @blocking no (asigna)
    void prepare(const RenderSpec& spec, std::span<const int> activeInputs, std::span<const int> activeOutputs);

    /// Renderer del próximo bloque (nullptr = salidas en silencio). No toma la propiedad.
    /// @thread main, con el callback parado @owner préstamo @blocking rt
    void setRenderer(AudioRenderer* renderer) noexcept;

    /// El stream va a (re)arrancar: el próximo bloque no cuenta hueco y avisa StreamStarted.
    /// @thread main, con el callback parado (audioDeviceAboutToStart) @owner sin transferencia @blocking rt
    void aboutToStart() noexcept;

    /// Procesa un callback del driver: `in`/`out` son los canales activos compactados, como los da JUCE. Si
    /// numSamples supera spec.maxBlockSize, se procesa en trozos de ese tamaño.
    /// @thread audio @owner punteros prestados durante la llamada @blocking rt
    void process(const float* const* in, int numIn, float* const* out, int numOut, int numSamples,
                 std::uint64_t hostTimeNs) noexcept;

    /// Saca el siguiente evento; false si no hay. @thread main @owner copia en `out` @blocking rt
    bool popEvent(EngineEvent& out) noexcept;

    /// Eventos descartados por cola llena. @thread any @owner valor @blocking rt
    [[nodiscard]] std::uint64_t droppedEvents() const noexcept;

    /// Bloques entregados al renderer desde prepare(). @thread any @owner valor @blocking rt
    [[nodiscard]] std::uint64_t blocksProcessed() const noexcept;

    /// @thread main (lectura y prepare) / audio (process) @owner referencia prestada, misma vida que el core
    MeterBank& meters() noexcept
    {
        return meters_;
    }
    const MeterBank& meters() const noexcept
    {
        return meters_;
    }
    /// @thread any (lectura) @owner referencia prestada, misma vida que el core
    XrunDetector& xruns() noexcept
    {
        return xruns_;
    }
    const XrunDetector& xruns() const noexcept
    {
        return xruns_;
    }
    /// Formato preparado. @thread main @owner referencia prestada
    const RenderSpec& spec() const noexcept
    {
        return spec_;
    }

private:
    void pushEvent(const EngineEvent& event) noexcept;

    MonotonicClock clock_;
    RenderSpec spec_{};
    std::atomic<AudioRenderer*> renderer_{nullptr};
    std::vector<int> activeInputs_;
    std::vector<int> activeOutputs_;
    std::vector<const float*> inputTable_; ///< indexada por canal físico; nullptr = inactivo
    std::vector<float*> outputTable_;
    MeterBank meters_;
    XrunDetector xruns_;
    SpscQueue<EngineEvent> events_;
    std::atomic<bool> startPending_{false};
    std::atomic<std::uint64_t> droppedEvents_{0};
    std::atomic<std::uint64_t> blocksPublished_{0};
    std::uint64_t blockIndex_ = 0; ///< sólo audio (y prepare con el callback parado)
};
} // namespace backlinedsp::audio_detail
