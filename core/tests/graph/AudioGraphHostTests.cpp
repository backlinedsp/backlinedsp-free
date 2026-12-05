// WS-011 (b): AudioGraph como AudioRenderer (ADR-0006 anexos A, B y G): re-prepare, troceo de bloques, recursos con
// retiro por generación, envíos, la API pública con el ciclo de AudioEngine (CA7), la parte de audio de T20, recall,
// medidores y retiro de instancias. Tests T20 (audio), T23, T24, T29 y T31 del anexo H. Fakes y DeviceBlock
// sintéticos, sin dispositivo.

#include "GraphHost.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;

namespace
{
constexpr InputPort kMain = InputPort::Main;

float dcHalf(int, std::int64_t)
{
    return 0.5f;
}
} // namespace

TEST_CASE("T20 orphans: a reconnected plugin enters with a fade in (audio)", "[graph][audio][T20]")
{
    constexpr int kN = 64;
    GraphHost host(kN, 1, 1);
    host.addPlugin(1, 1, lat(0));
    FakePlugin& pl2 = host.addPlugin(2, 1, lat(0));
    ChannelStrip strip = linearChannel(1, {1}, {1}, {1, 2});
    strip.routing = {{inNode(1), plNode(1), kMain}, {plNode(1), preNode(1), kMain}, {inNode(1), plNode(2), kMain}};
    REQUIRE(host.commitRack({{strip}}).ok());
    host.start();
    host.render(4, dcHalf);
    CHECK(pl2.processCount() == 0);

    strip.routing.push_back({plNode(2), preNode(1), kMain});
    REQUIRE(host.commitRack({{strip}}).ok());
    const auto k = static_cast<std::size_t>(host.position());
    host.render(4, dcHalf);
    const auto& out = host.out(1);
    float error = 0.0f;
    for (int p = 0; p < kN; ++p)
    {
        const auto i = static_cast<std::size_t>(p);
        error = std::max(error, std::fabs(out[k + i] - 0.5f)); // bloque k: grafo viejo, la rama de pl1 sigue igual
        error = std::max(error, std::fabs(out[k + kN + i] - (0.5f + 0.5f * fadeInGain(p, kN)))); // pl2 entra
    }
    CHECK(error < 1e-6f);
    CHECK(out.back() == 1.0f);
    CHECK(pl2.processCount() == 3);
}

TEST_CASE("T23 prepare: buffer size change reprepares and recompiles", "[graph][audio][T23]")
{
    GraphHost host(64, 1, 1);
    FakePlugin& pl1 = host.addPlugin(1, 1, lat(32, 1.0f, 64));
    FakePlugin& spare = host.addPlugin(2, 1, lat(0)); // adoptada y fuera de la descripción: también se re-prepara
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    host.start();
    host.render(4, dcHalf);
    const int prepares = pl1.prepareCount();
    const int sparePrepares = spare.prepareCount();
    const int releases = pl1.releaseCount();
    const std::uint64_t generation = host.graph.committer().generation();

    pl1.setLatency(48); // la latencia puede cambiar en prepare() (SPIKE-juce-host, riesgo 5)
    host.start(256);
    CHECK(pl1.prepareCount() == prepares + 1);
    CHECK(spare.prepareCount() == sparePrepares + 1);
    CHECK(pl1.releaseCount() == releases + 1);
    CHECK(pl1.lastSetup().maxBlockSize == 256);
    CHECK(spare.lastSetup().maxBlockSize == 256);
    CHECK(pl1.lastSetup().numChannels == 1);
    CHECK(host.graph.committer().generation() == generation + 1);
    CHECK(host.graph.committer().target().maxBlockSize == 256);
    CHECK(nodeLatency(host.graph.latencyReport(), plNode(1)) == std::pair{0, 48}); // releída sin esperar

    // Primer bloque de 256 con fundido de entrada; la latencia nueva (48) y el anillo del plugin vacío tras prepare().
    const auto k = static_cast<std::size_t>(host.position());
    host.render(2, dcHalf);
    const auto& out = host.out(1);
    float error = 0.0f;
    for (std::size_t t = 0; t < 512; ++t)
    {
        const float expected =
            t < 48 ? 0.0f : 0.5f * std::min(1.0f, static_cast<float>(t - 48) / 256.0f); // entrada fundida p / 256
        error = std::max(error, std::fabs(out[k + t] - expected));
    }
    CHECK(error < 1e-6f);
    CHECK(out[k + 511] == 0.5f);
    CHECK(host.graph.oversizeBlocks() == 0);
}

TEST_CASE("prepare: delay and bypass lines are sized for the new block", "[graph][audio][T23]")
{
    // El primer commit llega antes de abrir el dispositivo y se compila con el bloque por defecto (512). Al preparar
    // con 64 (y luego con 256) las líneas se rehacen con la capacidad del bloque nuevo: retardo 64 + bloque, en
    // potencia de 2 (ADR-0006 anexo B: re-prepare con las líneas vacías).
    GraphHost host(64, 1, 1);
    host.addPlugin(1, 1, lat(64));
    REQUIRE(host.commitRack({{parallelChannel(1, 1, 1, {1}, 1, true)}}).ok());
    graph_detail::DelayLinePool& lines = host.graph.committer().delayLines();
    REQUIRE(lines.findConnection(inNode(1), ndNode(1), kMain) != nullptr);
    CHECK(lines.findConnection(inNode(1), ndNode(1), kMain)->capacity() == 1024); // 64 + 512
    host.start();
    CHECK(lines.findConnection(inNode(1), ndNode(1), kMain)->capacity() == 128); // 64 + 64
    CHECK(lines.lineCount() == 1);
    CHECK(lines.retiringCount() == 0); // la de 1024 ya se destruyó
    CHECK(host.graph.bypassLines().lineCount() == 1);
    CHECK(host.graph.bypassLines().memoryBytes() == 128 * sizeof(float));
    host.render(4, impulseAtSample(100));
    CHECK(nonZeroFrom(host.out(1), 0) == std::map<std::int64_t, float>{{164, 2.0f}});
    host.start(256);
    CHECK(lines.findConnection(inNode(1), ndNode(1), kMain)->capacity() == 512); // 64 + 256
    CHECK(lines.memoryBytes() == 512 * sizeof(float));
}

TEST_CASE("T24 render: oversize block is processed in chunks", "[graph][audio][T24]")
{
    // Un render de 2 x maxBlock da la misma salida que dos bloques seguidos, con un retardo de PDC que no es múltiplo
    // del bloque y una rampa de ganancia que cruza la frontera entre los trozos.
    const InputFn x = sine(997.0, 0.5f);
    GraphHost chunked(64, 1, 1);
    GraphHost regular(64, 1, 1);
    for (GraphHost* host : {&chunked, &regular})
    {
        host->addPlugin(1, 1, lat(70));
        REQUIRE(host->commitRack({{parallelChannel(1, 1, 1, {1}, 1, true)}}).ok());
        host->start();
        host->render(4, x);
        host->graph.setChannelControl({ChannelId{1}, -6.0f, false});
    }
    chunked.render(1, x, true, 128);
    regular.render(2, x);
    CHECK(chunked.graph.oversizeBlocks() == 1);
    CHECK(regular.graph.oversizeBlocks() == 0);
    CHECK(chunked.graph.renderDiagnostics().oversizeBlocks == 1); // visible para el motor (WS-011 c)
    CHECK(chunked.out(1) == regular.out(1));
    CHECK(chunked.plugin(1).processCount() == regular.plugin(1).processCount()); // un process() por trozo
}

TEST_CASE("T29 resources: delay lines survive recompiles and retire by generation", "[graph][audio][T29]")
{
    const InputFn x = sine(997.0, 0.5f);
    GraphHost reference(64, 2, 2);
    GraphHost changed(64, 2, 2);
    const ChannelStrip ch1 = parallelChannel(1, 1, 1, {1}, 1, true); // in -> nd1 lleva un retardo de 64
    for (GraphHost* host : {&reference, &changed})
    {
        host->addPlugin(1, 1, lat(64));
        host->addPlugin(2, 1, lat(0));
        REQUIRE(host->commitRack({{ch1}}).ok());
        host->start();
        host->render(6, x);
    }
    graph_detail::DelayLinePool& lines = changed.graph.committer().delayLines();
    graph_detail::DelayLine* line = lines.findConnection(inNode(1), ndNode(1), kMain);
    REQUIRE(line != nullptr);
    const std::uint64_t g1 = changed.graph.committer().generation();
    REQUIRE(changed.graph.committer().exchange().liveGeneration() == g1);

    // G2 añade un canal: misma clave y retardo -> mismo objeto y muestras continuas (bit a bit con la referencia).
    REQUIRE(changed.commitRack({{ch1, linearChannel(2, {2}, {2}, {2})}}).ok());
    CHECK(lines.findConnection(inNode(1), ndNode(1), kMain) == line);
    reference.render(6, x);
    changed.render(6, x);
    CHECK(changed.graph.committer().exchange().liveGeneration() == g1 + 1);
    CHECK(changed.out(1) == reference.out(1));

    // G3 quita pl1: la conexión in -> nd1 desaparece y su línea (y la de bypass de pl1) se retiran en G3.
    REQUIRE(changed.commitRack({{linearChannel(1, {1}, {1}, {}), linearChannel(2, {2}, {2}, {2})}}).ok());
    const std::uint64_t g3 = changed.graph.committer().generation();
    CHECK(g3 == g1 + 2);
    CHECK(lines.findConnection(inNode(1), ndNode(1), kMain) == nullptr);
    changed.graph.runMaintenance();
    CHECK(lines.owns(line));     // G2 sigue vivo
    changed.render(1, x, false); // bloque k: escenifica G3
    changed.graph.runMaintenance();
    CHECK(changed.graph.committer().exchange().liveGeneration() == g1 + 1);
    CHECK(lines.owns(line));
    changed.render(1, x, false); // bloque k+1: adopta G3 y empuja G2 a la cola de retirados
    CHECK(changed.graph.committer().exchange().liveGeneration() == g3);
    CHECK(lines.owns(line));        // la cola aún no se ha vaciado
    changed.graph.runMaintenance(); // lee la generación viva, vacía la cola y entonces destruye
    CHECK_FALSE(lines.owns(line));
    CHECK(lines.retiringCount() == 0);
    CHECK(changed.graph.committer().exchange().collectRetired() == 0);
    CHECK(changed.graph.bypassLines().lineCount() == 0);
    CHECK(changed.graph.bypassLines().retiringCount() == 0);
}

TEST_CASE("T31 sends: pre fader ignores trim, post fader follows it", "[graph][audio][T31]")
{
    GraphHost host(64, 1, 4);
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {});
    ch1.sends = {sendToBus(1, 3, true), sendToBus(2, 4, false)};
    REQUIRE(host.commitRack({{ch1, busChannel(3, 1, {3}, {}), busChannel(4, 1, {4}, {})}}).ok());
    host.start();
    host.render(4, dcHalf);
    const auto last = [&host](int channel) { return host.out(channel).back(); };
    CHECK(last(1) == 0.5f);
    CHECK(last(3) == 0.5f);
    CHECK(last(4) == 0.5f);

    const std::uint64_t generation = host.graph.committer().generation();
    host.graph.setChannelControl({ChannelId{1}, 0.0f, true}); // trim en mute
    host.render(10, dcHalf);                                  // más que la rampa (480 muestras)
    CHECK(last(1) == 0.0f);
    CHECK(last(3) == 0.5f); // pre-fader: sigue sonando en su bus
    CHECK(last(4) == 0.0f); // post-fader: calla con el trim

    host.graph.setSendControl({ndNode(1), -6.0206f, false});
    host.render(10, dcHalf);
    CHECK(last(3) == Catch::Approx(0.25f).margin(1e-5));
    CHECK(host.graph.committer().generation() == generation); // sin recompilar
    CHECK(host.graph.committer().exchange().liveGeneration() == generation);
    CHECK(host.graph.transitionBlocks() == 0);
    const HostControls controls = host.graph.controls();
    REQUIRE(controls.sends.size() == 2);
    CHECK(controls.sends[0].send == ndNode(1));
    CHECK(controls.sends[0].gainDb == -6.0206f);
    REQUIRE(controls.channels.size() == 3);
    CHECK(controls.channels[0].mute);
}

TEST_CASE("CA7 AudioGraph works as the AudioRenderer of AudioEngine", "[graph][audio][CA7]")
{
    // Sólo la API pública: createAudioGraph() + adoptPlugin + commit y el ciclo prepareToRender -> render ->
    // releaseRender que hace AudioEngine, con DeviceBlock sintéticos (sin dispositivo).
    std::unique_ptr<AudioGraph> graph = createAudioGraph();
    AudioRenderer& renderer = *graph;
    int destroyed = 0;
    FakePlugin::Config config = lat(16);
    config.destroyCounter = &destroyed;
    auto fake = std::make_unique<FakePlugin>(config);
    ProcessSetup setup;
    setup.maxBlockSize = 64;
    setup.numChannels = 1;
    REQUIRE(fake->prepare(setup));
    FakePlugin* pl = fake.get();
    REQUIRE(graph->adoptPlugin(PluginId{1}, std::move(fake), setup));
    CHECK_FALSE(graph->adoptPlugin(PluginId{1}, std::make_unique<FakePlugin>(lat(0)), setup)); // id repetido
    CHECK(graph->findPlugin(PluginId{1}) == pl);
    const GraphDescription desc = describeRack({{linearChannel(1, {1}, {1}, {1})}});
    REQUIRE(graph->commit(desc).ok());
    CHECK(graph->description() == desc);

    renderer.prepareToRender({48000.0, 64, 2, 2});
    CHECK(pl->lastSetup().maxBlockSize == 64);
    std::vector<float> in1(64);
    std::vector<float> in2(64, 0.25f);
    std::vector<float> out1(64);
    std::vector<float> out2(64);
    const float* ins[] = {in1.data(), in2.data()};
    float* outs[] = {out1.data(), out2.data()};
    std::vector<float> captured;
    bool silentSecondOutput = true;
    for (int b = 0; b < 4; ++b)
    {
        std::fill(in1.begin(), in1.end(), 0.0f);
        if (b == 1)
            in1[3] = 1.0f;
        std::fill(out1.begin(), out1.end(), 0.0f);
        std::fill(out2.begin(), out2.end(), 0.0f);
        renderer.render(DeviceBlock{ins, 2, outs, 2, 64, static_cast<std::uint64_t>(b), 0});
        captured.insert(captured.end(), out1.begin(), out1.end());
        silentSecondOutput =
            silentSecondOutput && std::all_of(out2.begin(), out2.end(), [](float v) { return v == 0.0f; });
    }
    CHECK(nonZero(captured) == std::map<std::int64_t, float>{{64 + 3 + 16, 1.0f}});
    CHECK(silentSecondOutput); // la entrada 2 no va a ningún canal
    CHECK(pl->processCount() == 4);
    REQUIRE(graph->latencies().size() == 1);
    CHECK(graph->latencies()[0].samples == 16);
    // ChannelPost de ch1 y PluginOutput de pl1; WS-211: y el ChannelInput de ch1 (de entrada física: sin carril, lo
    // compone el motor; WS-215, que retiró el ChainOutput que ocupaba este hueco)
    CHECK(graph->meters().meterCount() == 3);
    const int releases = pl->releaseCount();
    renderer.releaseRender();
    CHECK(pl->releaseCount() == releases + 1);
    graph.reset();
    CHECK(destroyed == 1);
}

TEST_CASE("recall: host controls and params apply at the start of one block", "[graph][audio][recall]")
{
    GraphHost host(64, 2, 3);
    FakePlugin& pl1 = host.addPlugin(1, 1, lat(0));
    const RackLayout rack{{linearChannel(1, {1}, {1}, {1}), linearChannel(2, {2}, {2}, {})}};
    REQUIRE(host.commitRack(rack).ok());
    host.start();
    host.render(4, dcHalf);
    const auto makeRecall = [](float gain1, bool mute2)
    {
        auto plan = std::make_unique<RecallPlan>();
        plan->params.push_back({PluginId{1}, {ParamEvent{ParamIndex{0}, 0.7f, 0}}});
        plan->channels = {{ChannelId{1}, gain1, false}, {ChannelId{2}, 0.0f, mute2}};
        plan->plugins = {{PluginId{1}, false}};
        return plan;
    };

    SECTION("one block for controls and params")
    {
        host.graph.submitRecall(makeRecall(-6.0206f, true));
        const auto k = static_cast<std::size_t>(host.position());
        host.render(1, dcHalf);
        CHECK(host.graph.recallsApplied() == 1);
        CHECK(pl1.recallEventCount() == 1);
        CHECK(pl1.lastRecallValue() == 0.7f);
        CHECK(host.out(1)[k - 1] == 0.5f);
        CHECK(host.out(1)[k] < 0.5f); // las rampas empiezan en la primera muestra del bloque del recall
        CHECK(host.out(2)[k] < 0.5f);
        host.render(10, dcHalf);
        CHECK(host.out(1).back() == Catch::Approx(0.25f).margin(1e-5));
        CHECK(host.out(2).back() == 0.0f);
        CHECK(pl1.recallEventCount() == 1); // los eventos van en un solo bloque
        const HostControls controls = host.graph.controls();
        CHECK(controls.channels[0].gainDb == -6.0206f);
        CHECK(controls.channels[1].mute);
    }
    SECTION("a control moved after the recall wins and one moved before loses")
    {
        host.graph.submitRecall(makeRecall(-6.0206f, false));
        host.graph.setChannelControl({ChannelId{1}, 0.0f, false}); // después del recall
        host.render(12, dcHalf);
        CHECK(host.out(1).back() == 0.5f);
        CHECK(host.graph.controls().channels[0].gainDb == 0.0f);
        host.graph.setChannelControl({ChannelId{1}, -12.0f, false}); // antes del recall
        host.graph.submitRecall(makeRecall(-6.0206f, false));
        host.render(12, dcHalf);
        CHECK(host.out(1).back() == Catch::Approx(0.25f).margin(1e-5));
        CHECK(host.graph.controls().channels[0].gainDb == -6.0206f);
    }
    SECTION("a superseded recall still delivers its host controls")
    {
        host.graph.submitRecall(makeRecall(-6.0206f, true)); // R1: ch1 a -6 dB y ch2 en mute
        auto second = std::make_unique<RecallPlan>();
        second->channels = {{ChannelId{1}, 0.0f, false}};
        host.graph.submitRecall(std::move(second)); // R2 sustituye a R1 antes de ningún bloque
        host.render(12, dcHalf);
        CHECK(host.graph.recallsApplied() == 1);
        CHECK(pl1.recallEventCount() == 0); // los parámetros de R1 se pierden: lo sustituye R2 (AudioGraph.h)
        CHECK(host.out(1).back() == 0.5f);
        CHECK(host.out(2).back() == 0.0f); // el mute de R1 llega al audio, como dice la vista de main
        CHECK(host.graph.controls().channels[1].mute);
    }
    SECTION("a recall for a channel of a graph not adopted yet reaches it")
    {
        RackLayout bigger = rack;
        bigger.channels.push_back(linearChannel(3, {1}, {3}, {}));
        REQUIRE(host.commitRack(bigger).ok()); // pendiente: el grafo vivo aún no tiene ch3
        auto plan = std::make_unique<RecallPlan>();
        plan->channels = {{ChannelId{3}, -6.0206f, false}};
        host.graph.submitRecall(std::move(plan));
        host.render(12, dcHalf);
        CHECK(host.graph.recallsApplied() == 1);
        CHECK(host.out(3).back() == Catch::Approx(0.25f).margin(1e-5));
        REQUIRE(host.graph.controls().channels.size() == 3);
        CHECK(host.graph.controls().channels[2].gainDb == -6.0206f);
    }
}

TEST_CASE("meters: channel post and plugin output of the live graph", "[graph][audio][meters]")
{
    GraphHost host(64, 2, 2);
    host.addPlugin(1, 2, lat(0, 0.5f));
    REQUIRE(host.commitRack({{linearChannel(1, {1, 2}, {1, 2}, {1}), linearChannel(2, {1}, {2}, {})}}).ok());
    host.start();
    host.render(400, [](int, std::int64_t) { return 0.8f; }); // 533 ms: el RMS (300 ms) ya se acerca al valor
    std::vector<MeterReading> readings(5); // ChannelPost y PluginOutput van primero (WS-211: los de etapa, al final)
    REQUIRE(host.graph.meters().meterCount() == 8); // WS-211: + ChannelInput (3 lanes; WS-215: antes ChainOutput)
    const std::size_t count = host.graph.meters().readMeters(readings);
    REQUIRE(count == 5);
    const auto check = [&readings](std::size_t i, MeterPoint point, std::uint32_t owner, int lane, float peak)
    {
        INFO("lectura " << i);
        CHECK(readings[i].key.point == point);
        CHECK(readings[i].key.owner == owner);
        CHECK(readings[i].key.lane == lane);
        CHECK(readings[i].peak == Catch::Approx(peak).margin(1e-6));
        CHECK(readings[i].rms > 0.7f * peak);
        CHECK(readings[i].rms <= peak + 1e-6f);
    };
    check(0, MeterPoint::ChannelPost, 1, 0, 0.4f);
    check(1, MeterPoint::ChannelPost, 1, 1, 0.4f);
    check(2, MeterPoint::ChannelPost, 2, 0, 0.8f);
    check(3, MeterPoint::PluginOutput, 1, 0, 0.4f);
    check(4, MeterPoint::PluginOutput, 1, 1, 0.4f);
    host.graph.meters().readMeters(readings); // leer pone el pico a cero
    CHECK(readings[0].peak == 0.0f);

    REQUIRE(host.commitRack({{linearChannel(1, {1, 2}, {1, 2}, {1})}}).ok());
    CHECK(host.graph.meters().meterCount() == 6); // los del último grafo publicado (WS-211: con ChannelInput)
}

TEST_CASE("meters: peak and sum of squares match the scalar reference", "[graph][audio][meters]")
{
    // peakAndSumOfSquares (SSE2 en x86-64) frente al bucle escalar, con longitudes que no son múltiplo de 8.
    std::vector<float> samples(70);
    for (std::size_t i = 0; i < samples.size(); ++i)
        samples[i] = 0.7f * std::sin(0.37f * static_cast<float>(i)) - (i == 41 ? 0.25f : 0.0f);
    for (int n : {0, 1, 7, 8, 9, 31, 32, 64, 70})
    {
        INFO("n = " << n);
        float referencePeak = 0.0f;
        double referenceSum = 0.0;
        for (int i = 0; i < n; ++i)
        {
            referencePeak = std::max(referencePeak, std::fabs(samples[static_cast<std::size_t>(i)]));
            referenceSum +=
                static_cast<double>(samples[static_cast<std::size_t>(i)]) * samples[static_cast<std::size_t>(i)];
        }
        float peak = -1.0f;
        float sum = -1.0f;
        graph_detail::peakAndSumOfSquares(samples.data(), n, peak, sum);
        CHECK(peak == referencePeak);
        CHECK(sum == Catch::Approx(referenceSum).epsilon(1e-5).margin(1e-7));
    }
    // Un NaN no cuenta para el pico (como std::max), en el bucle vectorial y en la cola.
    samples[3] = std::numeric_limits<float>::quiet_NaN();
    samples[69] = std::numeric_limits<float>::quiet_NaN();
    float peak = 0.0f;
    float sum = 0.0f;
    graph_detail::peakAndSumOfSquares(samples.data(), 70, peak, sum);
    CHECK_FALSE(std::isnan(peak));
    CHECK(peak > 0.6f);
    CHECK(std::isnan(sum));
}

TEST_CASE("plugins: a retired instance is destroyed only after its last graph retires", "[graph][audio][retire]")
{
    const RackLayout with{{linearChannel(1, {1}, {1}, {1})}};
    const RackLayout without{{linearChannel(1, {1}, {1}, {})}};
    int destroyed = 0;
    FakePlugin::Config inverting = lat(0, -1.0f);
    inverting.destroyCounter = &destroyed;

    SECTION("destruction waits for the live generation and the retire queue")
    {
        GraphHost host(64, 1, 1);
        host.addPlugin(1, 1, inverting);
        REQUIRE(host.commitRack(with).ok());
        host.start();
        host.render(4, dcHalf);
        CHECK_FALSE(host.graph.retirePlugin(PluginId{1})); // sigue en la descripción vigente
        REQUIRE(host.commitRack(without).ok());
        REQUIRE(host.graph.retirePlugin(PluginId{1}));
        CHECK(host.graph.findPlugin(PluginId{1}) == nullptr);
        CHECK_FALSE(host.graph.retirePlugin(PluginId{1}));
        host.graph.runMaintenance();
        CHECK(destroyed == 0);         // el grafo vivo aún la usa
        host.render(1, dcHalf, false); // escenifica
        host.graph.runMaintenance();
        CHECK(destroyed == 0);
        host.render(1, dcHalf, false); // adopta
        CHECK(destroyed == 0);
        host.graph.runMaintenance();
        CHECK(destroyed == 1);
        CHECK(host.graph.retiredPluginCount() == 0);
    }
    SECTION("re-adopting an id before the old graph retires starts with fresh controls")
    {
        // La instancia vieja está en bypass y su grafo sigue vivo; la nueva, con el mismo PluginId, no hereda el
        // bypass ni el estado de su bloque de control (clave = número de adopción).
        GraphHost host(64, 1, 1);
        host.addPlugin(1, 1, inverting);
        REQUIRE(host.commitRack(with).ok());
        host.start();
        host.graph.setPluginControl({PluginId{1}, true});
        host.render(12, dcHalf);
        CHECK(host.out(1).back() == 0.5f); // seco
        REQUIRE(host.commitRack(without).ok());
        REQUIRE(host.graph.retirePlugin(PluginId{1}));
        host.addPlugin(1, 1, lat(0, -1.0f));
        REQUIRE(host.commitRack(with).ok());
        host.render(14, dcHalf);
        CHECK(host.out(1).back() == -0.5f); // procesado por la instancia nueva, sin bypass
        CHECK_FALSE(host.graph.controls().plugins[0].bypass);
        CHECK(destroyed == 1);
        CHECK(maxStep(host.out(1), 12 * 64) <= 2.0f * 0.5f / 64.0f + 1e-6f); // de seco a procesado con fundidos
    }
}

// --- WS-274 (D-6): retirar un plugin le quita su parte del recall pendiente ------------------------------------------

TEST_CASE("ws274 graph: retiring a plugin drops its params and bypass from the pending recall",
          "[graph][audio][recall][retire][ws274]")
{
    // Un recall pendiente (entregado y aún sin tomar por el audio) lleva eventos de pl1 y pl2 y el bypass de pl1. pl1
    // se retira y se adopta otra instancia con el mismo id antes de ningún bloque. La nueva no debe recibir nada
    // pensado para la vieja: ni sus eventos (se buscan por id) ni su palabra de bypass (la secuencia de la nueva
    // empieza de cero y la vieja ganaría applyIfNewer, también desde main en reconcileRecall). pl2 recibe lo suyo.
    const RackLayout with{{linearChannel(1, {1}, {1}, {1}), linearChannel(2, {2}, {2}, {2})}};
    const RackLayout without{{linearChannel(1, {1}, {1}, {}), linearChannel(2, {2}, {2}, {2})}};
    const auto pendingRecall = []
    {
        auto plan = std::make_unique<RecallPlan>();
        plan->params.push_back({PluginId{1}, {ParamEvent{ParamIndex{0}, 0.7f, 0}}});
        plan->params.push_back({PluginId{2}, {ParamEvent{ParamIndex{0}, 0.3f, 0}}});
        plan->plugins = {{PluginId{1}, true}}; // bypass de pl1
        return plan;
    };
    GraphHost host(64, 2, 2);
    host.addPlugin(1, 1, lat(0));
    FakePlugin& pl2 = host.addPlugin(2, 1, lat(0));
    REQUIRE(host.commitRack(with).ok());
    host.start();
    host.render(4, dcHalf);

    SECTION("with the audio prepared and no blocks, as during a device loss")
    {
        host.graph.submitRecall(pendingRecall());
        REQUIRE(host.graph.recallInFlight());
        REQUIRE(host.commitRack(without).ok());
        REQUIRE(host.graph.retirePlugin(PluginId{1}));
        FakePlugin& fresh = host.addPlugin(1, 1, lat(0, -1.0f)); // invierte: procesada -0,5; en bypass (seco) 0,5
        REQUIRE(host.commitRack(with).ok());
        host.render(14, dcHalf);
        CHECK(host.graph.recallsApplied() == 1);
        CHECK(fresh.recallEventCount() == 0);
        CHECK(host.out(1).back() == -0.5f); // procesado: la nueva no hereda el bypass del plan
        CHECK(pl2.recallEventCount() == 1);
        CHECK(pl2.lastRecallValue() == 0.3f);
    }
    SECTION("with the graph released, as while the device reopens")
    {
        host.graph.submitRecall(pendingRecall());
        host.graph.releaseRender(); // no descarta el plan pendiente
        REQUIRE(host.graph.recallInFlight());
        REQUIRE(host.commitRack(without).ok());
        REQUIRE(host.graph.retirePlugin(PluginId{1}));
        FakePlugin& fresh = host.addPlugin(1, 1, lat(0, -1.0f));
        REQUIRE(host.commitRack(with).ok());
        host.start(); // el audio vuelve: el primer bloque toma el plan con el grafo nuevo ya vivo
        host.render(14, dcHalf);
        CHECK(host.graph.recallsApplied() == 1);
        CHECK(fresh.recallEventCount() == 0);
        CHECK(host.out(1).back() == -0.5f);
        CHECK(pl2.recallEventCount() == 1);
        CHECK(pl2.lastRecallValue() == 0.3f);
    }
    SECTION("a recall the audio already took does not carry its bypass to the re-adopted instance")
    {
        // WS-274 ronda 2 (H2 de la revisión): el audio ya tomó el plan (un bloque sin mantenimiento: queda en la cola
        // de retirados, sin recoger) cuando se retira pl1 y se readopta otra con el mismo id. Al recogerlo,
        // reconcileRecall resuelve el bypass por id en el bloque de la nueva: su palabra vieja no debe ganar
        // applyIfNewer.
        host.graph.submitRecall(pendingRecall());
        host.render(1, dcHalf, false); // el audio lo toma y lo aplica al grafo vivo (la instancia vieja)
        CHECK(host.graph.recallsApplied() == 1);
        REQUIRE(host.commitRack(without).ok());
        REQUIRE(host.graph.retirePlugin(PluginId{1})); // el plan ya no está pendiente: D-6 no lo ve
        FakePlugin& fresh = host.addPlugin(1, 1, lat(0, -1.0f));
        REQUIRE(host.commitRack(with).ok());
        host.render(14, dcHalf); // el primer mantenimiento recoge el plan (collectRetired -> reconcileRecall)
        CHECK(fresh.recallEventCount() == 0);
        CHECK(host.out(1).back() == -0.5f); // procesado: la nueva no hereda el bypass del plan ya tomado
        const HostControls controls = host.graph.controls();
        const auto pl1 = std::find_if(controls.plugins.begin(), controls.plugins.end(),
                                      [](const PluginControl& c) { return c.plugin == PluginId{1}; });
        REQUIRE(pl1 != controls.plugins.end());
        CHECK_FALSE(pl1->bypass);
        CHECK(pl2.recallEventCount() == 1);
    }
}
