// WS-252 (a2) · CA-a6, medida del coste del render con el bus de escucha (método de Ws219MeasureTests.cpp, enmienda 1
// de ADR-0018: nanosegundos acumulados sobre muchos bloques, mediana de 15 tandas). El render (PlanExecutor,
// Transition, HostControls, AudioGraphImpl) no cambia en a1 ni en a2: lo que cambia es el plan, así que se mide en UN
// binario el plan de hoy (A, sin escucha: la misma descripción que antes de a1) frente a los planes con escucha.
// Variantes, en este orden fijo en cada ronda: A1 = sin escucha; L0 = escucha designada sin solos (debe ser A: misma
// descripción, se comprueba); L1 = un solo (PFL de ch1); L8 = ocho solos (PFL de ch1..ch8, latencias distintas: siete
// líneas propias en la escucha); A2 = sin escucha otra vez (control base contra base). Escenario: anexo F de ADR-0006,
// perfil típico, fakes de coste nulo, N = 64 y N = 512; escucha a -10 dB en el par 145-146. Además, el tiempo de commit
// en main al poner y quitar un solo. Test oculto: no corre en ctest; lo lanza el guion de medida de WS-252 a,
// que guarda la salida en bruto y la resume con 06-measure-resumen.py (criterio escrito antes de medir, en la cabecera
// del .sh).

#include "GraphHost.h"
#include "engine/Listen.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;

namespace
{
using Clock = std::chrono::steady_clock;

/// `runs` tandas de `blocks` bloques de render() seguidos; ns por bloque: mediana de las tandas (como Ws219).
double measureRender(GraphHost& host, int blocks, int runs)
{
    const auto samples = static_cast<std::size_t>(host.maxBlock);
    std::vector<std::vector<float>> ins(static_cast<std::size_t>(host.numInputs), std::vector<float>(samples));
    std::vector<std::vector<float>> outs(static_cast<std::size_t>(host.numOutputs), std::vector<float>(samples));
    std::vector<const float*> inPtrs;
    std::vector<float*> outPtrs;
    for (std::size_t c = 0; c < ins.size(); ++c)
    {
        for (std::size_t i = 0; i < samples; ++i)
            ins[c][i] = 0.25f * std::sin(0.05f * static_cast<float>(i + 7 * c));
        inPtrs.push_back(ins[c].data());
    }
    for (auto& v : outs)
        outPtrs.push_back(v.data());
    std::uint64_t index = 0;
    const auto block = [&]
    {
        const DeviceBlock device{
            inPtrs.data(), host.numInputs, outPtrs.data(), host.numOutputs, host.maxBlock, index++, 0};
        host.graph.render(device);
    };
    for (int i = 0; i < 500; ++i) // rampas, adopción y cachés
        block();
    std::vector<double> perBlock;
    for (int r = 0; r < runs; ++r)
    {
        for (auto& v : outs)
            std::fill(v.begin(), v.end(), 0.0f);
        const auto start = Clock::now();
        for (int k = 0; k < blocks; ++k)
            block();
        const double ns = std::chrono::duration<double, std::nano>(Clock::now() - start).count();
        perBlock.push_back(ns / static_cast<double>(blocks));
    }
    std::sort(perBlock.begin(), perBlock.end());
    return perBlock[perBlock.size() / 2];
}

constexpr int kListenLeft = 145; // el par de escucha, tras las 144 salidas del anexo F

ListenConfig measureListen()
{
    ListenConfig config;
    config.outputs = {kListenLeft, kListenLeft + 1};
    config.point = ListenPoint::Pfl;
    config.levelDb = -10.0f;
    return config;
}

std::vector<ChannelId> firstChannels(std::uint32_t count)
{
    std::vector<ChannelId> ids;
    for (std::uint32_t c = 1; c <= count; ++c)
        ids.push_back(ChannelId{c});
    return ids;
}

/// Un anexo F listo para medir con `solos` canales en solo por la escucha (0 = ninguno).
std::unique_ptr<GraphHost> scenarioHost(int block, std::uint32_t solos, GraphDescription* description = nullptr)
{
    auto host = std::make_unique<GraphHost>(block, 128, kListenLeft + 1);
    RackLayout rack = buildScenario([&host](std::uint32_t id, const FakePlugin::Config& config)
                                    { host->addPlugin(id, 2, config); }, false, true);
    const auto taps = addListenToLayout(rack, measureListen(), firstChannels(solos));
    REQUIRE(taps.size() == solos);
    host->graph.setChannelControl({kListenChannelId, measureListen().levelDb, false});
    REQUIRE(host->commitRack(rack).ok());
    host->start();
    if (description != nullptr)
        *description = describeRack(rack);
    return host;
}

double median(std::vector<double> values)
{
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}
} // namespace

TEST_CASE("measure: ws252a listen render cost", "[.][measure][ws252a-measure]")
{
    constexpr int kRuns = 15;
    constexpr int kRounds = 20;
    const std::vector<std::pair<int, int>> scenarios = {{64, 1000}, {512, 300}};
    const std::vector<std::pair<const char*, std::uint32_t>> variants = {
        {"A1", 0}, {"L0", 0}, {"L1", 1}, {"L8", 8}, {"A2", 0}};

    for (const auto& [block, blocks] : scenarios)
    {
        const std::string scenario = block == 64 ? "anexo F, N = 64, perfil típico" : "anexo F, N = 512, perfil típico";
        // L0: escucha designada sin solos = la descripción de hoy (addListenToLayout no añade nada).
        GraphDescription plain;
        GraphDescription designated;
        std::vector<std::unique_ptr<GraphHost>> hosts;
        for (const auto& [name, solos] : variants)
        {
            GraphDescription description;
            hosts.push_back(scenarioHost(block, solos, &description));
            if (std::string(name) == "A1")
                plain = description;
            if (std::string(name) == "L0")
                designated = description;
        }
        REQUIRE(designated == plain);
        for (int round = 1; round <= kRounds; ++round)
            for (std::size_t v = 0; v < variants.size(); ++v)
                std::printf("ronda %d | %s | %s | %.1f\n", round, scenario.c_str(), variants[v].first,
                            measureRender(*hosts[v], blocks, kRuns));
        std::fflush(stdout);
    }

    // Commit en main al poner y quitar un solo (1 y 8), con el grafo en marcha: mediana de 21 commits de cada.
    {
        GraphHost host(64, 128, kListenLeft + 1);
        RackLayout rack = buildScenario([&host](std::uint32_t id, const FakePlugin::Config& config)
                                        { host.addPlugin(id, 2, config); }, false, true);
        REQUIRE(host.commitRack(rack).ok());
        host.start();
        for (const std::uint32_t solos : {1u, 8u})
        {
            RackLayout soloed = rack;
            (void)addListenToLayout(soloed, measureListen(), firstChannels(solos));
            const GraphDescription on = describeRack(soloed);
            const GraphDescription off = describeRack(rack);
            std::vector<double> ms;
            for (int i = 0; i < 21; ++i)
            {
                const auto start = Clock::now();
                REQUIRE(host.graph.commit(i % 2 == 0 ? on : off).ok());
                ms.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
                (void)host.render(3, {}, true); // adopta y retira
            }
            std::printf("commit | %u solos | mediana %.3f ms | mín %.3f ms | máx %.3f ms\n", solos, median(ms),
                        *std::min_element(ms.begin(), ms.end()), *std::max_element(ms.begin(), ms.end()));
        }
        std::fflush(stdout);
    }
}
