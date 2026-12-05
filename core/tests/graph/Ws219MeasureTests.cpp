// WS-219 b1 · b1-CA8, medida fina (pedida tras el NO PASA literal a N = 512 con la medida de 1 µs): coste
// del render en nanosegundos acumulados sobre muchos bloques, en tres escenarios: el anexo F de ADR-0006 con N = 64 y
// N = 512 (perfil típico, fakes de coste nulo) y el peor caso para el cambio de WS-219: 64 canales estéreo, todos con
// cadena (un plugin de coste nulo cada uno: 64 pre con cruce y casi nada más que mover), bloque de 64. El MISMO archivo
// se compila en la base (HEAD sin b1) y en b1: la escucha (BACKLINEDSP_MEASURE_LISTEN=1, ch1..ch8) sólo existe en b1 y
// se detecta al compilar (requires), así que el código que se mide es idéntico en los dos binarios. Test oculto: no
// corre en ctest; lo lanza el guion de medida de WS-219 b1.

#include "GraphHost.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;

namespace
{
using Clock = std::chrono::steady_clock;

/// ¿Variable de entorno `name` = "1"? (sin getenv, que MSVC marca como inseguro).
bool fineEnvFlag(const char* name)
{
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t length = 0;
    const bool set = _dupenv_s(&value, &length, name) == 0 && value != nullptr && value[0] == '1';
    std::free(value);
    return set;
#else
    const char* value = std::getenv(name);
    return value != nullptr && value[0] == '1';
#endif
}

/// Escucha de la entrada en ch1..ch`channels` si el grafo la tiene (b1); en la base no existe y no hace nada.
template <typename Graph> bool listenFirstChannels(Graph& graph, std::uint32_t channels)
{
    if constexpr (requires(Graph& g) { g.setInputListen(ChannelId{1}, true); })
    {
        for (std::uint32_t c = 1; c <= channels; ++c)
            graph.setInputListen(ChannelId{c}, true);
        return true;
    }
    else
    {
        (void)graph;
        (void)channels;
        return false;
    }
}

struct FineResult
{
    double median = 0.0; ///< mediana de las tandas, ns por bloque
    double min = 0.0;
};

/// `runs` tandas de `blocks` bloques de render() seguidos (buffers preparados una vez, salidas a cero al empezar cada
/// tanda); el tiempo de cada tanda entre dos lecturas del reloj, dividido por `blocks`.
FineResult measureRender(GraphHost& host, int blocks, int runs)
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
    return {perBlock[perBlock.size() / 2], perBlock.front()};
}

void report(const char* scenario, const FineResult& r, int blocks, int runs)
{
    std::printf("-- %s --\n", scenario);
    std::printf("render: mediana %.1f ns por bloque (mín %.1f ns; %d tandas de %d bloques)\n", r.median, r.min, runs,
                blocks);
}
} // namespace

TEST_CASE("measure: ws219 fine render cost", "[.][measure][ws219b1-measure]")
{
    const bool listen = fineEnvFlag("BACKLINEDSP_MEASURE_LISTEN");
    constexpr int kRuns = 15;

    // Anexo F, perfil típico, N = 64 y N = 512.
    for (const auto& [block, blocks] : {std::pair{64, 1000}, std::pair{512, 300}})
    {
        GraphHost host(block, 128, 144);
        const RackLayout rack = buildScenario([&host](std::uint32_t id, const FakePlugin::Config& config)
                                              { host.addPlugin(id, 2, config); }, false, true);
        REQUIRE(host.commitRack(rack).ok());
        host.start();
        const bool listening = listen && listenFirstChannels(host.graph, 8);
        if (block == 64)
            std::printf("WS-219 b1: escucha de la entrada en ch1..ch8 %s\n",
                        listening ? "ENCENDIDA" : (listen ? "pedida, no existe en este binario" : "apagada"));
        const FineResult result = measureRender(host, blocks, kRuns);
        report(block == 64 ? "anexo F, N = 64, perfil típico" : "anexo F, N = 512, perfil típico", result, blocks,
               kRuns);
    }

    // Peor caso para el cambio: 64 canales estéreo con un plugin de coste nulo cada uno, N = 64.
    {
        constexpr int kChannels = 64;
        GraphHost host(64, 2 * kChannels, 2 * kChannels);
        RackLayout rack;
        for (std::uint32_t c = 1; c <= kChannels; ++c)
        {
            FakePlugin::Config config = lat(0);
            config.zeroCost = true;
            host.addPlugin(c, 2, config);
            const int left = 2 * static_cast<int>(c) - 1;
            rack.channels.push_back(linearChannel(c, {left, left + 1}, {left, left + 1}, {c}));
        }
        REQUIRE(host.commitRack(rack).ok());
        host.start();
        REQUIRE(host.graph.panicBlockCount() == kChannels);
        if (listen)
            listenFirstChannels(host.graph, 8);
        constexpr int kBlocks = 5000;
        report("peor caso: 64 canales con cadena, N = 64", measureRender(host, kBlocks, kRuns), kBlocks, kRuns);
    }
}
