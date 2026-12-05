// WS-164 (CA6): T19 con salidas a bus y tomas intermedias. El hilo de render de AudioGraph no asigna memoria con un
// escenario de 32 canales estéreo x 4 plugins que salen a 4 grupos (en cadena hacia un Máster) y envían a 2 buses de
// efecto tomando la señal tras su segundo plugin y desde su entrada. Mientras el audio procesa 6000 bloques de 64
// muestras, main hace commits que cambian salidas a bus y tomas (transiciones locales), mueve faders y envíos
// (ganancias combinadas como las publica main) y, WS-211, las ganancias de entrada y de salida de la cadena en rampa,
// lanza recalls, conmuta el pánico y la alineación de salidas. El contador de WS-012 (operator new/delete por hilo)
// está armado durante todo el bucle de audio. Mismo banco que T19.

#include "../plugins/AllocationCounter.h"
#include "GraphHost.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;

namespace
{
constexpr int kBlock = 64;
constexpr std::uint32_t kChannels = 32;
constexpr std::uint32_t kFirstGroup = kChannels + 1; // 33..36: grupos (salen al Máster)
constexpr std::uint32_t kGroups = 4;
constexpr std::uint32_t kMaster = kFirstGroup + kGroups; // 37: Máster, salidas 1-2
constexpr std::uint32_t kReverb = kMaster + 1;           // 38: bus de efecto, salidas 3-4
constexpr std::uint32_t kDelay = kMaster + 2;            // 39: bus de efecto, salidas 5-6
constexpr int kInputs = 2 * static_cast<int>(kChannels);
constexpr int kOutputs = 8;

/// Canal `c` (1..32): 4 plugins (ids 4c-3..4c), sale al grupo `group` y envía a la reverb tras su 2º plugin (post) y
/// al delay desde su entrada (pre). `tapThird` cambia la primera toma al 3er plugin.
ChannelStrip scenarioChannel(std::uint32_t c, std::uint32_t group, bool tapThird)
{
    const int in = 2 * static_cast<int>(c) - 1;
    ChannelStrip strip = linearChannel(c, {in, in + 1}, {}, {4 * c - 3, 4 * c - 2, 4 * c - 1, 4 * c});
    strip.outBus = ChannelId{group};
    SendStrip reverb = sendToBus(2 * c - 1, kReverb);
    reverb.tap = plNode(tapThird ? 4 * c - 1 : 4 * c - 2);
    SendStrip delay = sendToBus(2 * c, kDelay, true);
    delay.tap = inNode(c);
    strip.sends = {reverb, delay};
    return strip;
}

RackLayout scenario(int round)
{
    RackLayout rack;
    for (std::uint32_t c = 1; c <= kChannels; ++c)
    {
        // Cada ronda mueve un canal distinto de grupo y le cambia la toma: transiciones locales.
        const bool moved = static_cast<std::uint32_t>(round) % kChannels == c - 1;
        const std::uint32_t group = kFirstGroup + (c + (moved ? 1u : 0u)) % kGroups;
        rack.channels.push_back(scenarioChannel(c, group, moved));
    }
    for (std::uint32_t g = 0; g < kGroups; ++g)
    {
        ChannelStrip group = busChannel(kFirstGroup + g, 2, {}, {200 + g});
        group.outBus = ChannelId{kMaster};
        rack.channels.push_back(group);
    }
    rack.channels.push_back(busChannel(kMaster, 2, {1, 2}, {210}));
    rack.channels.push_back(busChannel(kReverb, 2, {3, 4}, {211}));
    rack.channels.push_back(busChannel(kDelay, 2, {5, 6}, {212}));
    return rack;
}

std::unique_ptr<RecallPlan> scenarioRecall(int round)
{
    auto plan = std::make_unique<RecallPlan>();
    for (std::uint32_t c = 1; c <= 8; ++c)
    {
        const float channelDb = -0.5f * static_cast<float>((round + static_cast<int>(c)) % 12);
        plan->channels.push_back({ChannelId{c}, channelDb, false});
        // Envío a la reverb con toma intermedia post-fader: main publica envío + canal en el mismo plan.
        plan->sends.push_back({ndNode(2 * c - 1), -6.0f + channelDb, false});
    }
    return plan;
}
} // namespace

TEST_CASE("T19 render: no allocation with out bus and send taps", "[ws164][graph][audio][rt][T19][ws211a]")
{
    constexpr int kBlocks = 6000;
    GraphHost host(kBlock, kInputs, kOutputs);
    for (std::uint32_t c = 1; c <= kChannels; ++c)
        for (std::uint32_t k = 0; k < 4; ++k)
            host.addPlugin(4 * c - 3 + k, 2, lat(static_cast<int>((c + k) % 4) * 16));
    for (std::uint32_t id : {200u, 201u, 202u, 203u, 210u, 211u, 212u})
        host.addPlugin(id, 2, lat(id % 2 == 0 ? 0 : 32));
    REQUIRE(host.commitRack(scenario(-1)).ok());
    REQUIRE_FALSE(hasCycle(describeRack(scenario(-1))));
    host.start();

    std::vector<std::vector<float>> ins(kInputs, std::vector<float>(kBlock));
    std::vector<std::vector<float>> outs(kOutputs, std::vector<float>(kBlock, 0.0f));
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
    bool finite = true;
    bool audible = false;
    std::thread audio(
        [&]
        {
            const ScopedAllocationCounter counter;
            auto next = std::chrono::steady_clock::now();
            for (int b = 0; b < kBlocks; ++b)
            {
                next += std::chrono::microseconds(250);
                while (std::chrono::steady_clock::now() < next)
                {
                }
                for (float* out : outPtrs)
                    std::fill_n(out, kBlock, 0.0f);
                const DeviceBlock device{
                    inPtrs.data(), kInputs, outPtrs.data(), kOutputs, kBlock, static_cast<std::uint64_t>(b), 0};
                host.graph.render(device);
                for (int o = 0; o < 6; ++o)
                    finite = finite && std::isfinite(outPtrs[static_cast<std::size_t>(o)][kBlock - 1]);
                audible = audible || outPtrs[0][kBlock - 1] != 0.0f; // el Máster recibe los grupos
            }
            allocations = counter.allocations();
            deallocations = counter.deallocations();
            done.store(true, std::memory_order_release);
        });

    int round = 0;
    int commits = 0;
    int failures = 0;
    bool global = false;
    while (!done.load(std::memory_order_acquire))
    {
        switch (round % 7)
        {
        case 0: // un canal cambia de grupo y de toma (salen y entran dos conexiones de ese canal)
            failures += host.commitRack(scenario(round / 7)).ok() ? 0 : 1;
            ++commits;
            break;
        case 1:
            host.graph.setChannelControl({ChannelId{static_cast<std::uint32_t>(1 + round % kChannels)},
                                          -3.0f * static_cast<float>(round % 5), round % 7 == 0});
            // WS-211: ganancia de entrada en rampa en canales, grupos, Máster y buses de efecto (tomas `in` incluidas;
            // WS-215 retiró la de salida de la cadena)
            host.graph.setChannelStageControl({ChannelId{static_cast<std::uint32_t>(1 + (round * 5) % kDelay)},
                                               -24.0f + 6.0f * static_cast<float>(round % 9)});
            break;
        case 2: // envío con toma post-fader: el valor combinado que publicaría main
            host.graph.setSendControl({ndNode(static_cast<std::uint32_t>(1 + round % (2 * kChannels))),
                                       -6.0f - static_cast<float>(round % 9), round % 11 == 0});
            host.graph.setStageMeters((round / 7) % 2 == 0); // WS-211: medición de etapas conmutando en caliente
            break;
        case 3:
            host.graph.submitRecall(scenarioRecall(round));
            break;
        case 4: // pánico: los grupos siguen sonando con el seco, los envíos callan
            host.graph.setPanic((round / 7) % 2 == 0);
            break;
        case 5:
            global = !global;
            failures +=
                host.graph.setCompileOptions({global ? OutputAlignment::Global : OutputAlignment::PerGroup, 0}).ok()
                    ? 0
                    : 1;
            ++commits;
            break;
        case 6:
            host.graph.setPluginControl({PluginId{static_cast<std::uint32_t>(1 + round % 128)}, round % 2 == 0});
            break;
        }
        host.graph.runMaintenance();
        ++round;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    audio.join();
    host.graph.setPanic(false);
    host.graph.runMaintenance();

    INFO("rondas de main: " << round << ", commits: " << commits);
    CHECK(allocations == 0);
    CHECK(deallocations == 0);
    CHECK(failures == 0);
    CHECK(finite);
    CHECK(audible);
    CHECK(host.graph.transitionBlocks() >= 10);
    CHECK(host.graph.recallsApplied() >= 5);
    CHECK(host.graph.oversizeBlocks() == 0);
}
