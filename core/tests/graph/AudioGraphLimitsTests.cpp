// WS-011 (c): proyección y límites de edición con audio (ADR-0006 anexo G y anexo H, T27 y T28), saneado de NaN/Inf a
// la salida de cada nodo Plugin y la regla de no detectar silencio por la cola declarada (anexo I punto 5). Fakes y
// DeviceBlock sintéticos, sin dispositivo. El saneado con el plugin de tortura real está en AudioGraphTortureTests.cpp.

#include "GraphHost.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;

namespace
{
constexpr InputPort kMain = InputPort::Main;

bool allFinite(const std::vector<float>& samples)
{
    return std::all_of(samples.begin(), samples.end(), [](float s) { return std::isfinite(s); });
}

/// Impulsos unidad por canal físico (desde 1) en muestras absolutas.
InputFn impulses(std::map<int, std::int64_t> at)
{
    return [at](int channel, std::int64_t sample)
    {
        const auto it = at.find(channel);
        return (it != at.end() && it->second == sample) ? 1.0f : 0.0f;
    };
}

/// ¿Es `p` (posición en el bloque de 64) una de las muestras que envenena el fake con nonFinite?
bool poisoned(std::size_t sample, int block)
{
    const auto p = static_cast<int>(sample % static_cast<std::size_t>(block));
    return p == 0 || p == block / 2 || p == block - 1;
}
} // namespace

TEST_CASE("T27 limits: inactive channels drop their sends and keys", "[graph][audio][T27]")
{
    // ch1 y ch2 envían post-fader al bus mono ch4; pl2 (ch2) es un compresor con key mono. ch5, por encima del límite
    // de canales, envía también al bus y a la key de pl2. Con ch5 inactivo: commit sin error, el bus suena con ch1 y
    // ch2, la key de pl2 queda en silencio y pl9 (el plugin de ch5) no se procesa. La referencia con ch5 activo
    // demuestra que el envío y la key de ch5 sí sonarían.
    const auto layout = [](bool ch5Active)
    {
        ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1});
        ch1.sends = {sendToBus(1, 4)};
        ChannelStrip ch2 = linearChannel(2, {2}, {2}, {2});
        ch2.sends = {sendToBus(2, 4)};
        ChannelStrip ch5 = linearChannel(5, {5}, {3}, {9});
        ch5.sends = {sendToBus(5, 4), sendToKey(6, 2)};
        ch5.active = ch5Active;
        return RackLayout{{ch1, ch2, busChannel(4, 1, {4}, {4}), ch5}};
    };
    for (const bool ch5Active : {false, true})
    {
        INFO("ch5 activo: " << ch5Active);
        GraphHost host(64, 5, 4);
        host.addPlugin(1, 1, lat(0));
        FakePlugin::Config compressor = lat(0);
        compressor.sidechainChannels = 1;
        FakePlugin& pl2 = host.addPlugin(2, 1, compressor);
        host.addPlugin(4, 1, lat(0));
        FakePlugin& pl9 = host.addPlugin(9, 1, lat(0));
        const CommitResult result = host.commitRack(layout(ch5Active));
        REQUIRE(result.ok());
        CHECK(result.error == CommitError::None);
        host.start();
        host.render(4, {}); // el fundido de entrada del arranque ya acabó
        const std::int64_t base = host.position();
        const std::int64_t a1 = base + 10;
        const std::int64_t a2 = base + 75;
        const std::int64_t a5 = base + 140;
        host.render(6, impulses({{1, a1}, {2, a2}, {5, a5}}));

        std::map<std::int64_t, float> expectedBus{{a1, 1.0f}, {a2, 1.0f}};
        if (ch5Active)
            expectedBus[a5] = 1.0f;
        CHECK(nonZeroFrom(host.out(4), 0) == expectedBus); // ch4 suena con el resto
        CHECK(nonZeroFrom(host.out(1), 0) == std::map<std::int64_t, float>{{a1, 1.0f}});
        CHECK(nonZeroFrom(host.out(2), 0) == std::map<std::int64_t, float>{{a2, 1.0f}});
        if (ch5Active)
        {
            REQUIRE(pl2.sidechainHits().size() == 1);
            CHECK(pl2.sidechainHits()[0].sample == a5);
            CHECK(pl9.processCount() > 0);
            CHECK(nonZeroFrom(host.out(3), 0) == std::map<std::int64_t, float>{{a5, 1.0f}});
        }
        else
        {
            CHECK(pl2.sidechainHits().empty()); // la key queda en silencio
            CHECK(pl2.sidechainPeak() == 0.0f);
            CHECK(pl2.layoutErrors() == 0); // el bus de key sigue preparado: no re-prepara (ADR-0006 §3)
            CHECK(pl9.processCount() == 0);
            CHECK(nonZeroFrom(host.out(3), 0).empty());
            for (const NodeDesc& node : host.graph.description().nodes)
                CHECK(node.channel != ChannelId{5});
        }
    }
}

TEST_CASE("T28 limits: inactive plugin in a free channel becomes a pass-through", "[graph][audio][T28]")
{
    // ch1 libre: in -> pl1 (latencia 64) -> nd1 e in -> pl2 -> nd1 -> pre. pl2 está en `routing` pero no en `chain`
    // (inactivo por el límite de plugins de Free, aunque esté adoptado con latencia 128): se describe como Sum de paso
    // con su NodeId, no se procesa y su rama suena en seco con latencia 0, alineada a 64 por el PDC.
    const auto layout = [](std::vector<std::uint32_t> chain, std::uint32_t second)
    {
        ChannelStrip ch1 = linearChannel(1, {1}, {1}, std::move(chain));
        ch1.nodes = {{ndNode(1), NodeKind::Sum, 0, {}, 1, ChannelId{1}}};
        ch1.routing = {{inNode(1), plNode(1), kMain},
                       {plNode(1), ndNode(1), kMain},
                       {inNode(1), plNode(second), kMain},
                       {plNode(second), ndNode(1), kMain},
                       {ndNode(1), preNode(1), kMain}};
        return RackLayout{{ch1}};
    };
    SECTION("adopted but inactive")
    {
        GraphHost host(64, 1, 1);
        host.addPlugin(1, 1, lat(64));
        FakePlugin& pl2 = host.addPlugin(2, 1, lat(128));
        const CommitResult result = host.commitRack(layout({1}, 2));
        REQUIRE(result.ok());
        host.start();
        const NodeDesc* pass = nullptr;
        for (const NodeDesc& node : host.graph.description().nodes)
            if (node.id == plNode(2))
                pass = &node;
        REQUIRE(pass != nullptr);
        CHECK(pass->kind == NodeKind::Sum);
        CHECK(nodeLatency(host.graph.latencyReport(), plNode(2)) == std::pair{0, 0});
        CHECK(delayMap(host.graph.latencyReport()) == std::map<std::string, int>{{"pl2->nd1", 64}});

        host.render(4, {});
        const std::int64_t at = host.position() + 9;
        const auto from = static_cast<std::size_t>(host.position());
        host.render(6, impulseAtSample(at));
        CHECK(nonZeroFrom(host.out(1), from) == std::map<std::int64_t, float>{{at + 64, 2.0f}});
        CHECK(pl2.processCount() == 0);

        // Al activarlo (entra en `chain`) vuelve a ser un Plugin con su latencia: la rama de pl1 se alinea a 128.
        REQUIRE(host.commitRack(layout({1, 2}, 2)).ok());
        host.render(6, {});
        const std::int64_t later = host.position() + 3;
        const auto laterFrom = static_cast<std::size_t>(host.position());
        host.render(8, impulseAtSample(later));
        CHECK(nonZeroFrom(host.out(1), laterFrom) == std::map<std::int64_t, float>{{later + 128, 2.0f}});
        CHECK(pl2.processCount() > 0);
        CHECK(delayMap(host.graph.latencyReport()) == std::map<std::string, int>{{"pl1->nd1", 64}});
    }
    SECTION("missing plugin (not adopted)")
    {
        GraphHost host(64, 1, 1);
        host.addPlugin(1, 1, lat(64));
        const CommitResult result = host.commitRack(layout({1}, 3)); // pl3 no existe: Sum de paso, sin UnknownPlugin
        REQUIRE(result.ok());
        host.start();
        host.render(4, {});
        const std::int64_t at = host.position() + 30;
        const auto from = static_cast<std::size_t>(host.position());
        host.render(6, impulseAtSample(at));
        CHECK(nonZeroFrom(host.out(1), from) == std::map<std::int64_t, float>{{at + 64, 2.0f}});
    }
}

TEST_CASE("sanitize: NaN and Inf at a plugin output become 0 and are counted", "[graph][audio][sanitize]")
{
    // pl1 deja un -Inf, un NaN y un +Inf en cada bloque (muestras 0, 32 y 63). La salida del canal y la del bus al que
    // envía quedan finitas, con 0 en esas muestras y el resto bit a bit; el motor ve un suceso por bloque.
    constexpr int kN = 64;
    GraphHost host(kN, 1, 2);
    FakePlugin::Config bad = lat(0);
    bad.nonFinite = true;
    host.addPlugin(1, 1, bad);
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1});
    ch1.sends = {sendToBus(1, 2)};
    REQUIRE(host.commitRack({{ch1, busChannel(2, 1, {2}, {})}}).ok());
    host.start();
    const InputFn x = sine(1000.0, 0.5f);
    host.render(14, x);

    const auto& out = host.out(1);
    const auto& bus = host.out(2);
    const auto& in = host.in(1);
    CHECK(allFinite(out));
    CHECK(allFinite(bus));
    bool exact = true;
    for (std::size_t t = kN; t < out.size(); ++t) // tras el fundido de entrada del arranque
    {
        const float expected = poisoned(t, kN) ? 0.0f : in[t];
        exact = exact && out[t] == expected && bus[t] == expected;
    }
    CHECK(exact);
    RenderDiagnostics diagnostics = host.graph.renderDiagnostics();
    CHECK(diagnostics.nonFiniteOutputs == 14);
    REQUIRE(diagnostics.plugins.size() == 1);
    CHECK(diagnostics.plugins[0].plugin == PluginId{1});
    CHECK(diagnostics.plugins[0].blocks == 14);
    CHECK(host.graph.nonFiniteOutputs() == 14);
    std::vector<MeterReading> readings(host.graph.meters().meterCount());
    host.graph.meters().readMeters(readings);
    for (const MeterReading& r : readings)
    {
        CHECK(std::isfinite(r.peak));
        CHECK(std::isfinite(r.rms));
    }

    SECTION("bypass: the dry signal is exact and the processed output is still sanitized")
    {
        host.graph.setPluginControl({PluginId{1}, true});
        const auto from = out.size();
        host.render(16, x); // la rampa de bypass dura rampSamples() = 480 muestras
        CHECK(allFinite(host.out(1)));
        bool dryExact = true;
        for (std::size_t t = from + static_cast<std::size_t>(rampSamples()); t < host.out(1).size(); ++t)
            dryExact = dryExact && host.out(1)[t] == host.in(1)[t];
        CHECK(dryExact);
        CHECK(host.graph.renderDiagnostics().nonFiniteOutputs == 30); // process() sigue y se sanea antes de mezclar
    }
    SECTION("the per plugin count survives its control block")
    {
        // Sin pl1 en el layout su bloque de control se destruye; el recuento pasa a la instancia adoptada.
        REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {}), busChannel(2, 1, {2}, {})}}).ok());
        host.render(6, x);
        CHECK(host.graph.controlBlockCount() < 4);
        diagnostics = host.graph.renderDiagnostics();
        REQUIRE(diagnostics.plugins.size() == 1);
        CHECK(diagnostics.plugins[0].blocks == 15); // los 14 y el bloque k de la transición
        CHECK(diagnostics.nonFiniteOutputs == 15);
        REQUIRE(host.commitRack({{ch1, busChannel(2, 1, {2}, {})}}).ok());
        host.render(4, x); // el bloque k aún es el grafo sin pl1: cuentan los 3 siguientes
        diagnostics = host.graph.renderDiagnostics();
        REQUIRE(diagnostics.plugins.size() == 1);
        CHECK(diagnostics.plugins[0].blocks == 15 + 3);
        CHECK(diagnostics.nonFiniteOutputs == 15 + 3);
    }
}

TEST_CASE("sanitize: the plan executor also cleans plugin outputs without AudioGraph", "[graph][plan][sanitize]")
{
    GraphRig rig(64, 1, 1);
    FakePlugin::Config bad;
    bad.nonFinite = true;
    rig.addPlugin(1, 1, bad);
    REQUIRE(rig.commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    const Capture out = rig.render(3, [](int, std::int64_t) { return 0.25f; });
    CHECK(allFinite(out[0]));
    for (std::size_t t = 0; t < out[0].size(); ++t)
        CHECK(out[0][t] == (poisoned(t, 64) ? 0.0f : 0.25f));
}

TEST_CASE("sanitize: replaceNonFinite matches a scalar reference", "[graph][sanitize]")
{
    std::vector<float> samples;
    for (int i = 0; i < 203; ++i)
        samples.push_back(0.001f * static_cast<float>(i) - 0.1f);
    const std::vector<int> nan{3, 64, 200};
    const std::vector<int> inf{0, 7, 8, 9, 10, 202};
    for (int i : nan)
        samples[static_cast<std::size_t>(i)] = std::numeric_limits<float>::quiet_NaN();
    for (int i : inf)
        samples[static_cast<std::size_t>(i)] = (i % 2 == 0 ? 1.0f : -1.0f) * std::numeric_limits<float>::infinity();
    samples[50] = std::numeric_limits<float>::max(); // finito: no se toca
    samples[51] = std::numeric_limits<float>::denorm_min();
    std::vector<float> expected = samples;
    for (float& s : expected)
        if (!std::isfinite(s))
            s = 0.0f;
    CHECK(graph_detail::replaceNonFinite(samples.data(), static_cast<int>(samples.size())) == 9);
    CHECK(samples == expected);
    CHECK(graph_detail::replaceNonFinite(samples.data(), static_cast<int>(samples.size())) == 0);
}

TEST_CASE("plugins: process runs every block with silent input (no tail based silence detection)",
          "[graph][audio][tail]")
{
    // Anexo I punto 5: el grafo no usa la cola declarada (nueve plugins de WS-014 la declaran infinita) ni detecta
    // silencio. Un plugin en el plan recibe process() en cada bloque, con la entrada en silencio y en bypass.
    GraphHost host(64, 1, 1);
    FakePlugin& pl = host.addPlugin(1, 1, lat(32));
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    host.start();
    host.render(500, {});
    CHECK(pl.processCount() == 500);
    host.graph.setPluginControl({PluginId{1}, true});
    host.render(500, {});
    CHECK(pl.processCount() == 1000);
    CHECK(nonZeroFrom(host.out(1), 0).empty());
}
