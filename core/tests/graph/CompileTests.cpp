// WS-011 (a): validación, ciclos, huérfanos, entradas silenciosas, determinismo y plan por vida útil del compilador
// (ADR-0006 anexo B y anexo G). Tests T04, T05, T20, T21 y T30 del anexo H.

#include "GraphTestUtils.h"
#include "graph/GraphCompiler.h"

#include <catch2/catch_test_macros.hpp>

#include <stdexcept>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::test;
using graph_detail::EdgeMode;

namespace
{
/// in1 [1] -> pl1 -> pre1 -> trim1 -> out1 [1], mono, a mano (sin describeRack).
GraphDescription monoChain()
{
    GraphDescription desc;
    const ChannelId ch{1};
    desc.nodes = {{inNode(1), NodeKind::PhysicalInput, 0, {1}, 1, ch},
                  {plNode(1), NodeKind::Plugin, 1, {}, 1, ch},
                  {preNode(1), NodeKind::Sum, 0, {}, 1, ch},
                  {trimNode(1), NodeKind::ChannelTrim, 1, {}, 1, ch},
                  {outNode(1), NodeKind::PhysicalOutput, 0, {1}, 1, ch}};
    desc.connections = {{inNode(1), plNode(1), InputPort::Main},
                        {plNode(1), preNode(1), InputPort::Main},
                        {preNode(1), trimNode(1), InputPort::Main},
                        {trimNode(1), outNode(1), InputPort::Main}};
    return desc;
}

NodeDesc& node(GraphDescription& desc, NodeId id)
{
    for (auto& n : desc.nodes)
        if (n.id == id)
            return n;
    throw std::runtime_error("nodo inexistente");
}
} // namespace

TEST_CASE("T04 commit: rejects cycles and keeps the live graph", "[graph][compile][T04]")
{
    GraphRig rig;
    RackLayout rack{{linearChannel(1, {1}, {1, 2}, {}), busChannel(4, 2, {1, 2}, {})}};
    rack.channels[0].sends.push_back(sendToBus(2, 4));
    const CommitResult first = rig.commitRack(rack);
    REQUIRE(first.ok());
    const GraphDescription published = rig.committer.description();

    rack.channels[1].sends.push_back(sendToBus(9, 4)); // el bus se envía a sí mismo
    const CommitResult cycle = rig.commitRack(rack);
    CHECK(cycle.error == CommitError::Cycle);
    CHECK_FALSE(cycle.ok());
    CHECK(cycle.generation == 0);
    CHECK(cycle.warnings.empty());
    for (const char* name : {"ch4.in", "ch4.pre", "ch4.trim", "nd9"})
        CHECK(cycle.detail.find(name) != std::string::npos);
    CHECK(cycle.detail.find("ch4.out") == std::string::npos); // cuelga del ciclo pero no forma parte de él
    CHECK(cycle.detail.find("ch1") == std::string::npos);
    CHECK(rig.committer.generation() == first.generation);
    CHECK(rig.committer.description() == published);
    CHECK(rig.committer.latencyReport().generation == first.generation);

    // A <-> B entre dos buses: los 8 nodos de los dos lazos.
    RackLayout pair{{busChannel(4, 2, {1, 2}, {}), busChannel(5, 2, {1, 2}, {})}};
    pair.channels[0].sends.push_back(sendToBus(1, 5));
    pair.channels[1].sends.push_back(sendToBus(2, 4));
    const CommitResult ab = rig.commitRack(pair);
    CHECK(ab.error == CommitError::Cycle);
    for (const char* name : {"ch4.in", "ch4.pre", "ch4.trim", "nd1", "ch5.in", "ch5.pre", "ch5.trim", "nd2"})
        CHECK(ab.detail.find(name) != std::string::npos);
    CHECK(rig.committer.generation() == first.generation);
}

TEST_CASE("T05 commit: validation errors", "[graph][compile][T05]")
{
    GraphRig rig(64, 8, 8);
    rig.addPlugin(1, 1);
    FakePlugin::Config withKey;
    withKey.sidechainChannels = 1;
    rig.addPlugin(2, 1, withKey);
    const CommitResult base = rig.commit(monoChain());
    REQUIRE(base.ok());
    REQUIRE(base.warnings.empty());
    const std::uint64_t generation = base.generation;

    auto expectError = [&](GraphDescription desc, CommitError error)
    {
        const CommitResult result = rig.commit(desc);
        CHECK(result.error == error);
        CHECK_FALSE(result.detail.empty());
        CHECK(result.warnings.empty());
        CHECK(rig.committer.generation() == generation);
        CHECK(rig.committer.description() == monoChain());
    };

    SECTION("InvalidConnection")
    {
        auto missing = monoChain();
        missing.connections.push_back({plNode(1), ndNode(99), InputPort::Main});
        expectError(missing, CommitError::InvalidConnection);

        auto keyWithoutBus = monoChain();
        keyWithoutBus.connections.push_back({inNode(1), plNode(1), InputPort::Sidechain});
        expectError(keyWithoutBus, CommitError::InvalidConnection);

        auto repeated = monoChain();
        repeated.connections.push_back({inNode(1), plNode(1), InputPort::Main});
        expectError(repeated, CommitError::InvalidConnection);

        auto fromOutput = monoChain();
        fromOutput.connections.push_back({outNode(1), preNode(1), InputPort::Main});
        expectError(fromOutput, CommitError::InvalidConnection);

        auto toInput = monoChain();
        toInput.connections.push_back({preNode(1), inNode(1), InputPort::Main});
        expectError(toInput, CommitError::InvalidConnection);

        auto keyToSum = monoChain();
        keyToSum.connections.push_back({inNode(1), preNode(1), InputPort::Sidechain});
        expectError(keyToSum, CommitError::InvalidConnection);
    }
    SECTION("InvalidNode")
    {
        auto duplicated = monoChain();
        duplicated.nodes.push_back({preNode(1), NodeKind::Sum, 0, {}, 1, ChannelId{1}});
        expectError(duplicated, CommitError::InvalidNode);

        auto spaceZero = monoChain();
        spaceZero.nodes.push_back({NodeId{5}, NodeKind::Sum, 0, {}, 1, ChannelId{1}});
        expectError(spaceZero, CommitError::InvalidNode);

        auto tooWide = monoChain();
        node(tooWide, preNode(1)).numChannels = 3;
        expectError(tooWide, CommitError::InvalidNode);

        auto trimWithoutChannel = monoChain();
        node(trimWithoutChannel, trimNode(1)).owner = 0;
        expectError(trimWithoutChannel, CommitError::InvalidNode);
    }
    SECTION("plugin errors")
    {
        auto unknown = monoChain();
        node(unknown, plNode(1)).owner = 77;
        expectError(unknown, CommitError::UnknownPlugin);

        auto reused = monoChain();
        reused.nodes.push_back({ndNode(50), NodeKind::Plugin, 1, {}, 1, ChannelId{1}});
        reused.connections.push_back({inNode(1), ndNode(50), InputPort::Main});
        expectError(reused, CommitError::PluginReused);

        auto mismatch = monoChain();
        node(mismatch, plNode(1)).numChannels = 2;
        expectError(mismatch, CommitError::LayoutMismatch);
    }
    SECTION("physical channels")
    {
        auto zero = monoChain();
        node(zero, outNode(1)).physicalChannels = {0};
        expectError(zero, CommitError::InvalidChannel);

        auto missing = monoChain();
        node(missing, outNode(1)).physicalChannels = {9};
        const CommitResult published = rig.commit(missing);
        CHECK(published.ok());
        CHECK(published.generation == generation + 1);
        CHECK(hasWarning(published, GraphWarningKind::MissingPhysicalChannel, outNode(1), 9));
    }
    SECTION("a declared sidechain accepts a key")
    {
        auto keyed = monoChain();
        keyed.nodes.push_back({plNode(2), NodeKind::Plugin, 2, {}, 1, ChannelId{1}});
        keyed.connections.push_back({plNode(2), preNode(1), InputPort::Main});
        keyed.connections.push_back({inNode(1), plNode(2), InputPort::Sidechain});
        const CommitResult result = rig.commit(keyed);
        CHECK(result.ok());
        CHECK(hasWarning(result, GraphWarningKind::SilentInput, plNode(2)));
    }
}

TEST_CASE("T20 orphans: unreachable nodes are not processed", "[graph][compile][T20]")
{
    GraphRig rig(64, 2, 2);
    rig.addPlugin(1, 1);
    rig.addPlugin(2, 1);
    ChannelStrip strip = linearChannel(1, {1}, {1}, {1, 2});
    strip.routing = {{inNode(1), plNode(1), InputPort::Main},
                     {plNode(1), preNode(1), InputPort::Main},
                     {inNode(1), plNode(2), InputPort::Main}}; // pl2 no llega a ninguna salida
    const CommitResult orphan = rig.commitRack({{strip}});
    REQUIRE(orphan.ok());
    CHECK(hasWarning(orphan, GraphWarningKind::OrphanNode, plNode(2)));
    CHECK_FALSE(hasWarning(orphan, GraphWarningKind::OrphanNode, plNode(1)));
    rig.render(4, impulseAt({1}));
    CHECK(rig.plugin(1).processCount() == 4);
    CHECK(rig.plugin(2).processCount() == 0);
    for (const auto& n : rig.committer.latencyReport().nodes)
        CHECK(n.node != plNode(2)); // el informe no lista huérfanos

    const ChannelStrip orphanStrip = strip;
    strip.routing.push_back({plNode(2), preNode(1), InputPort::Main});
    const CommitResult connected = rig.commitRack({{strip}});
    REQUIRE(connected.ok());
    CHECK(connected.warnings.empty());
    rig.render(4, {});
    CHECK(rig.plugin(2).processCount() == 3); // el bloque k aún es del grafo viejo: adopción en dos bloques (T16)

    // Al conectarlo, sus conexiones son nuevas para la transición (fundido de entrada; el fundido en sí es de
    // WS-011 b) y la rama de pl1 conserva su identidad, así que sigue bit a bit.
    const GraphDescription before = describeRack({{orphanStrip}});
    const GraphDescription after = describeRack({{strip}});
    const auto table = rig.slots();
    graph_detail::DelayLinePool pool;
    graph_detail::CompileRequest request;
    request.plugins = table;
    request.maxBlockSize = 64;
    request.description = &before;
    const auto g1 = graph_detail::compileGraph(request, pool);
    request.description = &after;
    const auto g2 = graph_detail::compileGraph(request, pool);
    REQUIRE(g1.graph != nullptr);
    REQUIRE(g2.graph != nullptr);
    const TransitionSets t = transitionSets(*g1.graph, before, *g2.graph, after);
    CHECK(t.fadeIn.count("ch1.in->pl2") == 1);
    CHECK(t.fadeIn.count("pl2->ch1.pre") == 1);
    CHECK(t.kept.count("ch1.in->pl1") == 1);
    CHECK(t.kept.count("pl1->ch1.pre") == 1);
    CHECK(t.fadeOut.count("ch1.in->pl1") == 0);
}

TEST_CASE("T21 inputs: plugin without main input processes silence", "[graph][compile][T21]")
{
    GraphRig rig(64, 2, 2);
    FakePlugin::Config generator;
    generator.generator = true;
    rig.addPlugin(1, 1, generator);
    ChannelStrip strip = linearChannel(1, {1}, {1}, {1});
    strip.routing = {{plNode(1), preNode(1), InputPort::Main}};
    const CommitResult result = rig.commitRack({{strip}});
    REQUIRE(result.ok());
    CHECK(hasWarning(result, GraphWarningKind::SilentInput, plNode(1)));
    CHECK(hasWarning(result, GraphWarningKind::OrphanNode, inNode(1)));
    // La entrada recibe silencio aunque el dispositivo traiga señal; el generador suena en la salida.
    const Capture out = rig.render(3, [](int, std::int64_t) { return 0.25f; });
    REQUIRE(out[0].size() == 3 * 64);
    for (float sample : out[0])
        CHECK(sample == 1.0f);
    CHECK(rig.plugin(1).mainHits().empty()); // nunca vio la entrada de 0,25
}

TEST_CASE("T30 compile: plan is deterministic", "[graph][compile][T30]")
{
    GraphRig rig(64, 128, 144);
    const RackLayout rack = buildScenario(rig, true, true);
    const GraphDescription desc = describeRack(rack);
    CHECK(describeRack(rack) == desc);
    const auto table = rig.slots();

    auto compileOnce = [&](graph_detail::DelayLinePool& pool)
    {
        graph_detail::CompileRequest request;
        request.description = &desc;
        request.plugins = table;
        request.maxBlockSize = 64;
        request.numPhysicalInputs = 128;
        request.numPhysicalOutputs = 144;
        return graph_detail::compileGraph(request, pool);
    };
    graph_detail::DelayLinePool poolA;
    graph_detail::DelayLinePool poolB;
    const auto a = compileOnce(poolA);
    const auto b = compileOnce(poolB);
    const auto c = compileOnce(poolA); // mismas líneas reutilizadas: los punteros no entran en la huella
    REQUIRE(a.error == CommitError::None);
    REQUIRE(a.graph != nullptr);
    REQUIRE(b.graph != nullptr);
    REQUIRE(c.graph != nullptr);
    CHECK(a.graph->planHash == b.graph->planHash);
    CHECK(a.graph->planHash == c.graph->planHash);
    REQUIRE(a.graph->steps.size() == b.graph->steps.size());
    for (std::size_t s = 0; s < a.graph->steps.size(); ++s)
        CHECK(a.graph->steps[s].id == b.graph->steps[s].id);
    REQUIRE(a.graph->identities.size() == b.graph->identities.size());
    for (std::size_t e = 0; e < a.graph->identities.size(); ++e)
    {
        CHECK(a.graph->identities[e].id == b.graph->identities[e].id);
        CHECK(a.graph->identities[e].edge == b.graph->identities[e].edge);
    }
    CHECK(a.report.delays.size() == b.report.delays.size());
    CHECK(poolA.lineCount() == poolB.lineCount());

    // Una descripción distinta da otra huella.
    GraphDescription other = desc;
    std::swap(other.connections[0], other.connections[1]);
    graph_detail::CompileRequest request;
    request.description = &other;
    request.plugins = table;
    request.maxBlockSize = 64;
    graph_detail::DelayLinePool poolC;
    const auto d = graph_detail::compileGraph(request, poolC);
    REQUIRE(d.error == CommitError::None);
    CHECK(d.graph->planHash != a.graph->planHash);
}

TEST_CASE("compile: buffers by lifetime and in place borrowing", "[graph][compile]")
{
    GraphRig rig(64, 2, 4);
    for (std::uint32_t id = 1; id <= 8; ++id)
        rig.addPlugin(id, 2);
    rig.addPlugin(9, 2);
    RackLayout rack{{linearChannel(1, {1, 2}, {1, 2}, {1, 2, 3, 4, 5, 6, 7, 8})}};
    REQUIRE(rig.commitRack(rack).ok());
    rig.render(1, {});
    // Una cadena lineal no copia: un solo buffer y todas las conexiones por préstamo.
    {
        GraphFrame frame = rig.committer.exchange().acquire();
        REQUIRE(frame.live != nullptr);
        CHECK(frame.live->numBuffers == 1);
        for (const auto& edge : frame.live->edges)
            CHECK(edge.mode == EdgeMode::Borrow);
    }

    // Con un envío post-fader, el trim tiene dos lectores: salida y envío copian; el bus suma en su propio buffer.
    rack.channels[0].sends.push_back(sendToBus(1, 2));
    rack.channels.push_back(busChannel(2, 2, {3, 4}, {9}));
    REQUIRE(rig.commitRack(rack).ok());
    rig.render(2, {});
    GraphFrame frame = rig.committer.exchange().acquire();
    REQUIRE(frame.live != nullptr);
    const CompiledGraph& g = *frame.live;
    int borrowed = 0;
    int copies = 0;
    for (const auto& edge : g.edges)
    {
        borrowed += edge.mode == EdgeMode::Borrow ? 1 : 0;
        copies += edge.mode == EdgeMode::First ? 1 : 0;
        if (edge.mode == EdgeMode::Borrow)
            CHECK(edge.srcBuffer == edge.dstBuffer);
        else
            CHECK(edge.srcBuffer != edge.dstBuffer);
    }
    CHECK(copies == 2); // trim -> out y trim -> nd1
    CHECK(borrowed == static_cast<int>(g.edges.size()) - 2);
    CHECK(g.numBuffers <= 3);
}
