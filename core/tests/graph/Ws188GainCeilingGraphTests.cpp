// WS-188: red de seguridad del grafo. Un fader, un envío o un recall con una ganancia por encima del máximo (+6 dB) o
// infinita, que no pasó por el editor de sesión, satura en linearGain: suena exactamente igual que +6 dB (la misma
// palabra de control, bit a bit) y la salida nunca contiene inf ni NaN. La conversión es de main; el audio sigue con
// la rampa de host de siempre y no asigna memoria. Fakes y DeviceBlock sintéticos, sin dispositivo ni ventanas.
// Nombres de TEST_CASE en ASCII.

#include "../plugins/AllocationCounter.h"
#include "GraphHost.h"
#include "graph/HostControls.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iterator>
#include <limits>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;

namespace
{
constexpr float kMaxDb = graph_detail::kMaxGainDb;
constexpr float kInf = std::numeric_limits<float>::infinity();
constexpr float kFloatMax = std::numeric_limits<float>::max();

/// Canal 1 (entrada 1 -> salida 1) con un envío nd1 post-fader al bus 3 (mono, salida 3).
RackLayout channelWithSend()
{
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {});
    ch1.sends = {sendToBus(1, 3)};
    return {{ch1, busChannel(3, 1, {3}, {})}};
}

/// Muestras no finitas (inf o NaN) de `signal`.
std::size_t nonFiniteCount(const std::vector<float>& signal)
{
    return static_cast<std::size_t>(
        std::count_if(signal.begin(), signal.end(), [](float x) { return !std::isfinite(x); }));
}

/// Muestras en las que `a` y `b` difieren (comparación exacta de float).
std::size_t differences(const std::vector<float>& a, const std::vector<float>& b)
{
    std::size_t count = a.size() == b.size() ? 0 : std::max(a.size(), b.size());
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i)
        count += a[i] != b[i] ? 1u : 0u;
    return count;
}

using SetGain = void (*)(GraphHost&, float);

void setFader(GraphHost& host, float db)
{
    host.graph.setChannelControl({ChannelId{1}, db, false});
}

void setSend(GraphHost& host, float db)
{
    host.graph.setSendControl({ndNode(1), db, false});
}
} // namespace

TEST_CASE("ws188 graph: fader and send above the maximum render exactly like +6 dB and stay finite", "[ws188][graph]")
{
    const float absurd = GENERATE(std::nextafter(6.0f, 7.0f), 12.0f, 1000.0f, 1.0e30f, kFloatMax, kInf);
    const SetGain set = GENERATE(as<SetGain>{}, &setFader, &setSend);
    INFO((set == &setFader ? "fader" : "envio") << " a " << absurd << " dB");
    const InputFn input = sine(440.0, 0.25f);
    GraphHost host(64, 1, 3);
    GraphHost reference(64, 1, 3); // el mismo cambio a +6 dB
    for (GraphHost* h : {&host, &reference})
    {
        REQUIRE(h->commitRack(channelWithSend()).ok());
        h->start();
        h->render(8, input);
    }
    set(host, absurd);
    set(reference, kMaxDb);
    host.render(40, input); // la rampa (480 muestras) y bastante más
    reference.render(40, input);

    for (const int output : {1, 3})
    {
        INFO("salida " << output);
        CHECK(nonFiniteCount(host.out(output)) == 0);
        CHECK(differences(host.out(output), reference.out(output)) == 0); // bit a bit: la misma palabra de control
    }
    // Y suena a +6 dB (no a 0 ni a silencio): 0,25 * 10^(6/20) ~ 0,499 en la salida que mueve el control.
    const auto& moved = host.out(set == &setFader ? 1 : 3);
    float peak = 0.0f;
    for (std::size_t i = moved.size() - 1024; i < moved.size(); ++i)
        peak = std::max(peak, std::fabs(moved[i]));
    CHECK(peak > 0.45f);
    CHECK(peak < 0.5f);
    CHECK(host.graph.committer().generation() == reference.graph.committer().generation()); // sin recompilar
}

TEST_CASE("ws188 graph: a recall above the maximum saturates and stays finite", "[ws188][graph][recall]")
{
    const InputFn input = sine(440.0, 0.25f);
    GraphHost host(64, 1, 3);
    GraphHost reference(64, 1, 3);
    for (GraphHost* h : {&host, &reference})
    {
        REQUIRE(h->commitRack(channelWithSend()).ok());
        h->start();
        h->render(8, input);
    }
    auto absurd = std::make_unique<RecallPlan>();
    absurd->channels = {{ChannelId{1}, 1000.0f, false}};
    absurd->sends = {{ndNode(1), kInf, false}};
    host.graph.submitRecall(std::move(absurd));
    auto top = std::make_unique<RecallPlan>();
    top->channels = {{ChannelId{1}, kMaxDb, false}};
    top->sends = {{ndNode(1), kMaxDb, false}};
    reference.graph.submitRecall(std::move(top));
    host.render(40, input);
    reference.render(40, input);

    CHECK(host.graph.recallsApplied() >= 1);
    for (const int output : {1, 3})
    {
        INFO("salida " << output);
        CHECK(nonFiniteCount(host.out(output)) == 0);
        CHECK(differences(host.out(output), reference.out(output)) == 0);
    }
    // La vista de main guarda el valor pedido (lo que el motor nunca deja entrar por protocolo ni por sesión); el
    // audio usa el saturado.
    const HostControls controls = host.graph.controls();
    REQUIRE_FALSE(controls.channels.empty());
    CHECK(controls.channels[0].gainDb == 1000.0f);
}

TEST_CASE("ws188 absurd gains do not allocate in the audio thread and never reach the output", "[ws188][graph][rt]")
{
    // 8 canales con envío post-fader a un bus; el hilo de audio renderiza 3000 bloques con el contador de asignaciones
    // armado y comprueba cada muestra de cada salida, mientras main lleva faders y envíos a valores absurdos, al tope,
    // al mínimo y normales.
    constexpr int kBlock = 64;
    constexpr int kChannels = 8;
    constexpr int kBlocks = 3000;
    GraphHost host(kBlock, kChannels, kChannels + 1);
    RackLayout rack;
    for (std::uint32_t c = 1; c <= kChannels; ++c)
    {
        ChannelStrip strip = linearChannel(c, {static_cast<int>(c)}, {static_cast<int>(c)}, {});
        strip.sends = {sendToBus(c, kChannels + 1)};
        rack.channels.push_back(strip);
    }
    rack.channels.push_back(busChannel(kChannels + 1, 1, {kChannels + 1}, {}));
    REQUIRE(host.commitRack(rack).ok());
    host.start();

    std::vector<std::vector<float>> ins(kChannels, std::vector<float>(kBlock));
    std::vector<std::vector<float>> outs(kChannels + 1, std::vector<float>(kBlock, 0.0f));
    std::vector<const float*> inPtrs;
    std::vector<float*> outPtrs;
    for (std::size_t c = 0; c < ins.size(); ++c)
    {
        for (int i = 0; i < kBlock; ++i)
            ins[c][static_cast<std::size_t>(i)] = 0.25f * std::sin(0.05f * static_cast<float>(i + 7 * c));
        inPtrs.push_back(ins[c].data());
    }
    for (auto& v : outs)
        outPtrs.push_back(v.data());

    std::atomic<bool> done{false};
    std::uint64_t allocations = 0;
    std::uint64_t deallocations = 0;
    std::uint64_t nonFinite = 0;
    float peak = 0.0f;
    std::thread audio(
        [&]
        {
            const ScopedAllocationCounter counter;
            auto next = std::chrono::steady_clock::now();
            for (int b = 0; b < kBlocks; ++b)
            {
                next += std::chrono::microseconds(250); // espera activa, sin asignar: main intercala sus cambios
                while (std::chrono::steady_clock::now() < next)
                {
                }
                for (float* out : outPtrs)
                    std::fill_n(out, kBlock, 0.0f);
                const DeviceBlock device{
                    inPtrs.data(), kChannels, outPtrs.data(), kChannels + 1, kBlock, static_cast<std::uint64_t>(b), 0};
                host.graph.render(device);
                for (const float* out : outPtrs)
                    for (int i = 0; i < kBlock; ++i)
                    {
                        if (!std::isfinite(out[i]))
                            ++nonFinite;
                        else
                            peak = std::max(peak, std::fabs(out[i]));
                    }
            }
            allocations = counter.allocations();
            deallocations = counter.deallocations();
            done.store(true, std::memory_order_release);
        });

    const float levels[] = {1000.0f, kInf, kFloatMax, kMaxDb, -60.0f, 1.0e30f, 0.0f, -12.0f};
    int round = 0;
    while (!done.load(std::memory_order_acquire))
    {
        const auto c = static_cast<std::uint32_t>(1 + round % kChannels);
        host.graph.setChannelControl(
            {ChannelId{c}, levels[static_cast<std::size_t>(round) % std::size(levels)], false});
        host.graph.setSendControl(
            {ndNode(c), levels[static_cast<std::size_t>(round + 3) % std::size(levels)], round % 11 == 0});
        ++round;
        // ~300 µs entre cambios, con yield (en Windows sleep_for de 500 µs duerme ~15 ms).
        const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(300);
        while (std::chrono::steady_clock::now() < until && !done.load(std::memory_order_acquire))
            std::this_thread::yield();
    }
    audio.join();
    host.graph.runMaintenance();

    INFO("rondas de main: " << round << ", pico " << peak);
    CHECK(round > 100);
    CHECK(allocations == 0);
    CHECK(deallocations == 0);
    CHECK(nonFinite == 0);
    // Cota: 8 canales de |x| <= 0,25 a +6 dB por el fader y por el envío al bus: 8 * 0,25 * 2 * 2 = 8.
    CHECK(peak <= 8.0f);
    CHECK(host.graph.transitionBlocks() == 0);
    CHECK(host.graph.oversizeBlocks() == 0);
}
