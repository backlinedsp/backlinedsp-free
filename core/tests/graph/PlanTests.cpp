// WS-011 (a): ejecutor del plan (anchos, canales físicos ausentes), líneas de retardo y escenario 64x8+8 del anexo F.
// Test T22 del anexo H, tests unitarios de DelayLine/DelayLinePool, estructura del escenario comparada con
// pdc_model.py y la parte (a) de T19 (acquire + runPlan sin asignar). Las medidas están en MeasureTests.cpp.

#include "../plugins/AllocationCounter.h"
#include "GraphTestUtils.h"
#include "graph/DelayLine.h"
#include "graph/GraphCompiler.h"
#include "graph/PlanExecutor.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;
using graph_detail::DelayLine;
using graph_detail::DelayLinePool;

namespace
{
/// WS-240: factores potencia de dos (1/8 y 1/1024), así cada producto es exacto y el valor no depende de que el
/// compilador fusione `a * b + c` en un FMA. Con 0,1 y 0,001, clang en arm64 lo fusiona en una llamada y no en otra
/// (la esperada del test, ya plegada con constantes) y el valor difería en 1 ulp aunque el grafo copiaba bien.
float ramp(int channel, std::int64_t sample)
{
    return 0.125f * static_cast<float>(channel) + static_cast<float>(sample % 500) / 1024.0f;
}
} // namespace

TEST_CASE("T22 widths: mono to stereo duplicates, stereo to mono averages", "[graph][plan][T22]")
{
    GraphRig rig(64, 4, 8);
    GraphDescription desc;
    // Mono [1] -> Sum estéreo -> salida [1,2]; estéreo [2,3] -> Sum mono -> salida [4].
    desc.nodes = {{inNode(1), NodeKind::PhysicalInput, 0, {1}, 1, ChannelId{1}},
                  {ndNode(1), NodeKind::Sum, 0, {}, 2, ChannelId{1}},
                  {outNode(1), NodeKind::PhysicalOutput, 0, {1, 2}, 2, ChannelId{1}},
                  {inNode(2), NodeKind::PhysicalInput, 0, {2, 3}, 2, ChannelId{2}},
                  {ndNode(2), NodeKind::Sum, 0, {}, 1, ChannelId{2}},
                  {outNode(2), NodeKind::PhysicalOutput, 0, {4}, 1, ChannelId{2}},
                  // Mono a dos salidas y estéreo a una sola salida (mapeo de PhysicalOutput).
                  {inNode(3), NodeKind::PhysicalInput, 0, {1}, 1, ChannelId{3}},
                  {outNode(3), NodeKind::PhysicalOutput, 0, {5, 6}, 1, ChannelId{3}},
                  {inNode(4), NodeKind::PhysicalInput, 0, {2, 3}, 2, ChannelId{4}},
                  {outNode(4), NodeKind::PhysicalOutput, 0, {7}, 2, ChannelId{4}}};
    desc.connections = {{inNode(1), ndNode(1), InputPort::Main},  {ndNode(1), outNode(1), InputPort::Main},
                        {inNode(2), ndNode(2), InputPort::Main},  {ndNode(2), outNode(2), InputPort::Main},
                        {inNode(3), outNode(3), InputPort::Main}, {inNode(4), outNode(4), InputPort::Main}};
    REQUIRE(rig.commit(desc).ok());
    const Capture out = rig.render(3, ramp);
    for (std::size_t i = 0; i < out[0].size(); ++i)
    {
        const auto s = static_cast<std::int64_t>(i);
        CHECK(out[0][i] == ramp(1, s));
        CHECK(out[1][i] == ramp(1, s));
        CHECK(out[3][i] == 0.5f * (ramp(2, s) + ramp(3, s)));
        CHECK(out[4][i] == ramp(1, s));
        CHECK(out[5][i] == ramp(1, s));
        CHECK(out[6][i] == 0.5f * (ramp(2, s) + ramp(3, s)));
    }
    CHECK(nonZero(out[2]).empty());
    CHECK(nonZero(out[7]).empty());

    // Canal físico nullptr en el DeviceBlock: silencio en la entrada y salida ignorada, sin fallo.
    std::vector<float> in2(64, 0.5f);
    std::vector<float> in3(64, 0.25f);
    std::vector<std::vector<float>> outs(8, std::vector<float>(64, 0.0f));
    const float* inputs[4] = {nullptr, in2.data(), in3.data(), nullptr};
    float* outputs[8] = {outs[0].data(), nullptr,        outs[2].data(), outs[3].data(),
                         outs[4].data(), outs[5].data(), outs[6].data(), outs[7].data()};
    const DeviceBlock block{inputs, 4, outputs, 8, 64, 0, 0};
    rig.renderRaw(block);
    for (int i = 0; i < 64; ++i)
    {
        CHECK(outs[0][static_cast<std::size_t>(i)] == 0.0f);   // entrada 1 desactivada
        CHECK(outs[3][static_cast<std::size_t>(i)] == 0.375f); // (0,5 + 0,25) / 2
    }
    // Un DeviceBlock con menos canales que los que pide el grafo tampoco falla.
    const DeviceBlock narrow{inputs, 1, outputs, 1, 64, 1, 0};
    rig.renderRaw(narrow);
}

TEST_CASE("plan: delay line delays across blocks and wraps", "[graph][plan][delay]")
{
    constexpr int kBlock = 64;
    for (int delay : {0, 10, 64, 100, 1000})
    {
        DelayLine line(2, delay + kBlock);
        CHECK(line.capacity() >= delay + kBlock);
        CHECK((line.capacity() & (line.capacity() - 1)) == 0); // potencia de dos
        std::vector<float> in0(kBlock), in1(kBlock), out0(kBlock), out1(kBlock);
        const float* src[2] = {in0.data(), in1.data()};
        float* dst[2] = {out0.data(), out1.data()};
        std::int64_t position = 0;
        bool exact = true;
        for (int block = 0; block < 60; ++block)
        {
            for (int i = 0; i < kBlock; ++i)
            {
                in0[static_cast<std::size_t>(i)] = static_cast<float>(position + i + 1);
                in1[static_cast<std::size_t>(i)] = -static_cast<float>(position + i + 1);
            }
            line.process(src, dst, kBlock, delay);
            for (int i = 0; i < kBlock; ++i)
            {
                const std::int64_t source = position + i - delay;
                const float expected = source < 0 ? 0.0f : static_cast<float>(source + 1);
                exact = exact && out0[static_cast<std::size_t>(i)] == expected &&
                        out1[static_cast<std::size_t>(i)] == -expected;
            }
            position += kBlock;
        }
        CHECK(exact);
    }
}

TEST_CASE("plan: delay line pool reuses lines by key", "[graph][plan][delay]")
{
    DelayLinePool pool;
    const graph_detail::DelayKey key{plNode(1), ndNode(1), InputPort::Main};
    DelayLine* a = pool.acquireDelayLine(key, 2, 200);
    CHECK(pool.acquireDelayLine(key, 2, 250) == a); // cabe (capacidad 256): misma línea, su contenido sigue
    const std::size_t before = pool.memoryBytes();
    DelayLine* b = pool.acquireDelayLine(key, 2, 300); // no cabe: otra, la anterior sigue viva
    CHECK(b != a);
    CHECK(pool.memoryBytes() == before + b->memoryBytes());
    CHECK(pool.find(key) == b);
    CHECK(pool.acquireDelayLine(key, 1, 10) != b); // otro ancho
    CHECK(pool.acquireDelayLine({plNode(1), ndNode(1), InputPort::Sidechain}, 2, 10) != nullptr);
    CHECK(pool.lineCount() == 2);
    pool.clear();
    CHECK(pool.lineCount() == 0);
    CHECK(pool.memoryBytes() == 0);
}

TEST_CASE("plan: 64x8+8 scenario matches the pdc_model structure", "[graph][plan][scenario]")
{
    struct Profile
    {
        bool worst;
        OutputAlignment alignment;
        std::size_t delayed;
        int maxOutput;
    };
    // Cifras del modelo de WS-021 (anexo F): conexiones con retardo y latencia máxima de salida.
    for (const Profile& profile :
         {Profile{false, OutputAlignment::PerGroup, 336, 368}, Profile{true, OutputAlignment::PerGroup, 504, 1442},
          Profile{true, OutputAlignment::Global, 567, 1442}})
    {
        GraphRig rig(64, 128, 144);
        const RackLayout rack = buildScenario(rig, profile.worst, true);
        const GraphDescription desc = describeRack(rack);
        REQUIRE(desc.nodes.size() == 1320);
        REQUIRE(desc.connections.size() == 1760);
        if (profile.alignment == OutputAlignment::Global)
            REQUIRE(rig.setOptions({OutputAlignment::Global, 0}).ok());
        const CommitResult result = rig.commit(desc);
        REQUIRE(result.ok());
        CHECK(result.warnings.empty());
        const LatencyReport& report = rig.committer.latencyReport();
        CHECK(report.delays.size() == profile.delayed);
        CHECK(report.maxOutputSamples == profile.maxOutput);

        rig.render(1, {});
        const GraphFrame frame = rig.committer.exchange().acquire();
        REQUIRE(frame.live != nullptr);
        const CompiledGraph& g = *frame.live;
        const auto borrowed = std::count_if(g.edges.begin(), g.edges.end(), [](const graph_detail::PlanEdge& e)
                                            { return e.mode == graph_detail::EdgeMode::Borrow; });
        CHECK(borrowed == 672);
        CHECK(g.numBuffers == 18);
        CHECK(g.steps.size() == 1320);
        CHECK(g.identities.size() == 1760);
    }
}

TEST_CASE("plan: acquire and runPlan do not allocate while main commits", "[graph][plan][rt]")
{
    // Parte (a) de T19: el hilo de audio hace acquire() + runPlan() con el contador de WS-012 armado durante todo su
    // bucle, mientras main recompila el escenario 64x8+8 (latencia en caliente de pl1 1074 <-> 64, que cambia retardos
    // y sustituye líneas, y alineación PerGroup <-> Global) y vacía la cola de retirados. Los fundidos, controles y
    // recalls se añaden en WS-011(b), que completa T19.
    constexpr int kBlock = 64;
    constexpr int kBlocks = 3000; // mínimo; el audio sigue hasta que main termina sus kCommits
    constexpr int kCommits = 40;
    GraphRig rig(kBlock, 128, 144);
    const RackLayout rack = buildScenario(rig, true, false);
    REQUIRE(rig.commitRack(rack).ok());

    std::vector<std::vector<float>> ins(128, std::vector<float>(kBlock, 0.25f));
    std::vector<std::vector<float>> outs(144, std::vector<float>(kBlock, 0.0f));
    std::vector<const float*> inPtrs;
    std::vector<float*> outPtrs;
    for (auto& v : ins)
        inPtrs.push_back(v.data());
    for (auto& v : outs)
        outPtrs.push_back(v.data());

    std::atomic<bool> done{false};
    std::atomic<int> commitsDone{0};
    std::uint64_t allocations = 0;
    std::uint64_t deallocations = 0;
    int adoptions = 0;
    int stagings = 0;
    std::thread audio(
        [&]
        {
            const ScopedAllocationCounter counter;
            for (int b = 0; b < kBlocks || commitsDone.load(std::memory_order_acquire) < kCommits; ++b)
            {
                for (float* out : outPtrs)
                    std::fill_n(out, kBlock, 0.0f);
                const DeviceBlock device{
                    inPtrs.data(), 128, outPtrs.data(), 144, kBlock, static_cast<std::uint64_t>(b), 0};
                const GraphFrame frame = rig.committer.exchange().acquire();
                adoptions += frame.firstBlock ? 1 : 0;
                stagings += frame.incoming != nullptr ? 1 : 0;
                if (frame.live != nullptr)
                    graph_detail::runPlan(*frame.live, device, kBlock);
            }
            allocations = counter.allocations();
            deallocations = counter.deallocations();
            done.store(true, std::memory_order_release);
        });

    int commits = 0;
    const auto table = rig.slots();
    const GraphDescription desc = describeRack(rack);
    while (!done.load(std::memory_order_acquire))
    {
        if (commits == kCommits)
        {
            rig.committer.exchange().collectRetired();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        rig.plugin(1).setLatency(commits % 2 == 0 ? 64 : 1074);
        CommitResult result;
        if (commits % 5 == 4)
        {
            const OutputAlignment alignment = commits % 10 == 4 ? OutputAlignment::Global : OutputAlignment::PerGroup;
            result = rig.committer.setCompileOptions({alignment, 0}, table);
        }
        else
            result = rig.committer.commit(desc, table);
        CHECK(result.ok());
        commitsDone.store(++commits, std::memory_order_release);
        rig.committer.exchange().collectRetired();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    audio.join();
    rig.committer.exchange().collectRetired();

    CHECK(allocations == 0);
    CHECK(deallocations == 0);
    CHECK(commits == kCommits);
    CHECK(stagings > 5);
    CHECK(adoptions > 5);
}
