// WS-252 (parte a1) · Bus de escucha en el grafo (ADR-0006 con las reglas R1-R3 de la nota de diseño,
// WS-252 a, §2). Con el GraphRig de WS-011 (compilador, intercambio y ejecutor reales, fakes de
// retardo puro, DeviceBlock sintéticos; sin dispositivo): las salidas de la PA son idénticas muestra a muestra con y
// sin tomas de escucha, también en los bloques de cada transición (CA-a1), en Free, Pro Global y Pro con latencia fija;
// el informe de latencia de la PA no cambia (R1); ninguna conexión de la PA cambia de línea (R2); el pánico no marca la
// escucha (R3); las fuentes en solo llegan alineadas a la escucha. Nombres de TEST_CASE en ASCII.

#include "GraphTestUtils.h"
#include "engine/Listen.h"
#include "graph/DelayLine.h"
#include "graph/GraphCompiler.h"
#include "graph/Transition.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <map>
#include <string>
#include <tuple>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;

namespace
{
constexpr int kBlock = 64;
constexpr int kInputs = 5;
constexpr int kOutputs = 6; // PA: 1-4; escucha: 5-6
constexpr std::size_t kMainOutputs = 4;

FakePlugin::Config latencyOf(int samples)
{
    FakePlugin::Config config;
    config.latency = samples;
    return config;
}

/// Entrada determinista distinta por canal y sin periodo corto: el mismo valor en las dos instancias del banco.
float signal(int channel, std::int64_t sample)
{
    return 0.25f * std::sin(0.0123f * static_cast<float>(sample) * static_cast<float>(channel)) +
           0.01f * static_cast<float>(channel);
}

/// Impulso unidad en la muestra `at` (lejos del primer bloque y de su fundido de entrada) de `channels`.
InputFn impulseAtSample(std::vector<int> channels, std::int64_t at)
{
    return [channels, at](int channel, std::int64_t sample)
    {
        if (sample != at)
            return 0.0f;
        for (int c : channels)
            if (c == channel)
                return 1.0f;
        return 0.0f;
    };
}

/// ch1: entrada 1 -> {pl1 (64) || seco} -> pre, salida 1-2, envío PRE a ch4 (sube a la línea de toma de ch1.pre);
/// ch2: entrada 2 -> pl2 (184) -> salida 1-2, envío post a ch4; ch3: entrada 3 sin plugins -> salida 3-4 (otro grupo);
/// ch4: bus estéreo con pl4 (0) -> salida 1-2; ch5: entrada 4 -> pl5 (32) -> sólo al grupo ch4 (outBus, sin salida);
/// ch6: entrada 5 -> pl6 (512) sin salida (más tarde que toda la PA: con `Global` y sin R1 movería su latencia).
RackLayout scenario(GraphRig& rig)
{
    rig.addPlugin(1, 1, latencyOf(64));
    rig.addPlugin(2, 1, latencyOf(184));
    rig.addPlugin(4, 2, latencyOf(0));
    rig.addPlugin(5, 1, latencyOf(32));
    rig.addPlugin(6, 1, latencyOf(512));
    ChannelStrip ch1 = linearChannel(1, {1}, {1, 2}, {1});
    ch1.routing = {{inNode(1), plNode(1), InputPort::Main},
                   {plNode(1), preNode(1), InputPort::Main},
                   {inNode(1), preNode(1), InputPort::Main}};
    ch1.sends = {sendToBus(2, 4, true)};
    ChannelStrip ch2 = linearChannel(2, {2}, {1, 2}, {2});
    ch2.sends = {sendToBus(3, 4)};
    ChannelStrip ch3 = linearChannel(3, {3}, {3, 4}, {});
    ChannelStrip ch4 = busChannel(4, 2, {1, 2}, {4});
    ChannelStrip ch5 = linearChannel(5, {4}, {}, {5});
    ch5.outBus = ChannelId{4};
    ChannelStrip ch6 = linearChannel(6, {5}, {}, {6});
    return {{ch1, ch2, ch3, ch4, ch5, ch6}};
}

RackLayout withListen(RackLayout rack, std::vector<std::uint32_t> soloed, ListenPoint point,
                      std::vector<int> outputs = {5, 6})
{
    ListenConfig config;
    config.outputs = std::move(outputs);
    config.point = point;
    std::vector<ChannelId> ids;
    for (const auto id : soloed)
        ids.push_back(ChannelId{id});
    (void)addListenToLayout(rack, config, ids);
    return rack;
}

bool isListenName(const std::string& name)
{
    return name.find("ls") != std::string::npos ||
           name.find(std::to_string(kListenChannelId.value)) != std::string::npos;
}

std::map<std::string, int> mainDelays(const LatencyReport& report)
{
    std::map<std::string, int> result;
    for (const auto& [name, delay] : delayMap(report))
        if (!isListenName(name))
            result[name] = delay;
    return result;
}

std::map<std::string, std::pair<int, int>> mainNodes(const LatencyReport& report)
{
    std::map<std::string, std::pair<int, int>> result;
    for (const auto& n : report.nodes)
        if (!isListenNodeId(n.node))
            result[graph_detail::formatNodeId(n.node)] = {n.inputSamples, n.outputSamples};
    return result;
}

graph_detail::CompileOutcome compile(const GraphDescription& desc, GraphRig& rig,
                                     const std::vector<graph_detail::PluginSlot>& table,
                                     graph_detail::DelayLinePool& pool, const GraphCompileOptions& options = {})
{
    graph_detail::CompileRequest request;
    request.description = &desc;
    request.plugins = table;
    request.options = options;
    request.maxBlockSize = rig.maxBlock;
    request.numPhysicalInputs = rig.numInputs;
    request.numPhysicalOutputs = rig.numOutputs;
    return graph_detail::compileGraph(request, pool);
}

/// Por conexión (nombre): línea, retardo del plan y si es toma.
std::map<std::string, std::tuple<const graph_detail::DelayLine*, int, bool>> edgePlan(const CompiledGraph& graph,
                                                                                      const GraphDescription& desc)
{
    std::map<std::string, std::tuple<const graph_detail::DelayLine*, int, bool>> result;
    for (const auto& edge : graph.edges)
        result[connectionName(desc.connections[edge.connection])] = {edge.line, edge.delay, edge.tap};
    return result;
}

std::map<std::string, int> fadeBits(const CompiledGraph& graph, const GraphDescription& desc)
{
    std::map<std::string, int> result;
    for (std::size_t e = 0; e < graph.edges.size(); ++e)
        if (graph.edgeFade[e] != 0)
            result[connectionName(desc.connections[graph.edges[e].connection])] = graph.edgeFade[e];
    return result;
}

const graph_detail::PlanStep* stepOf(const CompiledGraph& graph, NodeId id)
{
    for (const auto& step : graph.steps)
        if (step.id == id)
            return &step;
    return nullptr;
}
} // namespace

TEST_CASE("ws252a graph: main outputs bit identical with and without listen taps", "[ws252a][graph][listen]")
{
    const auto run = [](const GraphCompileOptions& options)
    {
        GraphRig reference(kBlock, kInputs, kOutputs);
        GraphRig rig(kBlock, kInputs, kOutputs);
        const RackLayout base = scenario(reference);
        (void)scenario(rig);
        REQUIRE(reference.commitRack(base).ok());
        REQUIRE(rig.commitRack(base).ok());
        if (!(options == GraphCompileOptions{}))
        {
            REQUIRE(reference.setOptions(options).ok());
            REQUIRE(rig.setOptions(options).ok());
        }
        // Poner, cambiar de punto, añadir, quitar, mono, el más tardío de todos (ch6) y volver a nada. Cada paso, un
        // commit y 6 bloques: la transición (fundido de salida, adopción, fundido de entrada) cae dentro.
        const std::vector<RackLayout> steps = {base,
                                               withListen(base, {1, 3}, ListenPoint::Pfl),
                                               withListen(base, {1, 2, 4, 5}, ListenPoint::Afl),
                                               withListen(base, {2, 6}, ListenPoint::Pfl),
                                               withListen(base, {4}, ListenPoint::Afl, {6}),
                                               withListen(base, {1, 2, 3, 4, 5, 6}, ListenPoint::Pfl),
                                               base};
        constexpr int kBlocksPerStep = 6;
        const Capture expected = reference.render(static_cast<int>(steps.size()) * kBlocksPerStep, signal);
        Capture got(kOutputs);
        for (const auto& layout : steps)
        {
            REQUIRE(rig.commitRack(layout).ok());
            const Capture part = rig.render(kBlocksPerStep, signal);
            for (std::size_t c = 0; c < static_cast<std::size_t>(kOutputs); ++c)
                got[c].insert(got[c].end(), part[c].begin(), part[c].end());
        }
        for (std::size_t c = 0; c < kMainOutputs; ++c)
        {
            REQUIRE(got[c].size() == expected[c].size());
            std::size_t mismatches = 0;
            for (std::size_t i = 0; i < got[c].size(); ++i)
                mismatches += got[c][i] != expected[c][i] ? 1 : 0;
            INFO("salida de la PA " << c + 1);
            CHECK(mismatches == 0);
        }
        // La escucha sonó (sólo en el banco con tomas) y la referencia no tiene nada en esas salidas.
        CHECK_FALSE(nonZero(got[4]).empty());
        CHECK_FALSE(nonZero(got[5]).empty());
        CHECK(nonZero(expected[4]).empty());
        CHECK(nonZero(expected[5]).empty());
    };
    SECTION("Free (PerGroup)")
    {
        run({});
    }
    SECTION("Pro Global")
    {
        run({OutputAlignment::Global, 0});
    }
    SECTION("Pro fixed latency 512")
    {
        run({OutputAlignment::PerGroup, 512});
    }
}

TEST_CASE("ws252a graph: listen never changes the main latency report", "[ws252a][graph][listen]")
{
    const auto check = [](const GraphCompileOptions& options)
    {
        GraphRig rig(kBlock, kInputs, kOutputs);
        const RackLayout base = scenario(rig);
        REQUIRE(rig.commitRack(base).ok());
        if (!(options == GraphCompileOptions{}))
            REQUIRE(rig.setOptions(options).ok());
        const LatencyReport before = rig.committer.latencyReport();
        // El más tardío (ch6, 512, sin salida física) en solo con otros: la escucha sale a 512.
        REQUIRE(rig.commitRack(withListen(base, {1, 2, 6}, ListenPoint::Pfl)).ok());
        const LatencyReport after = rig.committer.latencyReport();
        CHECK(pathMap(after) == pathMap(before)); // R1: la escucha no es un canal del informe
        CHECK(after.maxOutputSamples == before.maxOutputSamples);
        CHECK(mainDelays(after) == mainDelays(before));
        CHECK(mainNodes(after) == mainNodes(before));
        // Las tomas sí se alinean entre sí: ch1.pre sale a 64, ch2.pre a 184 y ch6.pre a 512.
        const auto delays = delayMap(after);
        const std::string listenIn = "ch" + std::to_string(kListenChannelId.value) + ".in";
        CHECK(delays.at("ls1->" + listenIn) == 512 - 64);
        CHECK(delays.at("ls2->" + listenIn) == 512 - 184);
        CHECK(delays.count("ls6->" + listenIn) == 0);
        CHECK(nodeLatency(after, makeNodeId(NodeSpace::ChannelOutput, kListenChannelId.value)) == std::pair{512, 512});
    };
    SECTION("Free (PerGroup)")
    {
        check({});
    }
    SECTION("Pro Global")
    {
        check({OutputAlignment::Global, 0});
    }
    SECTION("Pro fixed latency 256")
    {
        check({OutputAlignment::PerGroup, 256});
    }
}

TEST_CASE("ws252a graph: listen taps never move main edges to other lines", "[ws252a][graph][listen]")
{
    // R2. ch1.pre ya tiene línea de toma (su envío pre a ch4 sube 120 muestras). Con ch1 y ch6 (512) en solo, la toma
    // de ch1 necesita 448: si subiera a ch1.pre, esa línea crecería (otra línea para el envío de la PA) y la transición
    // la empezaría vacía. Lo mismo con AFL: la salida de ch1 (trim -> out, alineada 120) no puede pasar a la línea de
    // toma.
    GraphRig rig(kBlock, kInputs, kOutputs);
    const RackLayout base = scenario(rig);
    const auto table = rig.slots();
    for (const ListenPoint point : {ListenPoint::Pfl, ListenPoint::Afl})
    {
        graph_detail::DelayLinePool pool;
        const GraphDescription beforeDesc = describeRack(base);
        const GraphDescription afterDesc = describeRack(withListen(base, {1, 2, 6}, point));
        const auto before = compile(beforeDesc, rig, table, pool);
        const auto after = compile(afterDesc, rig, table, pool);
        REQUIRE(before.graph != nullptr);
        REQUIRE(after.graph != nullptr);
        const auto planBefore = edgePlan(*before.graph, beforeDesc);
        const auto planAfter = edgePlan(*after.graph, afterDesc);
        std::size_t listenEdges = 0;
        for (const auto& [name, plan] : planAfter)
        {
            if (isListenName(name))
            {
                ++listenEdges;
                CHECK_FALSE(std::get<2>(plan)); // ninguna conexión de escucha es una toma compartida
                continue;
            }
            INFO(name);
            REQUIRE(planBefore.count(name) == 1);
            CHECK(planBefore.at(name) == plan); // misma línea (puntero), mismo retardo, misma toma
        }
        CHECK(listenEdges > 0);
        for (const auto& step : before.graph->steps)
            if (const graph_detail::PlanStep* same = stepOf(*after.graph, step.id))
                CHECK(same->tapLine == step.tapLine);

        // La transición sólo funde conexiones de la escucha.
        graph_detail::markTransition(*before.graph, *after.graph);
        for (const auto& [name, bits] : fadeBits(*before.graph, beforeDesc))
        {
            INFO(name);
            CHECK(isListenName(name));
        }
        for (const auto& [name, bits] : fadeBits(*after.graph, afterDesc))
        {
            INFO(name);
            CHECK(isListenName(name));
        }
        const auto sets = transitionSets(*before.graph, beforeDesc, *after.graph, afterDesc);
        CHECK(sets.fadeOut.empty());
        for (const auto& name : sets.fadeIn)
            CHECK(isListenName(name));
    }
}

TEST_CASE("ws252a graph: panic never marks the listen", "[ws252a][graph][listen][panic]")
{
    // R3: con la escucha, las tomas no se callan con el pánico y lo que se oye con él en la PA no cambia.
    GraphRig rig(kBlock, kInputs, kOutputs);
    const RackLayout base = scenario(rig);
    const auto table = rig.slots();
    graph_detail::DelayLinePool pool;
    const GraphDescription beforeDesc = describeRack(base);
    const GraphDescription afterDesc = describeRack(withListen(base, {1, 2, 4}, ListenPoint::Pfl));
    const auto before = compile(beforeDesc, rig, table, pool);
    const auto after = compile(afterDesc, rig, table, pool);
    REQUIRE(before.graph != nullptr);
    REQUIRE(after.graph != nullptr);
    for (const std::uint32_t source : {1u, 2u, 4u})
    {
        const graph_detail::PlanStep* tap = stepOf(*after.graph, listenTapId(ChannelId{source}));
        REQUIRE(tap != nullptr);
        CHECK_FALSE(tap->panicMute);
        CHECK_FALSE(tap->panicBypass);
    }
    for (const NodeId id : {makeNodeId(NodeSpace::ChannelInput, kListenChannelId.value),
                            makeNodeId(NodeSpace::ChannelPre, kListenChannelId.value),
                            makeNodeId(NodeSpace::ChannelTrim, kListenChannelId.value)})
    {
        const graph_detail::PlanStep* step = stepOf(*after.graph, id);
        REQUIRE(step != nullptr);
        CHECK_FALSE(step->panicCross);
        CHECK_FALSE(step->panicBypass);
    }
    // La PA, igual que sin escucha: envíos a bus callados con el pánico, cruces y plugins igual.
    for (const auto& step : before.graph->steps)
    {
        const graph_detail::PlanStep* same = stepOf(*after.graph, step.id);
        REQUIRE(same != nullptr);
        INFO(graph_detail::formatNodeId(step.id));
        CHECK(same->panicMute == step.panicMute);
        CHECK(same->panicBypass == step.panicBypass);
        CHECK(same->panicCross == step.panicCross);
        CHECK(same->panicDelay == step.panicDelay);
    }
    CHECK(stepOf(*after.graph, ndNode(2))->panicMute);
}

TEST_CASE("ws252a graph: soloed sources are aligned at the listen input", "[ws252a][graph][listen][pdc]")
{
    // ch1 (sin plugins) sale por 1 y ch2 (pl2, 64) por 2: grupos distintos, la PA no los alinea. En la escucha (PFL de
    // los dos) llegan juntos: un único pico 2,0 en las dos salidas del par, 64 muestras después del impulso.
    GraphRig rig(kBlock, 2, kOutputs);
    rig.addPlugin(2, 1, latencyOf(64));
    const RackLayout base{{linearChannel(1, {1}, {1}, {}), linearChannel(2, {2}, {2}, {2})}};
    REQUIRE(rig.commitRack(withListen(base, {1, 2}, ListenPoint::Pfl)).ok());
    constexpr std::int64_t at = 20 * kBlock + 5;
    const Capture out = rig.render(30, impulseAtSample({1, 2}, at));
    CHECK(nonZero(out[0]) == std::map<std::int64_t, float>{{at, 1.0f}});
    CHECK(nonZero(out[1]) == std::map<std::int64_t, float>{{at + 64, 1.0f}});
    CHECK(nonZero(out[4]) == std::map<std::int64_t, float>{{at + 64, 2.0f}});
    CHECK(nonZero(out[5]) == std::map<std::int64_t, float>{{at + 64, 2.0f}});
}
