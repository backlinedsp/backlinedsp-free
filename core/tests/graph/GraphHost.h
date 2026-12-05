#pragma once

// WS-011 (b): banco de pruebas de AudioGraph completo. GraphHost = AudioGraphImpl con un reloj de main inyectado
// (espera de latencia en caliente) + fakes preparados y adoptados + un "hilo de audio" simulado que llama a
// AudioRenderer::render() con DeviceBlock sintéticos (sin dispositivo real) y guarda todas las entradas y salidas.

#include "FakePlugin.h"
#include "GraphTestUtils.h"
#include "graph/AudioGraphImpl.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <vector>

namespace backlinedsp::test
{
class GraphHost
{
public:
    /// WS-179 (c): `urgentPanic` = pánico urgente que lee el grafo (AudioGraphOptions::urgentPanic); vacío = sin atajo.
    explicit GraphHost(int maxBlock = 64, int numInputs = 2, int numOutputs = 2, double sampleRate = 48000.0,
                       std::size_t retireCapacity = kGraphRetireQueueCapacity, bool shareSendLines = true,
                       std::shared_ptr<const UrgentPanic> urgentPanic = {}, bool stageGains = true);

    /// Reloj que ve runMaintenance(). Se avanza a mano.
    std::chrono::steady_clock::time_point now{};
    graph_detail::AudioGraphImpl graph;
    int maxBlock;
    int numInputs;
    int numOutputs;
    double sampleRate;

    /// Crea un fake, lo prepara con el formato del host (ancho y sidechain) y lo adopta. El puntero vale hasta que el
    /// grafo destruya la instancia (retirePlugin() + runMaintenance()).
    FakePlugin& addPlugin(std::uint32_t id, int numChannels, FakePlugin::Config config = {});
    FakePlugin& plugin(std::uint32_t id);

    /// prepareToRender() con el formato del host (re-prepara, relee latencias y recompila). Con otro tamaño de bloque
    /// si `newMaxBlock` > 0.
    void start(int newMaxBlock = 0);

    CommitResult commitRack(const RackLayout& rack);

    /// `blocks` llamadas a render() de `blockSize` muestras (0 = maxBlock). Tras cada bloque llama a runMaintenance()
    /// si `maintain`. Devuelve las salidas de estos bloques; también quedan en el historial.
    Capture render(int blocks, const InputFn& input, bool maintain = true, int blockSize = 0);

    void advanceMs(int ms)
    {
        now += std::chrono::milliseconds(ms);
    }

    /// Muestras procesadas desde el primer render().
    [[nodiscard]] std::int64_t position() const noexcept
    {
        return position_;
    }

    /// Historial de la salida y la entrada física `channel` (desde 1).
    [[nodiscard]] const std::vector<float>& out(int channel) const
    {
        return outHistory_.at(static_cast<std::size_t>(channel - 1));
    }
    [[nodiscard]] const std::vector<float>& in(int channel) const
    {
        return inHistory_.at(static_cast<std::size_t>(channel - 1));
    }

private:
    std::map<std::uint32_t, FakePlugin*> plugins_;
    std::int64_t position_ = 0;
    std::vector<std::vector<float>> outHistory_;
    std::vector<std::vector<float>> inHistory_;
};

/// Fake con latencia (retardo puro), ganancia de salida y capacidad de retardo para cambios en caliente.
FakePlugin::Config lat(int samples, float gain = 1.0f, int maxLatency = 0);

/// Muestras de la rampa de controles de host a 48 kHz (kHostControlRampMs).
int rampSamples();

/// Canal libre mono: in -> cada plugin de `branches` -> nd<sum> (y in -> nd<sum> si `dryBranch`) -> pre.
ChannelStrip parallelChannel(std::uint32_t id, int input, int output, std::vector<std::uint32_t> branches,
                             std::uint32_t sum, bool dryBranch);

/// Ganancia del fundido de transición en la muestra `p` de un bloque de `length` (ADR-0006 anexo A): bajada
/// (L - 1 - p) / L en el bloque k y subida p / L en el k+1.
float fadeOutGain(int p, int length);
float fadeInGain(int p, int length);

/// Impulso unidad en la muestra absoluta `at` de todas las entradas.
InputFn impulseAtSample(std::int64_t at);

/// Muestras distintas de cero (|x| > 1e-6) desde `from`: muestra -> valor.
std::map<std::int64_t, float> nonZeroFrom(const std::vector<float>& signal, std::size_t from);

/// Senoide de amplitud `amplitude` y frecuencia `hz` en todos los canales (la misma en cada uno).
InputFn sine(double hz, float amplitude, double sampleRate = 48000.0);

/// Continua + senoide lenta (0,4 + 0,1 sin(2 pi 50 t)): cualquier salto de una rama que entra o sale sin fundido se ve.
InputFn dcWithSlowSine(double sampleRate = 48000.0);

/// Diferencia máxima entre muestras consecutivas de `signal` en [begin, end).
float maxStep(const std::vector<float>& signal, std::size_t begin = 0, std::size_t end = static_cast<std::size_t>(-1));
} // namespace backlinedsp::test
