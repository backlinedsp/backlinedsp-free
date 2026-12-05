// WS-010: cuerpo del callback con bloques sintéticos y reloj inyectado (sin JUCE ni dispositivo): tabla de canales
// físicos, salidas a cero, delegación en el renderer (passthrough), trozos de maxBlockSize, medidores y eventos.

#include "audio/AudioCallbackCore.h"
#include "audio/PassthroughRenderer.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::audio_detail;

namespace
{
constexpr std::int64_t kMs = 1'000'000;

/// Reloj de prueba: process() lo lee dos veces por callback (inicio y fin); devuelve `start` y `start + duration`.
struct FakeClock
{
    static inline std::int64_t start = 0;
    static inline std::int64_t duration = 0;
    static inline bool nextIsEnd = false;
    static std::int64_t read() noexcept
    {
        const bool isEnd = nextIsEnd;
        nextIsEnd = !nextIsEnd;
        return isEnd ? start + duration : start;
    }
    static void set(std::int64_t startNs, std::int64_t durationNs)
    {
        start = startNs;
        duration = durationNs;
        nextIsEnd = false;
    }
};

/// Renderer que anota lo que recibe en un buffer preasignado.
class RecordingRenderer final : public AudioRenderer
{
public:
    struct Seen
    {
        int numInputs = 0;
        int numOutputs = 0;
        int numSamples = 0;
        std::uint64_t blockIndex = 0;
        std::uint64_t hostTimeNs = 0;
        std::array<bool, 4> inputPresent{};
        std::array<bool, 4> outputPresent{};
    };

    void prepareToRender(const RenderSpec&) override
    {
    }
    void releaseRender() override
    {
    }
    void render(const DeviceBlock& block) noexcept override
    {
        if (count >= seen.size())
            return;
        auto& s = seen[count++];
        s.numInputs = block.numInputs;
        s.numOutputs = block.numOutputs;
        s.numSamples = block.numSamples;
        s.blockIndex = block.blockIndex;
        s.hostTimeNs = block.hostTimeNs;
        for (int ch = 0; ch < block.numInputs && ch < 4; ++ch)
            s.inputPresent[static_cast<std::size_t>(ch)] = block.inputs[ch] != nullptr;
        for (int ch = 0; ch < block.numOutputs && ch < 4; ++ch)
            s.outputPresent[static_cast<std::size_t>(ch)] = block.outputs[ch] != nullptr;
    }

    std::array<Seen, 16> seen{};
    std::size_t count = 0;
};

std::vector<EngineEvent> drain(AudioCallbackCore& core)
{
    std::vector<EngineEvent> events;
    EngineEvent e;
    while (core.popEvent(e))
        events.push_back(e);
    return events;
}
} // namespace

TEST_CASE("audio: el callback arma el DeviceBlock por canal fisico y pone a cero las salidas", "[audio][callback]")
{
    FakeClock::set(0, kMs);
    AudioCallbackCore core(&FakeClock::read);
    // Dispositivo de 3 entradas y 2 salidas; activas: entradas físicas 1 y 3 (índices 0 y 2), salida física 2.
    const int activeIn[] = {0, 2};
    const int activeOut[] = {1};
    core.prepare(RenderSpec{48000.0, 64, 3, 2}, activeIn, activeOut);
    RecordingRenderer renderer;
    core.setRenderer(&renderer);
    core.aboutToStart();

    std::vector<float> in0(64, 0.5f), in2(64, 0.25f), out0(64, 0.7f); // la salida trae basura del driver
    const float* in[] = {in0.data(), in2.data()};
    float* out[] = {out0.data()};
    core.process(in, 2, out, 1, 64, 12345);

    REQUIRE(renderer.count == 1);
    const auto& s = renderer.seen[0];
    CHECK(s.numInputs == 3);
    CHECK(s.numOutputs == 2);
    CHECK(s.numSamples == 64);
    CHECK(s.blockIndex == 0);
    CHECK(s.hostTimeNs == 12345);
    CHECK(s.inputPresent[0]);
    CHECK_FALSE(s.inputPresent[1]);
    CHECK(s.inputPresent[2]);
    CHECK_FALSE(s.outputPresent[0]);
    CHECK(s.outputPresent[1]);
    for (const float v : out0)
        CHECK(v == 0.0f); // RecordingRenderer no escribe: la salida queda en silencio

    // Sin renderer también hay silencio.
    core.setRenderer(nullptr);
    std::fill(out0.begin(), out0.end(), 0.9f);
    core.process(in, 2, out, 1, 64, 0);
    CHECK(out0[0] == 0.0f);
    CHECK(out0[63] == 0.0f);
    CHECK(core.blocksProcessed() == 2);
}

TEST_CASE("audio: passthrough copia la entrada fisica N a la salida fisica N", "[audio][callback]")
{
    AudioCallbackCore core;
    const int activeIn[] = {0, 1};
    const int activeOut[] = {0, 1};
    const RenderSpec spec{48000.0, 480, 2, 2};
    core.prepare(spec, activeIn, activeOut);
    PassthroughRenderer passthrough(0.5f);
    passthrough.prepareToRender(spec);
    core.setRenderer(&passthrough);

    std::vector<float> l(480), r(480), outL(480), outR(480);
    for (int i = 0; i < 480; ++i)
    {
        l[static_cast<std::size_t>(i)] = static_cast<float>(i) / 480.0f;
        r[static_cast<std::size_t>(i)] = -0.5f;
    }
    const float* in[] = {l.data(), r.data()};
    float* out[] = {outL.data(), outR.data()};
    core.process(in, 2, out, 2, 480, 0);

    for (int i = 0; i < 480; ++i)
    {
        CHECK(outL[static_cast<std::size_t>(i)] == 0.5f * l[static_cast<std::size_t>(i)]);
        CHECK(outR[static_cast<std::size_t>(i)] == -0.25f);
    }
    CHECK(passthrough.renderedBlocks() == 1);
    CHECK(passthrough.lastSpec().maxBlockSize == 480);

    // Los medidores ven la entrada y la salida del mismo bloque.
    std::array<MeterReading, 4> readings{};
    REQUIRE(core.meters().readMeters(readings) == 4);
    CHECK(readings[1].key.point == MeterPoint::PhysicalInput);
    CHECK(readings[1].peak == 0.5f);
    CHECK(readings[3].key.point == MeterPoint::PhysicalOutput);
    CHECK(readings[3].peak == 0.25f);
}

TEST_CASE("audio: un callback mayor que maxBlockSize se procesa en trozos", "[audio][callback]")
{
    AudioCallbackCore core;
    const int active[] = {0};
    core.prepare(RenderSpec{48000.0, 64, 1, 1}, active, active);
    RecordingRenderer recorder;
    core.setRenderer(&recorder);

    std::vector<float> in0(160, 1.0f), out0(160, 3.0f);
    const float* in[] = {in0.data()};
    float* out[] = {out0.data()};
    core.process(in, 1, out, 1, 160, 0);

    REQUIRE(recorder.count == 3);
    CHECK(recorder.seen[0].numSamples == 64);
    CHECK(recorder.seen[1].numSamples == 64);
    CHECK(recorder.seen[2].numSamples == 32);
    CHECK(recorder.seen[2].blockIndex == 2);
    CHECK(out0[159] == 0.0f); // todo el callback quedó en silencio, no sólo el primer trozo
    CHECK(core.xruns().snapshot().samples == 160);
}

TEST_CASE("audio: el callback encola arranque, overrun y hueco hacia main", "[audio][callback][events]")
{
    AudioCallbackCore core(&FakeClock::read);
    const int active[] = {0};
    core.prepare(RenderSpec{48000.0, 480, 1, 1}, active, active); // periodo de 10 ms
    core.aboutToStart();

    std::vector<float> in0(480, 0.0f), out0(480, 0.0f);
    const float* in[] = {in0.data()};
    float* out[] = {out0.data()};

    // Bloque 0 en t = 0, tarda 2 ms: sólo StreamStarted.
    FakeClock::set(0, 2 * kMs);
    core.process(in, 1, out, 1, 480, 0);
    // Bloque 1 en t = 10 ms, tarda 11 ms: overrun.
    FakeClock::set(10 * kMs, 11 * kMs);
    core.process(in, 1, out, 1, 480, 0);
    // Bloque 2 en t = 45 ms (35 ms desde el anterior > 2 periodos): hueco.
    FakeClock::set(45 * kMs, 1 * kMs);
    core.process(in, 1, out, 1, 480, 0);

    const auto events = drain(core);
    REQUIRE(events.size() == 3);
    CHECK(events[0].kind == EngineEventKind::StreamStarted);
    CHECK(events[0].timeNs == 0);
    CHECK(events[1].kind == EngineEventKind::Overrun);
    CHECK(events[1].valueNs == 11 * kMs);
    CHECK(events[2].kind == EngineEventKind::CallbackGap);
    CHECK(events[2].valueNs == 35 * kMs);

    const auto x = core.xruns().snapshot();
    CHECK(x.overruns == 1);
    CHECK(x.gaps == 1);

    // Cola llena: los eventos se descartan y se cuentan; los contadores siguen exactos.
    const auto extra = kEngineEventQueueCapacity + 10;
    for (std::size_t i = 0; i < extra; ++i)
    {
        // Un callback cada 10 ms (sin huecos) que tarda 20 ms (overrun).
        FakeClock::set(45 * kMs + static_cast<std::int64_t>(i + 1) * 10 * kMs, 20 * kMs);
        core.process(in, 1, out, 1, 480, 0);
    }
    CHECK(core.droppedEvents() == 10);
    CHECK(core.xruns().snapshot().overruns == 1 + extra);
    CHECK(drain(core).size() == kEngineEventQueueCapacity);
}
