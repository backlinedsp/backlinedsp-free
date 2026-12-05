// WS-011 (b): AudioGraph completo como AudioRenderer (ADR-0006 §4-§5 y anexos A, B, G e I): bypass, latencia en
// caliente y transiciones. Tests T11-T15 del anexo H y T15b del anexo I; T15c (fundido mínimo de 64 muestras) es de
// la entrega (c). T20 (audio), T23, T24, T29, T31, CA7 y los recursos de host están en AudioGraphHostTests.cpp; T19
// completo en AudioGraphRtTests.cpp; T27, T28 y el saneado en AudioGraphLimitsTests.cpp. Fakes y DeviceBlock
// sintéticos, sin dispositivo.

#include "GraphHost.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>

using namespace backlinedsp;
using namespace backlinedsp::test;

namespace
{
constexpr InputPort kMain = InputPort::Main;
} // namespace

TEST_CASE("T11 bypass: delayed dry keeps alignment and process is still called", "[graph][audio][T11]")
{
    // pl1 y pl2 tienen latencia 64 e invierten la polaridad: procesado = -x retrasado 64; bypass = +x retrasado 64.
    // ch1: in -> pl1 -> out 1 (lineal). ch2: in -> pl2 -> nd1 e in -> nd1 (rama seca compensada 64) -> out 2.
    GraphHost host(64, 2, 2);
    FakePlugin& pl1 = host.addPlugin(1, 1, lat(64, -1.0f));
    FakePlugin& pl2 = host.addPlugin(2, 1, lat(64, -1.0f));
    const RackLayout rack{{linearChannel(1, {1}, {1}, {1}), parallelChannel(2, 2, 2, {2}, 1, true)}};
    REQUIRE(host.commitRack(rack).ok());
    host.start();
    REQUIRE(delayMap(host.graph.latencyReport()) == std::map<std::string, int>{{"ch2.in->nd1", 64}});

    const InputFn sine1k = sine(1000.0, 0.5f);
    const std::int64_t impulseBefore = 261;
    const std::int64_t impulseAfter = 1100; // con el bypass ya en 1 (la rampa acaba en la muestra 512 + 480)
    const InputFn input = [&](int channel, std::int64_t sample) -> float
    {
        if (channel == 1)
            return sine1k(channel, sample);
        return (sample == impulseBefore || sample == impulseAfter) ? 1.0f : 0.0f;
    };

    host.render(8, input); // muestras 0-511, sin bypass: la rama seca y la procesada se anulan en ch2
    CHECK(nonZeroFrom(host.out(2), 0).empty());

    host.graph.setPluginControl({PluginId{1}, true});
    host.graph.setPluginControl({PluginId{2}, true});
    host.render(12, input); // muestras 512-1279
    REQUIRE(512 + rampSamples() + 64 <= 1100);

    // ch2: un único pico 2,0 en impulseAfter + 64 (el seco retrasado coincide con la rama compensada).
    CHECK(nonZeroFrom(host.out(2), 0) == std::map<std::int64_t, float>{{impulseAfter + 64, 2.0f}});
    // ch1: tras la rampa, la salida es la entrada retrasada 64.
    float maxError = 0.0f;
    for (std::size_t t = 512 + static_cast<std::size_t>(rampSamples()); t < host.out(1).size(); ++t)
        maxError = std::max(maxError, std::fabs(host.out(1)[t] - host.in(1)[t - 64]));
    CHECK(maxError < 1e-6f);
    // process() en cada bloque, con o sin bypass.
    CHECK(pl1.processCount() == 20);
    CHECK(pl2.processCount() == 20);
    CHECK(host.graph.controls().plugins.size() == 2);
    CHECK(host.graph.controls().plugins[0].bypass);
}

TEST_CASE("T12 latency: hot change recompiles after settle time", "[graph][audio][T12]")
{
    GraphHost host(64, 1, 1);
    FakePlugin& pl = host.addPlugin(1, 1, lat(0, 1.0f, 256));
    const RackLayout rack{{parallelChannel(1, 1, 1, {1}, 1, true)}};
    REQUIRE(host.commitRack(rack).ok());
    host.start();
    host.render(4, {});
    const std::uint64_t generation = host.graph.committer().generation();
    CHECK(delayMap(host.graph.latencyReport()).empty());

    const auto t0 = host.now;
    pl.setLatency(128);
    for (int ms : {0, 20, 40, 60, 80, 99})
    {
        host.now = t0 + std::chrono::milliseconds(ms);
        host.graph.runMaintenance();
        CHECK(host.graph.committer().generation() == generation); // aún en la espera
    }
    CHECK(host.graph.latencyRecompiles() == 0);
    host.now = t0 + std::chrono::milliseconds(kLatencySettleMs);
    host.graph.runMaintenance();
    CHECK(host.graph.latencyRecompiles() == 1);
    CHECK(host.graph.committer().generation() == generation + 1);
    CHECK(delayMap(host.graph.latencyReport()) == std::map<std::string, int>{{"ch1.in->nd1", 128}});

    // Alineación exacta tras adoptar G+1: un impulso da un único pico 2,0 retrasado 128.
    host.render(2, {});
    const std::int64_t at = host.position() + 5;
    const std::size_t from = static_cast<std::size_t>(host.position());
    host.render(6, impulseAtSample(at));
    CHECK(nonZeroFrom(host.out(1), from) == std::map<std::int64_t, float>{{at + 128, 2.0f}});

    SECTION("negative latency is clamped to 0")
    {
        pl.setLatency(-5);
        const GraphDescription current = host.graph.description();
        const CommitResult result = host.graph.commit(current);
        REQUIRE(result.ok());
        CHECK(hasWarning(result, GraphWarningKind::LatencyClamped, plNode(1), -5));
        CHECK(nodeLatency(host.graph.latencyReport(), plNode(1)) == std::pair{0, 0});
        // La asumida es la reportada (-5): el mantenimiento no recompila en bucle.
        const std::uint64_t recompiles = host.graph.latencyRecompiles();
        for (int i = 0; i < 20; ++i)
        {
            host.advanceMs(kGraphMaintenanceIntervalMs);
            host.graph.runMaintenance();
        }
        CHECK(host.graph.latencyRecompiles() == recompiles);
    }
    SECTION("huge latency is clamped to kMaxCompensationSamples, also in the hot path")
    {
        pl.setLatency(1000000);
        host.graph.runMaintenance();
        host.advanceMs(kLatencySettleMs);
        host.graph.runMaintenance();
        CHECK(host.graph.latencyRecompiles() == 2);
        CHECK(hasWarning(host.graph.lastLatencyCommit(), GraphWarningKind::LatencyClamped, plNode(1), 1000000));
        CHECK(nodeLatency(host.graph.latencyReport(), plNode(1)) == std::pair{0, kMaxCompensationSamples});
        CHECK(delayMap(host.graph.latencyReport()) ==
              std::map<std::string, int>{{"ch1.in->nd1", kMaxCompensationSamples}});
    }
}

TEST_CASE("T13 latency: oscillating latency recompiles at most once when stable", "[graph][audio][T13]")
{
    // λ alterna 128/0 cada 10 ms durante 200 ms y queda en 128. Se prueba runMaintenance cada 1, 7 y 20 ms con varias
    // fases respecto al cambio (con 20 ms y fase 0 el mantenimiento sólo ve 128: recompila una vez a mitad).
    for (int tick : {1, 7, kGraphMaintenanceIntervalMs})
        for (int phase = 0; phase < tick; phase += std::max(1, tick / 4))
        {
            INFO("tick " << tick << " ms, fase " << phase << " ms");
            GraphHost host(64, 1, 1);
            FakePlugin& pl = host.addPlugin(1, 1, lat(0, 1.0f, 128));
            REQUIRE(host.commitRack({{parallelChannel(1, 1, 1, {1}, 1, true)}}).ok());
            host.start();
            const auto t0 = host.now;
            for (int ms = 0; ms <= 400; ++ms)
            {
                host.now = t0 + std::chrono::milliseconds(ms);
                pl.setLatency(ms < 200 ? ((ms / 10) % 2 == 0 ? 128 : 0) : 128);
                if (ms % tick == phase)
                    host.graph.runMaintenance();
            }
            CHECK(host.graph.latencyRecompiles() == 1);
            CHECK(delayMap(host.graph.latencyReport()) == std::map<std::string, int>{{"ch1.in->nd1", 128}});
        }
}

TEST_CASE("T14 transition: unaffected paths are bit exact", "[graph][audio][T14]")
{
    SECTION("separate outputs")
    {
        // Senoide continua en ch1 (con un plugin de latencia 32); se inserta un plugin de latencia 64 en ch2.
        GraphHost reference(64, 2, 2);
        GraphHost changed(64, 2, 2);
        for (GraphHost* host : {&reference, &changed})
        {
            host->addPlugin(1, 1, lat(32));
            host->addPlugin(2, 1, lat(64));
            REQUIRE(host->commitRack({{linearChannel(1, {1}, {1}, {1}), linearChannel(2, {2}, {2}, {})}}).ok());
            host->start();
        }
        const InputFn input = [](int channel, std::int64_t sample)
        { return channel == 1 ? sine(997.0, 0.5f)(1, sample) : sine(440.0, 0.3f)(2, sample); };
        reference.render(10, input);
        changed.render(10, input);
        REQUIRE(changed.commitRack({{linearChannel(1, {1}, {1}, {1}), linearChannel(2, {2}, {2}, {2})}}).ok());
        reference.render(30, input);
        changed.render(30, input);
        CHECK(changed.graph.transitionBlocks() == 1);
        CHECK(changed.out(1) == reference.out(1)); // muestra a muestra, bit a bit
        CHECK(changed.out(2) != reference.out(2)); // ch2 sí cambió
    }
    SECTION("shared bus keeps the other contributions (local identity, annex I)")
    {
        // ch1 y ch2 envían post-fader al bus ch3 (con un plugin). Insertar un plugin en ch2 (silencio en su entrada)
        // no debe fundir la salida del bus: con la identidad recursiva se fundía todo lo que hay aguas abajo.
        GraphHost reference(64, 2, 3);
        GraphHost changed(64, 2, 3);
        const auto layout = [](bool withPlugin)
        {
            ChannelStrip ch1 = linearChannel(1, {1}, {1}, {});
            ch1.sends = {sendToBus(1, 3)};
            ChannelStrip ch2 =
                linearChannel(2, {2}, {2}, withPlugin ? std::vector<std::uint32_t>{2} : std::vector<std::uint32_t>{});
            ch2.sends = {sendToBus(2, 3)};
            return RackLayout{{ch1, ch2, busChannel(3, 1, {3}, {3})}};
        };
        for (GraphHost* host : {&reference, &changed})
        {
            host->addPlugin(2, 1, lat(0));
            host->addPlugin(3, 1, lat(0));
            REQUIRE(host->commitRack(layout(false)).ok());
            host->start();
        }
        const InputFn input = [](int channel, std::int64_t sample)
        { return channel == 1 ? sine(997.0, 0.5f)(1, sample) : 0.0f; };
        reference.render(10, input);
        changed.render(10, input);
        REQUIRE(changed.commitRack(layout(true)).ok());
        reference.render(10, input);
        changed.render(10, input);
        CHECK(changed.graph.transitionBlocks() == 1);
        CHECK(changed.out(1) == reference.out(1));
        CHECK(changed.out(3) == reference.out(3)); // el bus no se funde: sólo la frontera del cambio en ch2
    }
}

TEST_CASE("T15 transition: affected path fades out then in", "[graph][audio][T15]")
{
    constexpr int kN = 64;
    const InputFn x = dcWithSlowSine(); // amplitud A = 0,5: un salto sin fundido sería de ~0,4
    constexpr float kA = 0.5f;

    SECTION("insert a plugin")
    {
        GraphHost host(kN, 1, 1);
        host.addPlugin(1, 1, lat(0));
        REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {})}}).ok());
        host.start();
        host.render(8, x);
        REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
        const auto k = static_cast<std::size_t>(host.position()); // primera muestra del bloque k
        host.render(8, x);
        const auto& out = host.out(1);
        const auto& in = host.in(1);
        float shapeError = 0.0f;
        for (int p = 0; p < kN; ++p)
        {
            const auto i = static_cast<std::size_t>(p);
            shapeError = std::max(shapeError, std::fabs(out[k + i] - in[k + i] * fadeOutGain(p, kN)));
            shapeError = std::max(shapeError, std::fabs(out[k + kN + i] - in[k + kN + i] * fadeInGain(p, kN)));
        }
        CHECK(shapeError < 1e-6f);
        CHECK(out[k + kN - 1] == 0.0f); // llega a 0 al final del bloque k
        CHECK(out[k + kN] == 0.0f);     // y sube desde 0 en el k+1
        bool exactAfter = true;
        for (std::size_t t = k + 2 * kN; t < out.size(); ++t)
            exactAfter = exactAfter && out[t] == in[t];
        CHECK(exactAfter);
        CHECK(maxStep(out, kN) <= maxStep(in, kN) + kA / kN + 1e-6f);
    }
    SECTION("remove a plugin with tail")
    {
        // pl1 tiene 64 muestras en vuelo (su "tail"): al quitarlo se funde de salida en el bloque k, sin clic.
        GraphHost host(kN, 1, 1);
        host.addPlugin(1, 1, lat(64));
        REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
        host.start();
        host.render(8, x);
        REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {})}}).ok());
        const auto k = static_cast<std::size_t>(host.position());
        host.render(8, x);
        const auto& out = host.out(1);
        const auto& in = host.in(1);
        float shapeError = 0.0f;
        for (int p = 0; p < kN; ++p)
        {
            const auto i = static_cast<std::size_t>(p);
            shapeError = std::max(shapeError, std::fabs(out[k + i] - in[k + i - 64] * fadeOutGain(p, kN)));
            shapeError = std::max(shapeError, std::fabs(out[k + kN + i] - in[k + kN + i] * fadeInGain(p, kN)));
        }
        CHECK(shapeError < 1e-6f);
        CHECK(maxStep(out, 2 * kN) <= maxStep(in, kN) + kA / kN + 1e-6f);
    }
}

TEST_CASE("T15c transition: blocks shorter than 64 samples fade over ceil(64/N) blocks", "[graph][audio][T15c]")
{
    // ADR-0006 anexo I punto 5: fundido mínimo de 64 muestras. Con N = 16, 32 y 48 el fundido de salida dura K bloques
    // (L = K N = 64, 64 y 96 muestras), la adopción llega tras ellos y el de entrada dura otros K. La pendiente queda
    // en A/L en vez de A/N.
    const InputFn x = dcWithSlowSine();
    constexpr float kA = 0.5f;
    for (int n : {16, 32, 48})
    {
        INFO("N = " << n);
        const int k = static_cast<int>(graph_detail::transitionFadeBlocks(n));
        const int length = k * n;
        REQUIRE(length >= graph_detail::kMinTransitionFadeSamples);
        GraphHost host(n, 1, 1);
        host.addPlugin(1, 1, lat(0));
        REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {})}}).ok());
        host.start();
        CHECK(host.graph.committer().exchange().fadeBlocks() == static_cast<std::uint32_t>(k));
        host.render(4 * k + 4, x); // el fundido de entrada del arranque ya acabó
        const std::uint64_t generation = host.graph.committer().generation();
        REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
        const auto start = static_cast<std::size_t>(host.position()); // primera muestra del bloque k
        host.render(k - 1, x);
        CHECK(host.graph.committer().exchange().liveGeneration() == generation); // aún en el fundido de salida
        host.render(1, x);
        CHECK(host.graph.committer().exchange().liveGeneration() == generation);
        host.render(1, x); // adopción en k + K
        CHECK(host.graph.committer().exchange().liveGeneration() == generation + 1);
        host.render(4 * k + 4, x);
        CHECK(host.graph.transitionBlocks() == 1);

        const auto& out = host.out(1);
        const auto& in = host.in(1);
        float shapeError = 0.0f;
        for (int p = 0; p < length; ++p)
        {
            const auto i = static_cast<std::size_t>(p);
            const auto len = static_cast<std::size_t>(length);
            shapeError = std::max(shapeError, std::fabs(out[start + i] - in[start + i] * fadeOutGain(p, length)));
            shapeError =
                std::max(shapeError, std::fabs(out[start + len + i] - in[start + len + i] * fadeInGain(p, length)));
        }
        CHECK(shapeError < 1e-6f);
        CHECK(out[start + static_cast<std::size_t>(length) - 1] == 0.0f);
        bool exactAfter = true;
        for (std::size_t t = start + 2 * static_cast<std::size_t>(length); t < out.size(); ++t)
            exactAfter = exactAfter && out[t] == in[t];
        CHECK(exactAfter);
        CHECK(maxStep(out, start) <= maxStep(in, start) + kA / static_cast<float>(length) + 1e-6f);
    }
}

TEST_CASE("T15b transition: compensated branch longer than a block fades without click", "[graph][audio][T15b]")
{
    // Anexo I: rama A (pl1, latencia 0) compensada 200 > N frente a la rama B (pl2, latencia 200). Cada caso compara la
    // salida con la esperada muestra a muestra y comprueba que la diferencia entre muestras consecutivas no supera la
    // de la referencia sin cambios + A/N durante d + 4N muestras.
    constexpr int kN = 64;
    constexpr int kDelay = 200;
    constexpr float kA = 0.5f;
    const InputFn x = dcWithSlowSine();
    GraphHost reference(kN, 1, 1);
    GraphHost changed(kN, 1, 1);
    for (GraphHost* host : {&reference, &changed})
    {
        host->addPlugin(1, 1, lat(0));
        host->addPlugin(2, 1, lat(kDelay));
        host->addPlugin(3, 1, lat(0));
        host->addPlugin(4, 1, lat(0));
        REQUIRE(host->commitRack({{parallelChannel(1, 1, 1, {1, 2}, 1, false)}}).ok());
        host->start();
        host->render(10, x);
    }
    REQUIRE(delayMap(changed.graph.latencyReport()) == std::map<std::string, int>{{"pl1->nd1", kDelay}});
    graph_detail::DelayLinePool& lines = changed.graph.committer().delayLines();
    graph_detail::DelayLine* before = lines.findConnection(plNode(1), ndNode(1), kMain);
    REQUIRE(before != nullptr);

    const auto k = static_cast<std::int64_t>(changed.position()); // primera muestra del bloque k
    const std::int64_t onset = k + kN + kDelay; // una línea nueva entrega lo escrito en k+1 tras `delay` muestras
    // Factor de in[t - delay] en la salida: suma de las ganancias de las ramas.
    const auto blockGain = [&](std::int64_t t, std::int64_t begin, bool out)
    {
        const auto p = static_cast<int>(t - begin);
        return out ? fadeOutGain(p, kN) : fadeInGain(p, kN);
    };
    std::function<float(std::int64_t)> factor;
    ChannelStrip next = parallelChannel(1, 1, 1, {1, 2}, 1, false);
    SECTION("insert upstream of the compensated branch keeps its line")
    {
        // in -> pl3 -> pl1: la entrada de pl1 baja en k y sube en k+1; el hueco sale de la misma línea 200 después.
        next.chain = {PluginId{3}, PluginId{1}, PluginId{2}};
        std::erase(next.routing, Connection{inNode(1), plNode(1), kMain});
        next.routing.push_back({inNode(1), plNode(3), kMain});
        next.routing.push_back({plNode(3), plNode(1), kMain});
        REQUIRE(changed.commitRack({{next}}).ok());
        CHECK(lines.findConnection(plNode(1), ndNode(1), kMain) == before); // misma línea: su contenido sigue
        factor = [&](std::int64_t t)
        {
            const std::int64_t tau = t - kDelay; // cuándo entró en la línea
            if (tau >= k && tau < k + kN)
                return 1.0f + blockGain(tau, k, true);
            if (tau >= k + kN && tau < k + 2 * kN)
                return 1.0f + blockGain(tau, k + kN, false);
            return 2.0f;
        };
    }
    SECTION("new source of a compensated connection gets a new line faded on write")
    {
        // pl1 -> nd1 pasa a pl3 -> nd1: la línea vieja se funde de salida en k y la nueva entra vacía y fundida.
        next.chain = {PluginId{3}, PluginId{2}};
        std::erase(next.routing, Connection{inNode(1), plNode(1), kMain});
        std::erase(next.routing, Connection{plNode(1), ndNode(1), kMain});
        next.routing.push_back({inNode(1), plNode(3), kMain});
        next.routing.push_back({plNode(3), ndNode(1), kMain});
        REQUIRE(changed.commitRack({{next}}).ok());
        factor = [&](std::int64_t t)
        {
            if (t < k)
                return 2.0f;
            if (t < k + kN)
                return 1.0f + blockGain(t, k, true);
            if (t < onset)
                return 1.0f;
            if (t < onset + kN)
                return 1.0f + blockGain(t, onset, false);
            return 2.0f;
        };
    }
    SECTION("new compensated branch with a fresh line")
    {
        next.chain.push_back(PluginId{4});
        next.routing.push_back({inNode(1), plNode(4), kMain});
        next.routing.push_back({plNode(4), ndNode(1), kMain});
        REQUIRE(changed.commitRack({{next}}).ok());
        factor = [&](std::int64_t t)
        {
            if (t < onset)
                return 2.0f;
            if (t < onset + kN)
                return 2.0f + blockGain(t, onset, false);
            return 3.0f;
        };
    }
    SECTION("new dry branch from a kept node is faded when written into its fresh line")
    {
        // in -> nd1 directo: el origen (la entrada física) sigue sonando, así que lo que entra en la línea nueva se
        // funde al escribirlo (anexo I); si no, saldría de golpe 200 muestras después.
        next.routing.push_back({inNode(1), ndNode(1), kMain});
        REQUIRE(changed.commitRack({{next}}).ok());
        CHECK(delayMap(changed.graph.latencyReport()) ==
              std::map<std::string, int>{{"pl1->nd1", kDelay}, {"ch1.in->nd1", kDelay}});
        factor = [&](std::int64_t t)
        {
            if (t < onset)
                return 2.0f;
            if (t < onset + kN)
                return 2.0f + blockGain(t, onset, false);
            return 3.0f;
        };
    }
    reference.render(12, x);
    changed.render(12, x);
    const auto begin = static_cast<std::size_t>(k - kN);
    const auto end = static_cast<std::size_t>(onset + 3 * kN);
    const auto& out = changed.out(1);
    const auto& in = changed.in(1);
    REQUIRE(out.size() >= end);
    float shapeError = 0.0f;
    for (std::size_t t = begin; t < end; ++t)
        shapeError = std::max(shapeError, std::fabs(out[t] - in[t - kDelay] * factor(static_cast<std::int64_t>(t))));
    CHECK(shapeError < 1e-5f);
    CHECK(maxStep(out, begin, end) <= maxStep(reference.out(1), begin, end) + kA / kN + 1e-6f);
}
