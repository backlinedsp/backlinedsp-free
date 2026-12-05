// WS-011 (a): medidas preliminares del escenario 64x8+8 del anexo F y de los puntos "verificar en WS-011" que tocan a
// la entrega (a): tiempo de describeRack, compileGraph y commit(), bloque con el ejecutor de (a), comparación de
// identidades de una transición, memoria de líneas (potencias de 2 frente a tamaño exacto) y un modelo de la espera
// kLatencySettleMs. Son tests ocultos (etiqueta [.][measure]): no corren en ctest y se lanzan a mano para
// el informe de WS-011. La medida completa (T32, con fundidos y controles) es de WS-011(c).

#include "GraphTestUtils.h"
#include "graph/DelayLine.h"
#include "graph/GraphCompiler.h"
#include "graph/PlanExecutor.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <utility>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;
using graph_detail::DelayLinePool;

namespace
{
using Clock = std::chrono::steady_clock;

double ms(Clock::duration d)
{
    return std::chrono::duration<double, std::milli>(d).count();
}

double percentile(std::vector<double> v, double p)
{
    std::sort(v.begin(), v.end());
    const auto at = static_cast<std::size_t>(p * static_cast<double>(v.size()));
    return v[std::min(v.size() - 1, at)];
}

double median(std::vector<double> v)
{
    return percentile(std::move(v), 0.5);
}

double maxOf(const std::vector<double>& v)
{
    return *std::max_element(v.begin(), v.end());
}

double kib(std::size_t bytes)
{
    return static_cast<double>(bytes) / 1024.0;
}

/// Memoria del plan sin el pool de buffers ni el scratch (anexo F: "pasos, conexiones, identidades y punteros").
std::size_t planStructureBytes(const CompiledGraph& g)
{
    return sizeof(CompiledGraph) + g.steps.capacity() * sizeof(graph_detail::PlanStep) +
           g.edges.capacity() * sizeof(graph_detail::PlanEdge) + g.physical.capacity() * sizeof(int) +
           g.bufferLanes.capacity() * sizeof(float*) + g.blockChannels.capacity() * sizeof(float*) +
           g.identities.capacity() * sizeof(graph_detail::EdgeIdentity);
}

/// Comparación de identidades ordenadas de markTransition (ADR-0006 anexo A), sin asignar: marca en `fadeOut` las
/// conexiones de `old` que desaparecen o cambian y en `fadeIn` las nuevas o cambiadas de `neu`.
void markTransitionModel(const CompiledGraph& old, const CompiledGraph& neu, std::vector<char>& fadeOut,
                         std::vector<char>& fadeIn) noexcept
{
    std::fill(fadeOut.begin(), fadeOut.end(), 0);
    std::fill(fadeIn.begin(), fadeIn.end(), 0);
    std::size_t i = 0;
    std::size_t j = 0;
    const std::size_t oldCount = old.identities.size();
    const std::size_t newCount = neu.identities.size();
    while (i < oldCount || j < newCount)
    {
        const std::uint64_t a = i < oldCount ? old.identities[i].id : ~std::uint64_t{0};
        const std::uint64_t b = j < newCount ? neu.identities[j].id : ~std::uint64_t{0};
        if (i < oldCount && j < newCount && a == b)
        {
            ++i;
            ++j;
        }
        else if (j >= newCount || (i < oldCount && a < b))
            fadeOut[old.identities[i++].edge] = 1;
        else
            fadeIn[neu.identities[j++].edge] = 1;
    }
}

int countSet(const std::vector<char>& flags)
{
    return static_cast<int>(std::count(flags.begin(), flags.end(), char{1}));
}

/// Traza de latencia reportada por un plugin: escalones (instante en ms, valor) ordenados por instante.
struct LatencyTrace
{
    const char* name;
    int initial;
    std::vector<std::pair<int, int>> steps;
    int endMs;

    [[nodiscard]] int at(int t) const
    {
        int value = initial;
        for (const auto& [when, latency] : steps)
            if (when <= t)
                value = latency;
        return value;
    }

    [[nodiscard]] int lastChangeMs() const
    {
        return steps.empty() ? 0 : steps.back().first;
    }
};

struct SettleOutcome
{
    int recompiles = 0;
    int misalignedMs = 0;       ///< ms con la latencia reportada distinta de la compilada
    int longestMisaligned = 0;  ///< tramo continuo más largo desalineado
    int finalAlignedAfter = -1; ///< ms desde el último cambio de la traza hasta quedar alineado (-1: nunca)
};

/// Algoritmo de runMaintenance() (ADR-0006 anexo B) sobre una traza, con mantenimiento cada `tickMs` empezando en
/// `phaseMs`. Resolución de 1 ms para medir la desalineación.
SettleOutcome simulateSettle(const LatencyTrace& trace, int settleMs, int tickMs, int phaseMs)
{
    SettleOutcome outcome;
    int assumed = trace.initial;
    bool waiting = false;
    int waitValue = 0;
    int waitSince = 0;
    int stretch = 0;
    int lastMisaligned = -1;
    for (int t = 0; t <= trace.endMs; ++t)
    {
        if (t >= phaseMs && (t - phaseMs) % tickMs == 0)
        {
            const int now = trace.at(t);
            if (now == assumed)
                waiting = false;
            else if (!waiting || waitValue != now)
            {
                waiting = true;
                waitValue = now;
                waitSince = t;
            }
            else if (t - waitSince >= settleMs)
            {
                assumed = now;
                waiting = false;
                ++outcome.recompiles;
            }
        }
        if (trace.at(t) != assumed)
        {
            ++outcome.misalignedMs;
            outcome.longestMisaligned = std::max(outcome.longestMisaligned, ++stretch);
            lastMisaligned = t;
        }
        else
            stretch = 0;
    }
    if (assumed == trace.at(trace.endMs))
        outcome.finalAlignedAfter = std::max(0, lastMisaligned + 1 - trace.lastChangeMs());
    return outcome;
}

LatencyTrace periodic(const char* name, int initial, const std::vector<int>& values, int everyMs, int untilMs,
                      int finalValue, int endMs)
{
    LatencyTrace trace{name, initial, {}, endMs};
    std::size_t k = 0;
    for (int t = everyMs; t < untilMs; t += everyMs)
        trace.steps.emplace_back(t, values[k++ % values.size()]);
    trace.steps.emplace_back(untilMs, finalValue);
    return trace;
}
} // namespace

TEST_CASE("measure: preview of compile and block time of the 64x8+8 scenario", "[.][measure]")
{
    std::printf("WS-011 (a) medida preliminar: escenario 64x8+8 (anexo F), fakes de coste nulo, build Release\n");
    std::printf("(commit = describeRack + GraphCommitter::commit: compilar + publicar; sin fundidos ni controles, que "
                "son de WS-011 b)\n");
    struct Profile
    {
        const char* name;
        bool worst;
        OutputAlignment alignment;
    };
    for (const Profile& profile : {Profile{"tipico, Free", false, OutputAlignment::PerGroup},
                                   Profile{"peor, Free", true, OutputAlignment::PerGroup},
                                   Profile{"peor, Pro Global", true, OutputAlignment::Global}})
    {
        for (int block : {64, 512})
        {
            GraphRig rig(block, 128, 144);
            const RackLayout rack = buildScenario(rig, profile.worst, true);
            const auto table = rig.slots();
            const GraphCompileOptions options{profile.alignment, 0};

            // describeRack + compileGraph por separado, 30 veces con el mismo pool (sin publicar).
            std::vector<double> describeMs;
            std::vector<double> compileMs;
            DelayLinePool pool;
            graph_detail::CompileOutcome outcome;
            for (int run = 0; run < 30; ++run)
            {
                const auto t0 = Clock::now();
                const GraphDescription desc = describeRack(rack);
                const auto t1 = Clock::now();
                graph_detail::CompileRequest request;
                request.description = &desc;
                request.plugins = table;
                request.options = options;
                request.maxBlockSize = block;
                outcome = graph_detail::compileGraph(request, pool);
                const auto t2 = Clock::now();
                describeMs.push_back(ms(t1 - t0));
                compileMs.push_back(ms(t2 - t1));
            }
            REQUIRE(outcome.error == CommitError::None);
            const CompiledGraph& plan = *outcome.graph;

            // commit() completo en main: describeRack + compilar + publicar (destruye el pendiente sustituido).
            if (profile.alignment == OutputAlignment::Global)
                REQUIRE(rig.committer.setCompileOptions(options, table).ok());
            std::vector<double> commitMs;
            for (int run = 0; run < 30; ++run)
            {
                const auto t0 = Clock::now();
                const CommitResult committed = rig.committer.commit(describeRack(rack), table);
                commitMs.push_back(ms(Clock::now() - t0));
                REQUIRE(committed.ok());
            }

            // Memoria de las líneas del PDC: potencias de 2 (implementado), tamaño exacto y exacto con 25 % de margen
            // (redondeado a 16 muestras), que deja crecer el retardo sin sustituir la línea.
            std::size_t pow2Bytes = 0;
            std::size_t exactBytes = 0;
            std::size_t marginBytes = 0;
            int delayed = 0;
            for (const auto& edge : plan.edges)
                if (edge.delay > 0)
                {
                    ++delayed;
                    const auto lanes = static_cast<std::size_t>(edge.srcLanes);
                    const auto exact = static_cast<std::size_t>(edge.delay + block);
                    const auto margin =
                        (static_cast<std::size_t>(edge.delay) * 5 / 4 + static_cast<std::size_t>(block) + 15) / 16 * 16;
                    exactBytes += lanes * exact * sizeof(float);
                    marginBytes += lanes * margin * sizeof(float);
                    pow2Bytes +=
                        lanes * graph_detail::nextPowerOfTwo(static_cast<std::uint32_t>(exact)) * sizeof(float);
                }

            // Bloques con el ejecutor de (a).
            const auto n = static_cast<std::size_t>(block);
            std::vector<std::vector<float>> ins(128, std::vector<float>(n, 0.1f));
            std::vector<std::vector<float>> outs(144, std::vector<float>(n, 0.0f));
            std::vector<const float*> inPtrs;
            std::vector<float*> outPtrs;
            for (auto& v : ins)
                inPtrs.push_back(v.data());
            for (auto& v : outs)
                outPtrs.push_back(v.data());
            const DeviceBlock device{inPtrs.data(), 128, outPtrs.data(), 144, block, 0, 0};
            std::vector<double> blockMs;
            const int blocks = block == 64 ? 4000 : 1000;
            for (int b = 0; b < blocks; ++b)
            {
                for (auto& v : outs)
                    std::fill(v.begin(), v.end(), 0.0f);
                const auto t0 = Clock::now();
                const GraphFrame frame = rig.committer.exchange().acquire();
                graph_detail::runPlan(*frame.live, device, block);
                blockMs.push_back(ms(Clock::now() - t0));
            }
            rig.committer.exchange().collectRetired();
            const double periodMs = 1000.0 * block / 48000.0;

            std::printf("\n-- perfil %s, N=%d --\n", profile.name, block);
            std::printf("  describeRack: mediana %.3f ms | compileGraph: mediana %.3f ms, max %.3f ms | commit() "
                        "(describeRack + compilar + publicar): mediana %.3f ms, max %.3f ms (anexo F: < 2 ms)\n",
                        median(describeMs), median(compileMs), maxOf(compileMs), median(commitMs), maxOf(commitMs));
            std::printf("  pasos %zu, conexiones %zu (prestamo %lld), buffers %u, retardos %d (%zu en el informe)\n",
                        plan.steps.size(), plan.edges.size(),
                        static_cast<long long>(std::count_if(plan.edges.begin(), plan.edges.end(),
                                                             [](const graph_detail::PlanEdge& e)
                                                             { return e.mode == graph_detail::EdgeMode::Borrow; })),
                        plan.numBuffers, delayed, outcome.report.delays.size());
            std::printf("  memoria: pool de buffers %.1f KiB, scratch %.1f KiB, estructuras del plan %.1f KiB\n",
                        kib(plan.bufferPool.capacity() * sizeof(float)), kib(plan.scratch.capacity() * sizeof(float)),
                        kib(planStructureBytes(plan)));
            std::printf("  lineas PDC: potencias de 2 = %.0f KiB (pool real %.0f KiB) | exacto = %.0f KiB (-%.0f %%) | "
                        "exacto + 25 %% = %.0f KiB (-%.0f %%)\n",
                        kib(pow2Bytes), kib(pool.memoryBytes()), kib(exactBytes),
                        100.0 * (1.0 - static_cast<double>(exactBytes) / static_cast<double>(pow2Bytes)),
                        kib(marginBytes),
                        100.0 * (1.0 - static_cast<double>(marginBytes) / static_cast<double>(pow2Bytes)));
            std::printf("  bloque (acquire + runPlan, %d bloques): mediana %.4f ms, p99 %.4f ms, max %.4f ms = %.1f %% "
                        "del periodo de %.2f ms a 48 kHz (mediana)\n",
                        blocks, median(blockMs), percentile(blockMs, 0.99), maxOf(blockMs),
                        100.0 * median(blockMs) / periodMs, periodMs);
        }
    }

    // Cambio en caliente (anexo D en el escenario): pl1 de ch1 pasa de 1074 a 64. Conexiones que la transición funde y
    // coste de la comparación de identidades (la parte O(E) del bloque de escenificación; los fundidos son de b).
    {
        GraphRig rig(64, 128, 144);
        const RackLayout rack = buildScenario(rig, true, true);
        const auto table = rig.slots();
        const GraphDescription desc = describeRack(rack);
        DelayLinePool pool;
        graph_detail::CompileRequest request;
        request.description = &desc;
        request.plugins = table;
        request.maxBlockSize = 64;
        const auto before = graph_detail::compileGraph(request, pool);
        const std::size_t linesBefore = pool.memoryBytes();
        rig.plugin(1).setLatency(64);
        const auto after = graph_detail::compileGraph(request, pool);
        REQUIRE(before.graph != nullptr);
        REQUIRE(after.graph != nullptr);
        std::vector<char> fadeOut(before.graph->edges.size());
        std::vector<char> fadeIn(after.graph->edges.size());
        std::vector<double> mergeMs;
        for (int run = 0; run < 2000; ++run)
        {
            const auto t0 = Clock::now();
            markTransitionModel(*before.graph, *after.graph, fadeOut, fadeIn);
            mergeMs.push_back(ms(Clock::now() - t0));
        }
        std::printf("\n-- cambio en caliente en el escenario (peor, Free, N=64): pl1 1074 -> 64 --\n");
        std::printf(
            "  conexiones: %zu -> %zu; fundido de salida %d, de entrada %d; retardo maximo de salida %d -> %d\n",
            before.graph->edges.size(), after.graph->edges.size(), countSet(fadeOut), countSet(fadeIn),
            before.report.maxOutputSamples, after.report.maxOutputSamples);
        std::printf("  comparacion de identidades (modelo de markTransition, %zu + %zu): mediana %.4f ms, max %.4f "
                    "ms\n",
                    before.graph->identities.size(), after.graph->identities.size(), median(mergeMs), maxOf(mergeMs));
        std::printf("  lineas del pool: %.0f KiB antes, %.0f KiB despues (las que bajan de retardo se reutilizan; las "
                    "sustituidas quedan vivas hasta el retiro por generacion de WS-011 b)\n",
                    kib(linesBefore), kib(pool.memoryBytes()));
    }
    SUCCEED();
}

TEST_CASE("measure: latency settle policy model", "[.][measure]")
{
    // Modelo de la espera de runMaintenance() (ADR-0006 §4 y anexo B) con trazas sintéticas: no sustituye a la medida
    // con plugins reales y el plugin de tortura (WS-020); sirve para elegir el orden de magnitud de kLatencySettleMs.
    constexpr int kTick = kGraphMaintenanceIntervalMs;
    const std::vector<LatencyTrace> traces = {
        {"paso unico 0 -> 128 en t = 5 ms", 0, {{5, 128}}, 1000},
        periodic("T13: 0/128 cada 10 ms durante 200 ms, queda en 128", 0, {128, 0}, 10, 200, 128, 1000),
        periodic("arrastre: cambio cada 30 ms durante 1 s", 64, {128, 256, 512, 256}, 30, 1000, 512, 2000),
        periodic("arrastre lento: cambio cada 80 ms durante 1 s", 64, {128, 256, 512, 256}, 80, 1000, 512, 2000),
        {"modo HQ: 0 -> 1074 en t = 100 ms y vuelta en t = 600 ms", 0, {{100, 1074}, {600, 0}}, 1500},
    };
    std::printf("WS-011 (a) modelo de kLatencySettleMs (vigente %d ms), mantenimiento cada %d ms, peor caso sobre las "
                "%d fases del tick\n",
                kLatencySettleMs, kTick, kTick);
    std::printf("%-58s %7s %11s %12s %12s %13s\n", "traza", "settle", "recompil.", "desalin. ms", "tramo max ms",
                "fin -> ok ms");
    for (const LatencyTrace& trace : traces)
    {
        for (int settle : {0, 20, 40, 60, 100, 150, 200})
        {
            SettleOutcome worst;
            bool neverAligned = false;
            for (int phase = 0; phase < kTick; ++phase)
            {
                const SettleOutcome o = simulateSettle(trace, settle, kTick, phase);
                worst.recompiles = std::max(worst.recompiles, o.recompiles);
                worst.misalignedMs = std::max(worst.misalignedMs, o.misalignedMs);
                worst.longestMisaligned = std::max(worst.longestMisaligned, o.longestMisaligned);
                worst.finalAlignedAfter = std::max(worst.finalAlignedAfter, o.finalAlignedAfter);
                neverAligned = neverAligned || o.finalAlignedAfter < 0;
            }
            std::printf("%-58s %7d %11d %12d %12d %13d\n", trace.name, settle, worst.recompiles, worst.misalignedMs,
                        worst.longestMisaligned, neverAligned ? -1 : worst.finalAlignedAfter);
        }
    }
    SUCCEED();
}
