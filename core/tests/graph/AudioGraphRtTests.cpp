// WS-011 (b): T19 completo (ADR-0006 anexo H): el hilo de render de AudioGraph no asigna memoria. Escenario 64x8+8 del
// anexo F con fakes de retardo puro durante 10 000 bloques de 64 muestras; mientras, main hace commits con
// transiciones (insertar y quitar plugins), latencia en caliente vía runMaintenance(), cambio de alineación, recalls,
// controles de canal, envío y bypass, y retiro y re-adopción de instancias. El contador de WS-012 (operator new/delete
// por hilo) está armado durante todo el bucle de audio. WS-211: también las ganancias de entrada y de salida de la
// cadena, movidas en rampa entre -24 y +12 dB junto con el fader.

#include "../plugins/AllocationCounter.h"
#include "GraphHost.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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
constexpr int kInputs = 128;
constexpr int kOutputs = 144;
constexpr std::uint32_t kSpareFirst = 1001; // plugins de reserva para insertar, quitar y re-adoptar
constexpr std::uint32_t kSpareCount = 4;

std::unique_ptr<RecallPlan> scenarioRecall(int round)
{
    auto plan = std::make_unique<RecallPlan>();
    for (std::uint32_t c = 1; c <= 8; ++c)
        plan->channels.push_back({ChannelId{c}, -0.5f * static_cast<float>((round + static_cast<int>(c)) % 12), false});
    for (std::uint32_t p = 1; p <= 8; ++p)
    {
        plan->plugins.push_back({PluginId{p}, (round + static_cast<int>(p)) % 3 == 0});
        plan->params.push_back({PluginId{p}, {ParamEvent{ParamIndex{0}, 0.1f * static_cast<float>(round % 10), 0}}});
    }
    return plan;
}
} // namespace

TEST_CASE("T19 render: no allocation in the audio thread", "[graph][audio][rt][T19][ws211a]")
{
    constexpr int kBlocks = 10000;
    GraphHost host(kBlock, kInputs, kOutputs);
    RackLayout rack = buildScenario([&host](std::uint32_t id, const FakePlugin::Config& config)
                                    { host.addPlugin(id, 2, config); }, true, false);
    for (std::uint32_t id = kSpareFirst; id < kSpareFirst + kSpareCount; ++id)
        host.addPlugin(id, 2, lat(id % 2 == 0 ? 0 : 32));
    REQUIRE(host.commitRack(rack).ok());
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
    std::thread audio(
        [&]
        {
            const ScopedAllocationCounter counter;
            // Ritmo mínimo de 0,25 ms por bloque (espera activa, sin asignar) para que main intercale sus cambios.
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
                finite = finite && std::isfinite(outPtrs[0][kBlock - 1]) && std::isfinite(outPtrs[128][0]);
            }
            allocations = counter.allocations();
            deallocations = counter.deallocations();
            done.store(true, std::memory_order_release);
        });

    // Main: una acción cada ~1 ms hasta que el audio termina.
    int round = 0;
    int commits = 0;
    int failures = 0;
    bool spareInserted = false;
    bool global = false;
    while (!done.load(std::memory_order_acquire))
    {
        switch (round % 8)
        {
        case 0: // insertar o quitar un plugin en ch2 y ch3 (transición local)
        {
            spareInserted = !spareInserted;
            RackLayout edited = rack;
            if (spareInserted)
            {
                edited.channels[1].chain.insert(edited.channels[1].chain.begin() + 3, PluginId{kSpareFirst});
                edited.channels[2].chain.push_back(PluginId{kSpareFirst + 1});
            }
            failures += host.commitRack(edited).ok() ? 0 : 1;
            ++commits;
            break;
        }
        case 1:
            host.graph.setChannelControl({ChannelId{static_cast<std::uint32_t>(1 + round % 64)},
                                          -3.0f * static_cast<float>(round % 5), round % 7 == 0});
            // WS-211: ganancia de entrada en rampa, de -24 a +12 dB (canales y buses; WS-215 retiró la de salida)
            host.graph.setChannelStageControl({ChannelId{static_cast<std::uint32_t>(1 + (round * 7) % 72)},
                                               -24.0f + 4.5f * static_cast<float>(round % 9)});
            break;
        case 2:
            host.graph.setSendControl({ndNode(static_cast<std::uint32_t>(1 + round % 512)),
                                       -1.0f * static_cast<float>(round % 9), round % 11 == 0});
            host.graph.setStageMeters((round / 8) % 2 == 0); // WS-211: medición de etapas conmutando en caliente
            break;
        case 3:
            host.graph.setPluginControl({PluginId{static_cast<std::uint32_t>(1 + round % 520)}, round % 2 == 0});
            break;
        case 4:
            host.graph.submitRecall(scenarioRecall(round));
            break;
        case 5: // latencia en caliente de pl1 (1074 <-> 64): recompila tras la espera con el reloj de main
            host.plugin(1).setLatency((round / 8) % 2 == 0 ? 64 : 1074);
            for (int t = 0; t <= kLatencySettleMs; t += kGraphMaintenanceIntervalMs)
            {
                host.advanceMs(kGraphMaintenanceIntervalMs);
                host.graph.runMaintenance();
            }
            break;
        case 6:
            global = !global;
            failures +=
                host.graph.setCompileOptions({global ? OutputAlignment::Global : OutputAlignment::PerGroup, 0}).ok()
                    ? 0
                    : 1;
            ++commits;
            break;
        case 7: // retirar y re-adoptar la instancia de reserva de ch3 (si no está en la descripción vigente)
            if (!spareInserted && host.graph.retirePlugin(PluginId{kSpareFirst + 1}))
                host.addPlugin(kSpareFirst + 1, 2, lat(0));
            break;
        }
        host.graph.runMaintenance();
        ++round;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    audio.join();
    host.graph.runMaintenance();

    INFO("rondas de main: " << round << ", commits: " << commits);
    CHECK(allocations == 0);
    CHECK(deallocations == 0);
    CHECK(failures == 0);
    CHECK(finite);
    CHECK(host.graph.transitionBlocks() >= 20);
    CHECK(host.graph.recallsApplied() >= 10);
    CHECK(host.graph.latencyRecompiles() >= 4);
    CHECK(host.graph.oversizeBlocks() == 0);
    CHECK(host.graph.retiredPluginCount() == 0);
}
