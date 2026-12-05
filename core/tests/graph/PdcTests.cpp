// WS-011 (a): PDC por puntos de unión y alineación de salidas (ADR-0006 §4, anexos C y D). Tests T06-T10 del anexo H.
// Los valores esperados son los del modelo de WS-021 (ejemplos 1, 2 y 4 y la parte estática del
// cambio en caliente). Las comprobaciones con audio usan fakes de retardo puro y unidad de ganancia.

#include "GraphTestUtils.h"
#include "graph/GraphCompiler.h"
#include "graph/Transition.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>

using namespace backlinedsp;
using namespace backlinedsp::test;

namespace
{
FakePlugin::Config latencyOf(int samples, int maxLatency = 0)
{
    FakePlugin::Config config;
    config.latency = samples;
    config.maxLatency = maxLatency;
    return config;
}

/// Anexo C: ch1 Voz con 3 ramas (seca, compresor 64, saturador 128 + EQ 64) unidas en nd1, de-esser 70 y envío a ch4;
/// ch2 Voz 2 con TDR Nova (184) y envío a ch4; ch3 Bajo a la salida 3; ch4 Bus FX estéreo con reverb (0).
RackLayout annexC(GraphRig& rig)
{
    rig.addPlugin(1, 1, latencyOf(0));         // puerta
    rig.addPlugin(2, 1, latencyOf(64));        // compresor con lookahead (rama B)
    rig.addPlugin(3, 1, latencyOf(128, 1074)); // saturador (rama C); en el anexo D pasa a 1074
    rig.addPlugin(4, 1, latencyOf(64));        // EQ (rama C)
    rig.addPlugin(5, 1, latencyOf(70));        // de-esser (T-De-Esser 2)
    rig.addPlugin(6, 1, latencyOf(184));       // TDR Nova
    rig.addPlugin(7, 2, latencyOf(0));         // reverb del bus
    rig.addPlugin(8, 1, latencyOf(0));         // plugin del bajo

    ChannelStrip ch1 = linearChannel(1, {1}, {1, 2}, {1, 2, 3, 4, 5});
    ch1.nodes = {{ndNode(1), NodeKind::Sum, 0, {}, 1, ChannelId{1}}};
    ch1.routing = {{inNode(1), plNode(1), InputPort::Main}, {plNode(1), ndNode(1), InputPort::Main},
                   {plNode(1), plNode(2), InputPort::Main}, {plNode(2), ndNode(1), InputPort::Main},
                   {plNode(1), plNode(3), InputPort::Main}, {plNode(3), plNode(4), InputPort::Main},
                   {plNode(4), ndNode(1), InputPort::Main}, {ndNode(1), plNode(5), InputPort::Main},
                   {plNode(5), preNode(1), InputPort::Main}};
    ch1.sends = {sendToBus(2, 4)};
    ChannelStrip ch2 = linearChannel(2, {2}, {1, 2}, {6});
    ch2.sends = {sendToBus(3, 4)};
    return {{ch1, ch2, linearChannel(3, {3}, {3}, {8}), busChannel(4, 2, {1, 2}, {7})}};
}

/// Conexiones con algún bit de fundido tras markTransition(): nombre -> bits (kFadeWrite | kFadeRead).
std::map<std::string, int> fadeBits(const CompiledGraph& graph, const GraphDescription& desc)
{
    std::map<std::string, int> result;
    for (std::size_t e = 0; e < graph.edges.size(); ++e)
        if (graph.edgeFade[e] != 0)
            result[connectionName(desc.connections[graph.edges[e].connection])] = graph.edgeFade[e];
    return result;
}

int countWarnings(const CommitResult& result, GraphWarningKind kind)
{
    return static_cast<int>(std::count_if(result.warnings.begin(), result.warnings.end(),
                                          [kind](const GraphWarning& w) { return w.kind == kind; }));
}
} // namespace

TEST_CASE("T06 pdc: two branches 64 and 0 align at the sum", "[graph][pdc][T06]")
{
    GraphRig rig(64, 2, 2);
    rig.addPlugin(1, 1, latencyOf(64));
    ChannelStrip strip = linearChannel(1, {1}, {1}, {1});
    strip.routing = {{inNode(1), plNode(1), InputPort::Main},
                     {plNode(1), preNode(1), InputPort::Main},
                     {inNode(1), preNode(1), InputPort::Main}};
    const CommitResult result = rig.commitRack({{strip}});
    REQUIRE(result.ok());
    CHECK(result.warnings.empty());
    const LatencyReport& report = rig.committer.latencyReport();
    CHECK(delayMap(report) == std::map<std::string, int>{{"ch1.in->ch1.pre", 64}});
    REQUIRE(report.delays.size() == 1);
    CHECK(report.delays[0].connection == Connection{inNode(1), preNode(1), InputPort::Main});
    CHECK(report.maxOutputSamples == 64);

    const Capture out = rig.render(3, impulseAt({1}));
    CHECK(nonZero(out[0]) == std::map<std::int64_t, float>{{64, 2.0f}});
}

TEST_CASE("T07 pdc: annex C example matches the ADR tables", "[graph][pdc][T07]")
{
    GraphRig rig(64, 4, 4);
    const RackLayout rack = annexC(rig);
    const CommitResult firstCommit = rig.commitRack(rack);
    REQUIRE(firstCommit.ok());
    CHECK(firstCommit.warnings.empty());

    SECTION("Free (PerGroup)")
    {
        // Tabla in/out del anexo C, fila a fila.
        const LatencyReport& r = rig.committer.latencyReport();
        CHECK(nodeLatency(r, plNode(1)) == std::pair{0, 0});
        CHECK(nodeLatency(r, plNode(2)) == std::pair{0, 64});
        CHECK(nodeLatency(r, plNode(3)) == std::pair{0, 128});
        CHECK(nodeLatency(r, plNode(4)) == std::pair{128, 192});
        CHECK(nodeLatency(r, ndNode(1)) == std::pair{192, 192});
        CHECK(nodeLatency(r, plNode(5)) == std::pair{192, 262});
        CHECK(nodeLatency(r, trimNode(1)) == std::pair{262, 262});
        CHECK(nodeLatency(r, ndNode(2)) == std::pair{262, 262});
        CHECK(nodeLatency(r, plNode(6)) == std::pair{0, 184});
        CHECK(nodeLatency(r, trimNode(2)) == std::pair{184, 184});
        CHECK(nodeLatency(r, ndNode(3)) == std::pair{184, 184});
        CHECK(nodeLatency(r, inNode(4)) == std::pair{262, 262});
        CHECK(nodeLatency(r, plNode(7)) == std::pair{262, 262});
        CHECK(nodeLatency(r, outNode(3)) == std::pair{0, 0});
        CHECK(delayMap(r) == std::map<std::string, int>{
                                 {"pl1->nd1", 192}, {"pl2->nd1", 128}, {"nd3->ch4.in", 78}, {"ch2.trim->ch2.out", 78}});
        CHECK(pathMap(r) == std::map<std::string, std::pair<int, int>>{
                                {"ch1", {262, 0}}, {"ch2", {262, 78}}, {"ch3", {0, 0}}, {"ch4", {262, 0}}});
        CHECK(r.maxOutputSamples == 262);
        CHECK(r.generation == firstCommit.generation);

        // Impulsos en las 3 entradas: cada unión recibe todo en la misma muestra. Salida 1-2 = ch1 (3 ramas) + ch2 +
        // ch4 (envíos de ch1 y ch2) = 3 + 1 + 4 en la muestra 262; la salida 3 (otro grupo) en la muestra 0.
        const Capture out = rig.render(10, impulseAt({1, 2, 3}));
        CHECK(nonZero(out[0]) == std::map<std::int64_t, float>{{262, 8.0f}});
        CHECK(nonZero(out[1]) == std::map<std::int64_t, float>{{262, 8.0f}});
        CHECK(nonZero(out[2]) == std::map<std::int64_t, float>{{0, 1.0f}});
    }
    SECTION("Pro Global")
    {
        const CommitResult global = rig.setOptions({OutputAlignment::Global, 0});
        REQUIRE(global.ok());
        CHECK(global.warnings.empty());
        CHECK(rig.committer.compileOptions().outputAlignment == OutputAlignment::Global);
        const LatencyReport& r = rig.committer.latencyReport();
        CHECK(delayMap(r) == std::map<std::string, int>{{"pl1->nd1", 192},
                                                        {"pl2->nd1", 128},
                                                        {"nd3->ch4.in", 78},
                                                        {"ch2.trim->ch2.out", 78},
                                                        {"ch3.trim->ch3.out", 262}});
        CHECK(pathMap(r) == std::map<std::string, std::pair<int, int>>{
                                {"ch1", {262, 0}}, {"ch2", {262, 78}}, {"ch3", {262, 262}}, {"ch4", {262, 0}}});
        const Capture out = rig.render(10, impulseAt({1, 2, 3}));
        CHECK(nonZero(out[0]) == std::map<std::int64_t, float>{{262, 8.0f}});
        CHECK(nonZero(out[2]) == std::map<std::int64_t, float>{{262, 1.0f}});
    }
    SECTION("Pro fixed 512 (PerGroup)")
    {
        const CommitResult fixed = rig.setOptions({OutputAlignment::PerGroup, 512});
        REQUIRE(fixed.ok());
        CHECK(fixed.warnings.empty());
        const LatencyReport& r = rig.committer.latencyReport();
        const auto delays = delayMap(r);
        CHECK(delays.at("ch1.trim->ch1.out") == 250);
        CHECK(delays.at("ch2.trim->ch2.out") == 328);
        CHECK(delays.at("ch3.trim->ch3.out") == 512);
        CHECK(delays.at("ch4.trim->ch4.out") == 250);
        CHECK(pathMap(r) == std::map<std::string, std::pair<int, int>>{
                                {"ch1", {512, 250}}, {"ch2", {512, 328}}, {"ch3", {512, 512}}, {"ch4", {512, 250}}});
        CHECK(r.maxOutputSamples == 512);
        const Capture out = rig.render(10, impulseAt({1, 2, 3}));
        CHECK(nonZero(out[0]) == std::map<std::int64_t, float>{{512, 8.0f}});
        CHECK(nonZero(out[2]) == std::map<std::int64_t, float>{{512, 1.0f}});
    }
    SECTION("annex D: pl3 goes from 128 to 1074 (static part of the hot change)")
    {
        // Identidades de G1 (pl3 = 128) para comparar con las de G2 (pl3 = 1074).
        const GraphDescription desc = describeRack(rack);
        auto table = rig.slots();
        graph_detail::DelayLinePool pool;
        graph_detail::CompileRequest request;
        request.description = &desc;
        request.plugins = table;
        request.maxBlockSize = 64;
        const auto before = graph_detail::compileGraph(request, pool);

        rig.plugin(3).setLatency(1074);
        const CommitResult hot = rig.commitRack(rack);
        REQUIRE(hot.ok());
        CHECK(hot.generation == firstCommit.generation + 1);
        const LatencyReport& r = rig.committer.latencyReport();
        CHECK(delayMap(r) ==
              std::map<std::string, int>{
                  {"pl1->nd1", 1138}, {"pl2->nd1", 1074}, {"nd3->ch4.in", 1024}, {"ch2.trim->ch2.out", 1024}});
        CHECK(pathMap(r) == std::map<std::string, std::pair<int, int>>{
                                {"ch1", {1208, 0}}, {"ch2", {1208, 1024}}, {"ch3", {0, 0}}, {"ch4", {1208, 0}}});
        const Capture out = rig.render(20, impulseAt({1, 2, 3}));
        CHECK(nonZero(out[0]) == std::map<std::int64_t, float>{{1208, 8.0f}});
        CHECK(nonZero(out[2]) == std::map<std::int64_t, float>{{0, 1.0f}});

        // Transición G1 -> G2 con la identidad local del anexo I: todas las conexiones conservan su identidad de
        // contenido (la latencia no entra en la del nodo) y sólo se funden las 4 cuyo retardo cambia. Sus líneas no
        // caben (256 -> 1202..1138 muestras), así que G2 usa líneas nuevas: G1 funde la lectura de las viejas y G2
        // funde escritura y lectura de las nuevas. El envío de ch2 lleva su retardo en la toma ch2.trim -> nd3 y la
        // salida de ch2 lee la misma línea de toma (anexo F, WS-011 c): esa línea crece y hereda el historial al acabar
        // el fundido de salida, así que las dos sólo funden su lectura. La rama C, ch3 y el resto siguen bit a bit (el
        // anexo D decía 16 + 16 con la identidad recursiva).
        const auto after = graph_detail::compileGraph(request, pool);
        REQUIRE(before.graph != nullptr);
        REQUIRE(after.graph != nullptr);
        std::set<std::uint64_t> oldIds;
        for (const auto& id : before.graph->identities)
            oldIds.insert(id.id);
        int fadeIn = 0;
        for (const auto& id : after.graph->identities)
            fadeIn += oldIds.count(id.id) == 0 ? 1 : 0;
        CHECK(fadeIn == 0); // ninguna conexión nueva ni con otro contenido
        graph_detail::markTransition(*before.graph, *after.graph);
        const int read = graph_detail::kFadeRead;
        const int both = graph_detail::kFadeWrite | graph_detail::kFadeRead;
        CHECK(fadeBits(*before.graph, desc) ==
              std::map<std::string, int>{
                  {"pl1->nd1", read}, {"pl2->nd1", read}, {"ch2.trim->nd3", read}, {"ch2.trim->ch2.out", read}});
        CHECK(fadeBits(*after.graph, desc) ==
              std::map<std::string, int>{
                  {"pl1->nd1", both}, {"pl2->nd1", both}, {"ch2.trim->nd3", read}, {"ch2.trim->ch2.out", read}});
        std::size_t copies = 0;
        for (std::size_t s = 0; s < after.graph->steps.size(); ++s)
            if (after.graph->tapCopyFrom[s] != nullptr)
            {
                ++copies;
                CHECK(after.graph->steps[s].id == trimNode(2));
                CHECK(after.graph->tapCopyFrom[s] == before.graph->steps[after.graph->stepPeer[s]].tapLine);
            }
        CHECK(copies == 1);

        // Pro fija 512 tras el cambio: aviso con la latencia real del grupo 1-2 y ch3 sigue en 512.
        const CommitResult fixed = rig.setOptions({OutputAlignment::PerGroup, 512});
        REQUIRE(fixed.ok());
        CHECK(countWarnings(fixed, GraphWarningKind::FixedLatencyExceeded) == 1);
        CHECK(hasWarning(fixed, GraphWarningKind::FixedLatencyExceeded, outNode(1), 1208));
        CHECK(pathMap(rig.committer.latencyReport()).at("ch3") == std::pair{512, 512});
        CHECK(pathMap(rig.committer.latencyReport()).at("ch1") == std::pair{1208, 0});
    }
}

TEST_CASE("T08 pdc: shared physical outputs form one alignment group", "[graph][pdc][T08]")
{
    GraphRig rig(64, 4, 4);
    rig.addPlugin(1, 1, latencyOf(184));
    rig.addPlugin(2, 1, latencyOf(0));
    rig.addPlugin(3, 1, latencyOf(0));
    RackLayout rack{
        {linearChannel(1, {1}, {1}, {1}), linearChannel(2, {2}, {1}, {2}), linearChannel(3, {3}, {3}, {3})}};
    REQUIRE(rig.commitRack(rack).ok());
    CHECK(delayMap(rig.committer.latencyReport()) == std::map<std::string, int>{{"ch2.trim->ch2.out", 184}});
    CHECK(pathMap(rig.committer.latencyReport()) ==
          std::map<std::string, std::pair<int, int>>{{"ch1", {184, 0}}, {"ch2", {184, 184}}, {"ch3", {0, 0}}});
    const Capture out = rig.render(4, impulseAt({1, 2, 3}));
    CHECK(nonZero(out[0]) == std::map<std::int64_t, float>{{184, 2.0f}});
    CHECK(nonZero(out[2]) == std::map<std::int64_t, float>{{0, 1.0f}});

    // [1,2] y [2,3] comparten el canal 2: un solo grupo (componente conexa) con ch2 en [1].
    rack.channels[0].outputs = {1, 2};
    rack.channels[2].outputs = {2, 3};
    REQUIRE(rig.commitRack(rack).ok());
    CHECK(delayMap(rig.committer.latencyReport()) ==
          std::map<std::string, int>{{"ch2.trim->ch2.out", 184}, {"ch3.trim->ch3.out", 184}});
}

TEST_CASE("T09 pdc: pro global and fixed latency", "[graph][pdc][T09]")
{
    GraphRig rig(64, 4, 4);
    rig.addPlugin(1, 1, latencyOf(184, 600));
    rig.addPlugin(2, 1, latencyOf(0));
    rig.addPlugin(3, 1, latencyOf(0));
    const RackLayout rack{
        {linearChannel(1, {1}, {1}, {1}), linearChannel(2, {2}, {1}, {2}), linearChannel(3, {3}, {3}, {3})}};
    REQUIRE(rig.commitRack(rack).ok());

    REQUIRE(rig.setOptions({OutputAlignment::Global, 0}).ok());
    CHECK(delayMap(rig.committer.latencyReport()) ==
          std::map<std::string, int>{{"ch2.trim->ch2.out", 184}, {"ch3.trim->ch3.out", 184}});
    CHECK(pathMap(rig.committer.latencyReport()).at("ch3") == std::pair{184, 184});

    REQUIRE(rig.setOptions({OutputAlignment::PerGroup, 512}).ok());
    CHECK(pathMap(rig.committer.latencyReport()) ==
          std::map<std::string, std::pair<int, int>>{{"ch1", {512, 328}}, {"ch2", {512, 512}}, {"ch3", {512, 512}}});
    const Capture out = rig.render(10, impulseAt({1, 2, 3}));
    CHECK(nonZero(out[0]) == std::map<std::int64_t, float>{{512, 2.0f}});
    CHECK(nonZero(out[2]) == std::map<std::int64_t, float>{{512, 1.0f}});

    // λ 184 -> 300: todas las salidas siguen en 512.
    rig.plugin(1).setLatency(300);
    const CommitResult at300 = rig.commitRack(rack);
    REQUIRE(at300.ok());
    CHECK(at300.warnings.empty());
    CHECK(pathMap(rig.committer.latencyReport()) ==
          std::map<std::string, std::pair<int, int>>{{"ch1", {512, 212}}, {"ch2", {512, 512}}, {"ch3", {512, 512}}});

    // λ 600 > 512: aviso con la latencia real y sólo ese grupo a 600.
    rig.plugin(1).setLatency(600);
    const CommitResult at600 = rig.commitRack(rack);
    REQUIRE(at600.ok());
    CHECK(countWarnings(at600, GraphWarningKind::FixedLatencyExceeded) == 1);
    CHECK(hasWarning(at600, GraphWarningKind::FixedLatencyExceeded, outNode(1), 600));
    CHECK(pathMap(rig.committer.latencyReport()) ==
          std::map<std::string, std::pair<int, int>>{{"ch1", {600, 0}}, {"ch2", {600, 600}}, {"ch3", {512, 512}}});
    CHECK(rig.committer.latencyReport().maxOutputSamples == 600);
}

TEST_CASE("T10 pdc: sidechain key is aligned with the main input", "[graph][pdc][T10]")
{
    FakePlugin::Config compressor;
    compressor.sidechainChannels = 2; // declara bus de sidechain estéreo (CA6)

    SECTION("key from a channel with latency 70")
    {
        GraphRig rig(64, 4, 4);
        rig.addPlugin(1, 1, latencyOf(70)); // de-esser de la voz
        rig.addPlugin(2, 2, compressor);    // compresor de la música con sidechain
        ChannelStrip voice = linearChannel(1, {1}, {}, {1});
        voice.sends = {sendToKey(1, 2)};
        const RackLayout rack{{voice, linearChannel(2, {3, 4}, {1, 2}, {2})}};
        const CommitResult result = rig.commitRack(rack);
        REQUIRE(result.ok());
        CHECK(result.warnings.empty());
        CHECK(delayMap(rig.committer.latencyReport()) == std::map<std::string, int>{{"ch2.in->pl2", 70}});

        rig.render(4, impulseAt({1, 3, 4}));
        const FakePlugin& fake = rig.plugin(2);
        CHECK(fake.lastSetup().sidechainChannels == 2);
        CHECK(fake.lastBlockChannels() == 4); // 2 lanes Main seguidas de 2 de Sidechain
        CHECK(fake.layoutErrors() == 0);
        REQUIRE(fake.mainHits().size() == 1);
        CHECK(fake.mainHits()[0].sample == 70);
        CHECK(fake.mainHits()[0].value == 1.0f);
        REQUIRE(fake.sidechainHits().size() == 1);
        CHECK(fake.sidechainHits()[0].sample == 70); // la key mono llega duplicada a las 2 lanes de Sidechain
        CHECK(fake.sidechainHits()[0].value == 1.0f);
    }
    SECTION("without key the sidechain lanes are silent")
    {
        GraphRig rig(64, 4, 4);
        rig.addPlugin(2, 2, compressor);
        REQUIRE(rig.commitRack({{linearChannel(2, {3, 4}, {1, 2}, {2})}}).ok());
        rig.render(4, [](int, std::int64_t sample) { return sample % 7 == 0 ? 1.0f : 0.0f; });
        const FakePlugin& fake = rig.plugin(2);
        CHECK(fake.lastBlockChannels() == 4);
        CHECK(fake.sidechainPeak() == 0.0f);
        CHECK(fake.sidechainHits().empty());
        CHECK_FALSE(fake.mainHits().empty());
    }
}

TEST_CASE("pdc: outputs without physical channels are not aligned", "[graph][pdc]")
{
    // ch2 sin salidas asignadas (sólo medidores y, en general, envíos): no entra en la alineación Global ni en la
    // latencia fija, así que no recibe línea de retardo, y su PathLatency se mide en la salida de su trim.
    GraphRig rig(64, 4, 4);
    rig.addPlugin(1, 1, latencyOf(184));
    rig.addPlugin(2, 1, latencyOf(32));
    const RackLayout rack{{linearChannel(1, {1}, {1}, {1}), linearChannel(2, {2}, {}, {2})}};
    REQUIRE(rig.commitRack(rack).ok());
    CHECK(rig.committer.latencyReport().delays.empty());
    CHECK(pathMap(rig.committer.latencyReport()) ==
          std::map<std::string, std::pair<int, int>>{{"ch1", {184, 0}}, {"ch2", {32, 0}}});

    const CommitResult global = rig.setOptions({OutputAlignment::Global, 0});
    REQUIRE(global.ok());
    CHECK(global.warnings.empty());
    CHECK(rig.committer.latencyReport().delays.empty());
    CHECK(pathMap(rig.committer.latencyReport()).at("ch2") == std::pair{32, 0});

    REQUIRE(rig.setOptions({OutputAlignment::PerGroup, 512}).ok());
    CHECK(delayMap(rig.committer.latencyReport()) == std::map<std::string, int>{{"ch1.trim->ch1.out", 328}});
    CHECK(pathMap(rig.committer.latencyReport()) ==
          std::map<std::string, std::pair<int, int>>{{"ch1", {512, 328}}, {"ch2", {32, 0}}});
    CHECK(rig.committer.latencyReport().maxOutputSamples == 512);

    // El canal sin salidas sigue en el plan: su plugin se procesa (medidores ChannelPost, WS-011 b).
    rig.render(2, impulseAt({1, 2}));
    CHECK(rig.plugin(2).processCount() == 2);
}
