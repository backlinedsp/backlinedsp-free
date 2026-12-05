// WS-054: medida de loopback de latencia sin hardware. LoopbackProbe como renderer del SimulatedAudioEngine en modo
// manual (el test hace de driver con renderBlocks()) con el cable simulado salida -> entrada: retardo configurable,
// conversores declarados, ganancia, paso alto, ruido determinista, offset DC y cambios de retardo programados. Sin
// dispositivos reales ni ventanas. Nombres de TEST_CASE en ASCII (ctest en Windows).

#include "../plugins/AllocationCounter.h"
#include "audio/LoopbackProbe.h"
#include "audio/PassthroughRenderer.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/Engine.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::audio_detail;
using Catch::Approx;

namespace
{
constexpr double kRate = 48000.0;
constexpr int kBuffer = 64;

float dbToGain(float db)
{
    return std::pow(10.0f, db / 20.0f);
}

/// Renderer de prueba que hace de grafo: escribe `level` en todas las salidas y apunta lo que ve en una entrada
/// (buffer reservado antes: no asigna en render()).
class SpyRenderer final : public AudioRenderer
{
public:
    SpyRenderer(int watchedInput, float level, std::size_t capacity)
        : watched_(watchedInput), level_(level), seen_(capacity, 0.0f)
    {
    }

    void prepareToRender(const RenderSpec&) override
    {
        ++prepares;
    }
    void render(const DeviceBlock& block) noexcept override
    {
        for (int ch = 0; ch < block.numOutputs; ++ch)
            if (block.outputs[ch] != nullptr)
                std::fill_n(block.outputs[ch], block.numSamples, level_);
        const float* in = watched_ < block.numInputs ? block.inputs[watched_] : nullptr;
        for (int i = 0; i < block.numSamples && fill_ < seen_.size(); ++i)
            seen_[fill_++] = in != nullptr ? in[i] : 0.0f;
    }
    void releaseRender() override
    {
        ++releases;
    }

    [[nodiscard]] const std::vector<float>& seen() const noexcept
    {
        return seen_;
    }
    [[nodiscard]] std::size_t seenCount() const noexcept
    {
        return fill_;
    }

    int prepares = 0;
    int releases = 0;

private:
    int watched_;
    float level_;
    std::vector<float> seen_;
    std::size_t fill_ = 0;
};

/// El simulado en modo manual con el probe como renderer (y `inner` debajo, como el grafo en AudioHost).
class LoopRig
{
public:
    explicit LoopRig(SimulatedLoopback loop, SimulatedInputFn input = {}, AudioRenderer* inner = nullptr,
                     int bufferSize = kBuffer, double sampleRate = kRate)
        : bufferSize_(bufferSize), rate_(sampleRate)
    {
        SimulatedAudioOptions options;
        options.inputs = 2;
        options.outputs = 2;
        options.realtime = false;
        options.input = input ? std::move(input) : SimulatedInputFn([](int, std::int64_t) { return 0.0f; });
        options.loopback = std::move(loop);
        sim = std::make_unique<SimulatedAudioEngine>(options);
        probe.setInner(inner);
        sim->setRenderer(&probe);
        const AudioDeviceSetup setup{std::string(kSimulatedBackend),
                                     std::string(kSimulatedDevice),
                                     std::string(kSimulatedDevice),
                                     sampleRate,
                                     bufferSize,
                                     {},
                                     {}};
        REQUIRE(sim->open(setup).ok);
    }

    ~LoopRig()
    {
        sim->close();
    }

    LoopRig(const LoopRig&) = delete;
    LoopRig& operator=(const LoopRig&) = delete;

    /// Entrega bloques de uno en uno hasta que el probe tenga resultado (como mucho `seconds` de audio).
    std::optional<LoopbackMeasurement> run(double seconds = 3.0)
    {
        const auto blocks = static_cast<int>(seconds * rate_ / bufferSize_) + 1;
        for (int b = 0; b < blocks; ++b)
        {
            sim->renderBlocks(1);
            if (auto result = probe.poll())
                return result;
        }
        return std::nullopt;
    }

    /// run() grabando las salidas físicas 1 y 2 desde ahora.
    std::optional<LoopbackMeasurement> runCapturing(double seconds, std::vector<float>& out1, std::vector<float>& out2)
    {
        sim->startCapture(static_cast<std::size_t>(seconds * rate_) + 2 * static_cast<std::size_t>(bufferSize_));
        auto result = run(seconds);
        out1 = sim->captured(1);
        out2 = sim->captured(2);
        return result;
    }

    std::unique_ptr<SimulatedAudioEngine> sim;
    LoopbackProbe probe;

private:
    int bufferSize_;
    double rate_;
};

SimulatedLoopback cable(int extra, int output = 1, int input = 1)
{
    SimulatedLoopback loop;
    loop.enabled = true;
    loop.output = output;
    loop.input = input;
    loop.extraDelaySamples = extra;
    return loop;
}

LoopbackConfig measure(std::uint32_t ticket = 1, int output = 0, int input = 0)
{
    LoopbackConfig config;
    config.ticket = ticket;
    config.outputChannel = output;
    config.inputChannel = input;
    return config;
}

std::int64_t samplesOf(int ms)
{
    return static_cast<std::int64_t>(std::llround(kRate * ms / 1000.0));
}
} // namespace

TEST_CASE("ws054 probe: measured round trip within one sample for extra delays 0, 37, 512 and 4096",
          "[ws054][audio][loopback]")
{
    const int extra = GENERATE(0, 37, 512, 4096);
    INFO("retardo extra = " << extra);
    auto loop = cable(extra);
    loop.reportedInputSamples = 12;
    loop.reportedOutputSamples = 20;
    loop.noiseLevel = dbToGain(-80.0f);
    loop.highPassHz = 20.0;
    LoopRig rig(loop);
    const auto status = rig.sim->status();
    REQUIRE(status.inputLatencySamples == kBuffer + 12); // como JUCE: un buffer más el conversor declarado
    REQUIRE(status.outputLatencySamples == kBuffer + 20);

    REQUIRE(rig.probe.start(measure(7)));
    const auto m = rig.run();
    REQUIRE(m.has_value());
    CHECK(m->ticket == 7);
    CHECK(m->outcome == LoopbackOutcome::Done);
    CHECK(m->repetitions == kLoopbackRepetitions);
    const int expected = 2 * kBuffer + 12 + 20 + extra;
    CHECK(std::abs(m->latencySamples - expected) <= 1);
    for (int r = 0; r < m->repetitions; ++r)
        CHECK(std::abs(m->lagsSamples[static_cast<std::size_t>(r)] - expected) <= 1);
    CHECK(m->spreadSamples <= 1);
    const int hostAdded = m->latencySamples - (status.inputLatencySamples + status.outputLatencySamples);
    CHECK(std::abs(hostAdded - extra) <= 1); // lo que nadie declara: el retardo extra del cable simulado
    CHECK(m->peakDb == Approx(-6.0f).margin(0.2f));
    CHECK(m->confidenceDb > 60.0f);
    CHECK(m->elapsedSamples <= samplesOf(kLoopbackBudgetMs) + samplesOf(kLoopbackRampMs) + kBuffer);
    CHECK_FALSE(rig.probe.busy());
}

TEST_CASE("ws054 probe: without a cable the result is NoSignal with the measured background",
          "[ws054][audio][loopback]")
{
    SECTION("the synthetic sine of the simulated device stays as background")
    {
        LoopRig rig(SimulatedLoopback{},
                    SimulatedInputFn{[](int channel, std::int64_t sample)
                                     {
                                         const double hz = 110.0 * channel;
                                         return 0.12589254f *
                                                static_cast<float>(std::sin(6.283185307 * hz * sample / kRate));
                                     }});
        REQUIRE(rig.probe.start(measure()));
        const auto m = rig.run();
        REQUIRE(m.has_value());
        CHECK(m->outcome == LoopbackOutcome::NoSignal);
        CHECK(m->repetitions == 0);
        CHECK(m->noiseFloorDb == Approx(-18.0f).margin(0.5f));
        CHECK(m->peakDb == Approx(-18.0f).margin(0.5f));
        // 100 ms de silencio + 1 s de escucha + la rampa de vuelta
        CHECK(m->elapsedSamples <= samplesOf(kLoopbackPreSilenceMs + kLoopbackListenMs + kLoopbackRampMs) + kBuffer);
    }
    SECTION("a silent input reports digital silence")
    {
        LoopRig rig(SimulatedLoopback{});
        REQUIRE(rig.probe.start(measure()));
        const auto m = rig.run();
        REQUIRE(m.has_value());
        CHECK(m->outcome == LoopbackOutcome::NoSignal);
        CHECK(m->noiseFloorDb == Approx(kLoopbackSilenceDb));
    }
    SECTION("the cable goes to another input")
    {
        LoopRig rig(cable(0, 1, 2));
        REQUIRE(rig.probe.start(measure(1, 0, 0)));
        const auto m = rig.run();
        REQUIRE(m.has_value());
        CHECK(m->outcome == LoopbackOutcome::NoSignal);
    }
}

TEST_CASE("ws054 probe: DC offset, high-pass filter and noise do not move the arrival", "[ws054][audio][loopback]")
{
    auto loop = cable(100);
    loop.dcOffset = 0.1f;               // -20 dBFS de offset en el conversor
    loop.highPassHz = 40.0;             // acoplamiento en alterna agresivo
    loop.noiseLevel = dbToGain(-50.0f); // fondo alto
    loop.gain = dbToGain(-6.0f);        // el cable atenúa: llega a -12 dBFS
    LoopRig rig(loop);
    REQUIRE(rig.probe.start(measure()));
    const auto m = rig.run();
    REQUIRE(m.has_value());
    REQUIRE(m->outcome == LoopbackOutcome::Done);
    CHECK(std::abs(m->latencySamples - (2 * kBuffer + 100)) <= 1);
    CHECK(m->spreadSamples <= 1);
    CHECK(m->peakDb == Approx(-12.0f).margin(0.5f));
    CHECK(m->noiseFloorDb < -45.0f); // el DC se resta: el fondo es el ruido, no el offset
    CHECK(m->confidenceDb > 30.0f);
}

TEST_CASE("ws054 probe: an inverted cable and other formats are measured the same", "[ws054][audio][loopback]")
{
    SECTION("inverted polarity")
    {
        auto loop = cable(37);
        loop.gain = -0.5f;
        LoopRig rig(loop);
        REQUIRE(rig.probe.start(measure()));
        const auto m = rig.run();
        REQUIRE(m.has_value());
        REQUIRE(m->outcome == LoopbackOutcome::Done);
        CHECK(std::abs(m->latencySamples - (2 * kBuffer + 37)) <= 1);
        CHECK(m->peakDb == Approx(-12.0f).margin(0.2f));
    }
    SECTION("96 kHz with a 256 sample buffer")
    {
        LoopRig rig(cable(1000), {}, nullptr, 256, 96000.0);
        REQUIRE(rig.probe.start(measure()));
        const auto m = rig.run();
        REQUIRE(m.has_value());
        REQUIRE(m->outcome == LoopbackOutcome::Done);
        CHECK(std::abs(m->latencySamples - (2 * 256 + 1000)) <= 1);
    }
    SECTION("44.1 kHz with a 32 sample buffer")
    {
        LoopRig rig(cable(5), {}, nullptr, 32, 44100.0);
        REQUIRE(rig.probe.start(measure()));
        const auto m = rig.run();
        REQUIRE(m.has_value());
        REQUIRE(m->outcome == LoopbackOutcome::Done);
        CHECK(std::abs(m->latencySamples - (2 * 32 + 5)) <= 1);
    }
}

TEST_CASE("ws054 probe: one outlier repetition does not move the median", "[ws054][audio][loopback]")
{
    // Cuentas del probe a 48 kHz: impulso 1 en la muestra 4800 (tras 100 ms), llegada en 4800 + L, repetición cerrada
    // 2 ms (96 muestras) después; la segunda emite 4800 muestras más tarde. El driver "pierde" 40 muestras sólo
    // durante la segunda vuelta.
    constexpr int kLoop = 2 * kBuffer;
    const std::int64_t rep1End = 4800 + kLoop + 96;
    const std::int64_t rep2Emit = rep1End + 1 + 4800;
    auto loop = cable(0);
    loop.noiseLevel = dbToGain(-90.0f);
    loop.delayChanges = {{rep1End + 500, 40}, {rep2Emit + kLoop + 40 + 96 + 200, 0}};
    LoopRig rig(loop);
    REQUIRE(rig.probe.start(measure()));
    const auto m = rig.run();
    REQUIRE(m.has_value());
    REQUIRE(m->outcome == LoopbackOutcome::Done);
    REQUIRE(m->repetitions == 3);
    CHECK(m->lagsSamples[0] == kLoop);
    CHECK(m->lagsSamples[1] == kLoop + 40);
    CHECK(m->lagsSamples[2] == kLoop);
    CHECK(m->latencySamples == kLoop);
    CHECK(m->spreadSamples == 40);
}

TEST_CASE("ws054 probe: cancel hands the output back to the graph with a ramp", "[ws054][audio][loopback]")
{
    SECTION("cancel while running")
    {
        SpyRenderer graph(0, 0.25f, 1);
        LoopRig rig(cable(0), {}, &graph);
        REQUIRE(rig.probe.start(measure(3)));
        std::vector<float> out1;
        std::vector<float> out2;
        // 50 ms: la rampa de bajada (5 ms) ya terminó y aún no salió el impulso (100 ms).
        auto m = rig.runCapturing(0.05, out1, out2);
        REQUIRE_FALSE(m.has_value());
        REQUIRE(out1.size() > 2400);
        CHECK(out1.front() == Approx(0.25f).margin(0.01f)); // empieza con el grafo
        CHECK(out1.back() == 0.0f);                         // salida de la prueba en silencio
        CHECK(std::all_of(out2.begin(), out2.end(), [](float v) { return v == 0.25f; })); // el otro canal, intacto

        REQUIRE(rig.probe.cancel() == LoopbackCancelResult::Requested);
        m = rig.runCapturing(0.05, out1, out2);
        REQUIRE(m.has_value());
        CHECK(m->ticket == 3);
        CHECK(m->outcome == LoopbackOutcome::Cancelled);
        CHECK(m->repetitions == 0);
        // Vuelve con la rampa de 5 ms: sin saltos mayores que un paso de rampa y al final el grafo entero.
        float maxStep = 0.0f;
        for (std::size_t i = 1; i < out1.size(); ++i)
            maxStep = std::max(maxStep, std::fabs(out1[i] - out1[i - 1]));
        CHECK(maxStep <= 0.25f / static_cast<float>(samplesOf(kLoopbackRampMs)) * 1.01f);
        CHECK(out1.back() == Approx(0.25f));
        CHECK_FALSE(rig.probe.busy());
        CHECK(rig.probe.cancel() == LoopbackCancelResult::NotRunning);
    }
    SECTION("cancel before the audio thread takes it")
    {
        LoopRig rig(cable(0));
        REQUIRE(rig.probe.start(measure()));
        CHECK(rig.probe.busy());
        CHECK(rig.probe.cancel() == LoopbackCancelResult::Cancelled);
        CHECK_FALSE(rig.probe.busy());
        rig.sim->renderBlocks(10);
        CHECK_FALSE(rig.probe.poll().has_value()); // no hay resultado que recoger
        REQUIRE(rig.probe.start(measure(2)));      // y se puede volver a medir
        const auto m = rig.run();
        REQUIRE(m.has_value());
        CHECK(m->ticket == 2);
        CHECK(m->outcome == LoopbackOutcome::Done);
    }
}

TEST_CASE("ws054 probe: zero allocations on the audio thread during a whole measurement", "[ws054][audio][loopback]")
{
    auto loop = cable(37);
    loop.noiseLevel = dbToGain(-70.0f);
    loop.highPassHz = 10.0;
    loop.dcOffset = 0.01f;
    loop.delayChanges = {{20000, 64}, {30000, 37}};
    PassthroughRenderer graph(1.0f);
    LoopRig rig(loop, {}, &graph);
    REQUIRE(rig.probe.start(measure()));
    std::optional<LoopbackMeasurement> m;
    std::uint64_t allocations = 0;
    std::uint64_t deallocations = 0;
    for (int b = 0; b < 3000 && !m; ++b)
    {
        {
            const test::ScopedAllocationCounter counter; // sólo el bloque del "driver": poll() es de main
            rig.sim->renderBlocks(1);
            allocations += counter.allocations();
            deallocations += counter.deallocations();
        }
        m = rig.probe.poll();
    }
    REQUIRE(m.has_value());
    CHECK(m->outcome == LoopbackOutcome::Done);
    CHECK(allocations == 0);
    CHECK(deallocations == 0);
}

TEST_CASE("ws054 probe: the impulse never exceeds -6 dBFS and only the chosen channels are touched",
          "[ws054][audio][loopback]")
{
    // Cable de la salida 2 a la entrada 2; el "grafo" escribe 0,25 en todas las salidas y apunta lo que ve en la
    // entrada 2 (la del retorno). La entrada 1 lleva una señal propia.
    SpyRenderer graph(1, 0.25f, 4 * static_cast<std::size_t>(kRate));
    LoopRig rig(cable(0, 2, 2), SimulatedInputFn{[](int channel, std::int64_t) { return channel == 1 ? 0.3f : 0.0f; }},
                &graph);
    auto config = measure(1, 1, 1);
    config.levelDb = 0.0f; // se recorta a -6 dBFS
    REQUIRE(rig.probe.start(config));
    std::vector<float> out1;
    std::vector<float> out2;
    const auto m = rig.runCapturing(3.0, out1, out2);
    REQUIRE(m.has_value());
    REQUIRE(m->outcome == LoopbackOutcome::Done);
    CHECK(std::abs(m->latencySamples - 2 * kBuffer) <= 1);
    CHECK(std::all_of(out1.begin(), out1.end(), [](float v) { return v == 0.25f; })); // la salida 1, intacta
    float peak = 0.0f;
    for (const float v : out2)
        peak = std::max(peak, std::fabs(v));
    CHECK(peak <= dbToGain(kLoopbackMaxLevelDb) * 1.0001f);
    CHECK(peak == Approx(dbToGain(kLoopbackMaxLevelDb)));
    // El grafo no oyó el retorno: tras la rampa de bajada, la entrada 2 le llega a 0 hasta que la medida termina.
    const auto& seen = graph.seen();
    const auto rampEnd = static_cast<std::size_t>(samplesOf(kLoopbackRampMs)) + 1;
    const auto measureEnd = static_cast<std::size_t>(m->elapsedSamples - samplesOf(kLoopbackRampMs)) - 1;
    REQUIRE(graph.seenCount() > measureEnd);
    float heard = 0.0f;
    for (std::size_t i = rampEnd; i < measureEnd; ++i)
        heard = std::max(heard, std::fabs(seen[i]));
    CHECK(heard == 0.0f);
    CHECK(out2.back() == 0.25f); // al terminar, la salida 2 vuelve al grafo
}

TEST_CASE("ws054 probe: the two second budget caps a very long round trip", "[ws054][audio][loopback]")
{
    // Vuelta de 30128 muestras (628 ms): cada repetición ocupa ~730 ms y la tercera no cabe en 2 s.
    LoopRig rig(cable(30000));
    REQUIRE(rig.probe.start(measure()));
    const auto m = rig.run(4.0);
    REQUIRE(m.has_value());
    CHECK(m->outcome == LoopbackOutcome::Done);
    CHECK(m->repetitions == 2);
    CHECK(m->latencySamples == 2 * kBuffer + 30000); // con dos, la menor de las centrales
    CHECK(m->elapsedSamples <= samplesOf(kLoopbackBudgetMs) + samplesOf(kLoopbackRampMs) + kBuffer);
}

TEST_CASE("ws054 probe: stopping the stream aborts and a closed channel is reported", "[ws054][audio][loopback]")
{
    SECTION("the renderer is released mid-measurement")
    {
        SpyRenderer graph(0, 0.0f, 1);
        LoopRig rig(cable(0), {}, &graph);
        REQUIRE(rig.probe.start(measure(9)));
        rig.sim->renderBlocks(20);
        REQUIRE_FALSE(rig.probe.poll().has_value());
        rig.sim->setRenderer(nullptr); // callback parado: releaseRender() del probe (y del grafo)
        CHECK(graph.releases == 1);
        const auto m = rig.probe.poll();
        REQUIRE(m.has_value());
        CHECK(m->ticket == 9);
        CHECK(m->outcome == LoopbackOutcome::Aborted);
        CHECK_FALSE(rig.probe.prepared());
        CHECK_FALSE(rig.probe.start(measure())); // sin preparar no se arma
    }
    SECTION("the chosen output is not open in the driver block")
    {
        LoopRig rig(cable(0));
        REQUIRE(rig.probe.start(measure(4, 5, 0))); // salida física 6: el dispositivo abrió 1 y 2
        rig.sim->renderBlocks(1);
        const auto m = rig.probe.poll();
        REQUIRE(m.has_value());
        CHECK(m->outcome == LoopbackOutcome::ChannelClosed);
        CHECK(m->ticket == 4);
    }
}

TEST_CASE("ws054 sim: the simulated-loopback launch flag", "[ws054][audio][loopback]")
{
    CHECK_FALSE(parseSimulatedLoopback("simulated").has_value());
    CHECK_FALSE(parseSimulatedLoopback("simulated-loopbackx").has_value());
    CHECK_FALSE(parseSimulatedLoopback("simulated-loopback=0:1:0").has_value());
    CHECK_FALSE(parseSimulatedLoopback("simulated-loopback=1:1:-3").has_value());
    CHECK_FALSE(parseSimulatedLoopback("simulated-loopback=a").has_value());
    CHECK_FALSE(parseSimulatedLoopback("simulated-loopback=1:1:1:1").has_value());
    const auto plain = parseSimulatedLoopback("simulated-loopback");
    REQUIRE(plain.has_value());
    CHECK(plain->enabled);
    CHECK(plain->output == 1);
    CHECK(plain->input == 1);
    CHECK(plain->extraDelaySamples == 0);
    CHECK(plain->noiseLevel > 0.0f);
    CHECK(plain->highPassHz > 0.0);
    const auto full = parseSimulatedLoopback("simulated-loopback=2:3:37");
    REQUIRE(full.has_value());
    CHECK(full->output == 2);
    CHECK(full->input == 3);
    CHECK(full->extraDelaySamples == 37);
    const auto partial = parseSimulatedLoopback("simulated-loopback=4");
    REQUIRE(partial.has_value());
    CHECK(partial->output == 4);
    CHECK(partial->input == 1);

    // applyLaunch() lo convierte en la fábrica del motor de audio (Device, como `--audio=simulated`).
    const std::vector<std::string> args{"--headless", "--audio=simulated-loopback=1:1:5"};
    const auto launch = parseEngineLaunch(args);
    REQUIRE(launch.has_value());
    EngineOptions options;
    applyLaunch(*launch, options);
    CHECK(options.audio == EngineAudioMode::Device);
    REQUIRE(options.audioEngineFactory);
    auto engine = options.audioEngineFactory();
    const AudioDeviceSetup setup{std::string(kSimulatedBackend),
                                 std::string(kSimulatedDevice),
                                 std::string(kSimulatedDevice),
                                 kRate,
                                 128,
                                 {},
                                 {}};
    const auto opened = engine->open(setup);
    REQUIRE(opened.ok);
    CHECK(opened.status.inputLatencySamples == 128);
    CHECK(opened.status.outputLatencySamples == 128);
    engine->close();
}

// Herramienta oculta (medida de WS-054): barre formatos, retardos y condiciones del cable
// simulado e imprime lo medido frente a lo esperado, más el coste del probe por bloque. No es parte de ctest.
TEST_CASE("ws054 measure: simulated loopback sweep", "[.][ws054-measure]")
{
    struct Case
    {
        const char* name;
        double rate;
        int buffer;
        int extra;
        int reportedIn;
        int reportedOut;
        float gain;
        float noiseDb; // pico; <= -200 = sin ruido
        double highPassHz;
        float dc;
    };
    const Case cases[] = {
        {"limpio", 48000.0, 64, 0, 0, 0, 1.0f, -300.0f, 0.0, 0.0f},
        {"conversores declarados", 48000.0, 64, 0, 33, 41, 1.0f, -90.0f, 0.0, 0.0f},
        {"37 sin declarar", 48000.0, 64, 37, 33, 41, 1.0f, -90.0f, 0.0, 0.0f},
        {"512 sin declarar", 48000.0, 64, 512, 0, 0, 1.0f, -80.0f, 20.0, 0.0f},
        {"4096 sin declarar", 48000.0, 64, 4096, 0, 0, 1.0f, -80.0f, 20.0, 0.0f},
        {"buffer 32 @ 44,1k", 44100.0, 32, 11, 0, 0, 1.0f, -80.0f, 10.0, 0.0f},
        {"buffer 256 @ 96k", 96000.0, 256, 100, 20, 20, 1.0f, -80.0f, 10.0, 0.0f},
        {"buffer 512 @ 48k", 48000.0, 512, 0, 0, 0, 1.0f, -80.0f, 10.0, 0.0f},
        {"cable -20 dB", 48000.0, 64, 7, 0, 0, 0.1f, -80.0f, 10.0, 0.0f},
        {"polaridad invertida", 48000.0, 64, 7, 0, 0, -1.0f, -80.0f, 10.0, 0.0f},
        {"DC 0,1 + paso alto 40 Hz", 48000.0, 64, 7, 0, 0, 0.5f, -60.0f, 40.0, 0.1f},
        {"fondo -40 dBFS", 48000.0, 64, 7, 0, 0, 1.0f, -40.0f, 10.0, 0.0f},
        {"fondo -20 dBFS", 48000.0, 64, 7, 0, 0, 1.0f, -20.0f, 10.0, 0.0f},
    };
    std::printf("%-28s %7s %6s %9s %9s %6s %8s %8s %8s %7s %4s %9s\n", "caso", "tasa", "buffer", "esperado", "medido",
                "error", "anadido", "pico dB", "fondo dB", "conf dB", "rep", "ms total");
    for (const auto& c : cases)
    {
        auto loop = cable(c.extra);
        loop.reportedInputSamples = c.reportedIn;
        loop.reportedOutputSamples = c.reportedOut;
        loop.gain = c.gain;
        loop.noiseLevel = c.noiseDb > -200.0f ? dbToGain(c.noiseDb) : 0.0f;
        loop.highPassHz = c.highPassHz;
        loop.dcOffset = c.dc;
        LoopRig rig(loop, {}, nullptr, c.buffer, c.rate);
        const auto status = rig.sim->status();
        REQUIRE(rig.probe.start(measure()));
        const auto m = rig.run(4.0);
        REQUIRE(m.has_value());
        const int expected = 2 * c.buffer + c.reportedIn + c.reportedOut + c.extra;
        const int added = m->latencySamples - (status.inputLatencySamples + status.outputLatencySamples);
        const char* outcome = m->outcome == LoopbackOutcome::Done ? "" : " (noSignal)";
        std::printf("%-28s %7.0f %6d %9d %9d %6d %8d %8.1f %8.1f %7.1f %4d %9.1f%s\n", c.name, c.rate, c.buffer,
                    expected, m->latencySamples, m->latencySamples - expected, added, m->peakDb, m->noiseFloorDb,
                    m->confidenceDb, m->repetitions, 1000.0 * static_cast<double>(m->elapsedSamples) / c.rate, outcome);
    }

    // Coste del probe por bloque de 64 muestras: en reposo (sólo reenvía) y midiendo.
    const auto timeBlocks = [](LoopRig& rig, int blocks)
    {
        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b)
            rig.sim->renderBlocks(1);
        return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / blocks;
    };
    PassthroughRenderer graph(1.0f);
    LoopRig idle(cable(0), {}, &graph);
    const double idleUs = timeBlocks(idle, 20000);
    LoopRig busy(cable(30000), {}, &graph); // la medida dura los 2 s del tope
    REQUIRE(busy.probe.start(measure()));
    const double busyUs = timeBlocks(busy, 1000); // 1,3 s de audio: toda la medida en curso
    std::printf(
        "\ncoste por bloque de 64 muestras (simulado + AudioCallbackCore + probe + passthrough): reposo %.2f us,"
        " midiendo %.2f us (periodo: %.0f us)\n",
        idleUs, busyUs, 1.0e6 * 64.0 / kRate);
}
