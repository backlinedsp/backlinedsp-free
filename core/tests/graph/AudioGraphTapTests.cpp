// WS-011 (c): tomas de los envíos (ADR-0006 anexo F, "subir los retardos aguas arriba de nodos sin latencia"). El
// retardo que el PDC pone a la salida de un Send sube a su entrada y todas las tomas de un origen comparten una línea,
// escrita una vez por bloque. Se comprueba que la alineación y la salida son las mismas que con una línea por conexión,
// que el informe de latencia no cambia y que una línea de toma que crece conserva el historial de sus otras tomas.

#include "GraphHost.h"
#include "graph/DelayLine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;

namespace
{
constexpr InputPort kMain = InputPort::Main;

/// ch1 (pl1, latencia 100) y ch2 (sin plugins) envían post-fader a los buses mono ch10 y ch11; ch3 envía sólo a ch11 y,
/// con `slowB`, lleva pl3 (latencia 500). Salidas: ch1 -> 1, ch2 -> 2, ch3 -> 3, ch10 -> 4, ch11 -> 5.
RackLayout busLayout(bool slowB)
{
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1});
    ch1.sends = {sendToBus(1, 10), sendToBus(2, 11)};
    ChannelStrip ch2 = linearChannel(2, {2}, {2}, {});
    ch2.sends = {sendToBus(3, 10), sendToBus(4, 11)};
    ChannelStrip ch3 = linearChannel(3, {3}, {3}, slowB ? std::vector<std::uint32_t>{3} : std::vector<std::uint32_t>{});
    ch3.sends = {sendToBus(5, 11)};
    return RackLayout{{ch1, ch2, ch3, busChannel(10, 1, {4}, {}), busChannel(11, 1, {5}, {})}};
}

void addBusPlugins(GraphHost& host)
{
    host.addPlugin(1, 1, lat(100));
    host.addPlugin(3, 1, lat(500));
}

InputFn threeTones()
{
    return [](int channel, std::int64_t sample)
    {
        const double hz = channel == 1 ? 997.0 : channel == 2 ? 441.0 : 233.0;
        return 0.3f *
               static_cast<float>(std::sin(2.0 * 3.141592653589793 * hz * static_cast<double>(sample) / 48000.0));
    };
}
} // namespace

TEST_CASE("taps: delayed sends share one line per source with the same output", "[graph][audio][taps]")
{
    GraphHost taps(64, 3, 5);
    GraphHost perEdge(64, 3, 5, 48000.0, kGraphRetireQueueCapacity, false);
    for (GraphHost* host : {&taps, &perEdge})
    {
        addBusPlugins(*host);
        REQUIRE(host->commitRack(busLayout(false)).ok());
        host->start();
    }
    // El informe es el mismo: los retardos del PDC siguen en los envíos de ch2 (nd3 -> ch10.in y nd4 -> ch11.in).
    const LatencyReport report = taps.graph.latencyReport();
    CHECK(delayMap(report) == delayMap(perEdge.graph.latencyReport()));
    CHECK(delayMap(report) ==
          std::map<std::string, int>{{"nd3->ch10.in", 100}, {"nd4->ch11.in", 100}, {"nd5->ch11.in", 100}});
    // Físicamente: una línea de toma por trim con envíos retrasados (ch2 y ch3), ninguna por envío.
    const auto& lines = taps.graph.committer().delayLines();
    CHECK(lines.lineCount() == 2);
    CHECK(lines.findConnection(trimNode(2), NodeId{}, kMain) != nullptr);
    CHECK(lines.findConnection(trimNode(3), NodeId{}, kMain) != nullptr);
    CHECK(lines.findConnection(ndNode(3), inNode(10), kMain) == nullptr);
    CHECK(perEdge.graph.committer().delayLines().lineCount() == 3);

    // Impulso en las tres entradas: un único pico alineado en cada bus; la salida es la misma con los dos modos.
    for (GraphHost* host : {&taps, &perEdge})
        host->render(4, {});
    const std::int64_t at = taps.position() + 7;
    const auto from = static_cast<std::size_t>(taps.position());
    for (GraphHost* host : {&taps, &perEdge})
        host->render(8, impulseAtSample(at));
    CHECK(nonZeroFrom(taps.out(4), from) == std::map<std::int64_t, float>{{at + 100, 2.0f}});
    CHECK(nonZeroFrom(taps.out(5), from) == std::map<std::int64_t, float>{{at + 100, 3.0f}});
    const InputFn x = threeTones();
    for (GraphHost* host : {&taps, &perEdge})
        host->render(20, x);
    for (int out = 1; out <= 5; ++out)
        CHECK(taps.out(out) == perEdge.out(out));

    // Ganancia de un envío retrasado: se aplica en el Send, ya retrasado (anexo F): sin recompilar, mismo resultado
    // estable que por conexión.
    for (GraphHost* host : {&taps, &perEdge})
    {
        host->graph.setSendControl({ndNode(3), -6.0f, false});
        host->render(20, x);
    }
    const std::size_t steady = taps.out(4).size() - 640;
    float diff = 0.0f;
    for (std::size_t t = steady; t < taps.out(4).size(); ++t)
        diff = std::max(diff, std::fabs(taps.out(4)[t] - perEdge.out(4)[t]));
    CHECK(diff < 1e-6f);
}

TEST_CASE("taps: a growing tap line keeps the history of its other taps", "[graph][audio][taps]")
{
    // Insertar pl3 (500) en ch3 retrasa la llegada al bus ch11: la toma ch2 -> ch11 pasa de 100 a 500 y la línea de
    // toma de ch2.trim crece (256 -> 1024 muestras). La toma ch2 -> ch10 no cambia: el bus ch10 sigue bit a bit, como
    // con una línea por conexión. El bus ch11 se funde sin clic.
    GraphHost reference(64, 3, 5);
    GraphHost changed(64, 3, 5);
    for (GraphHost* host : {&reference, &changed})
    {
        addBusPlugins(*host);
        REQUIRE(host->commitRack(busLayout(false)).ok());
        host->start();
    }
    const InputFn x = threeTones();
    reference.render(20, x);
    changed.render(20, x);
    const graph_detail::DelayLine* before =
        changed.graph.committer().delayLines().findConnection(trimNode(2), NodeId{}, kMain);
    REQUIRE(before != nullptr);
    CHECK(before->capacity() == 256);
    REQUIRE(changed.commitRack(busLayout(true)).ok());
    const auto k = static_cast<std::size_t>(changed.position());
    const graph_detail::DelayLine* after =
        changed.graph.committer().delayLines().findConnection(trimNode(2), NodeId{}, kMain);
    REQUIRE(after != nullptr);
    CHECK(after != before);
    CHECK(after->capacity() == 1024);
    CHECK(delayMap(changed.graph.latencyReport()).at("nd4->ch11.in") == 500);
    reference.render(40, x);
    changed.render(40, x);

    CHECK(changed.out(4) == reference.out(4)); // bus ch10: bit a bit
    CHECK(changed.out(1) == reference.out(1));
    CHECK(changed.out(2) == reference.out(2));
    // Bus ch11: fundido de salida en k, de entrada en k+1 y las tomas más largas que el historial copiado entran por
    // la rampa del borde. La pendiente no supera la de la referencia más A/N (A = 0,3 por cada uno de los 3 envíos).
    constexpr float kA = 0.9f;
    CHECK(maxStep(changed.out(5), k - 64) <= maxStep(reference.out(5), k - 64) + kA / 64.0f + 1e-6f);
}

TEST_CASE("taps: copyHistoryFrom keeps the reads of the smaller line", "[graph][taps]")
{
    graph_detail::DelayLine small(2, 256);
    graph_detail::DelayLine big(2, 1024);
    std::vector<float> left(64);
    std::vector<float> right(64);
    const float* src[2] = {left.data(), right.data()};
    std::int64_t n = 0;
    for (int block = 0; block < 10; ++block)
    {
        for (int i = 0; i < 64; ++i, ++n)
        {
            left[static_cast<std::size_t>(i)] = static_cast<float>(n + 1);
            right[static_cast<std::size_t>(i)] = -static_cast<float>(n + 1);
        }
        small.write(src, 64);
    }
    // Posiciones escritas: [0, 640) con valor posición + 1. Se copian las 256 últimas, [384, 640), y la rampa cubre
    // [384, 448). Como en el audio, el plan nuevo escribe su bloque, [640, 704), antes de leer.
    big.copyHistoryFrom(small, 64);
    for (int i = 0; i < 64; ++i, ++n)
    {
        left[static_cast<std::size_t>(i)] = static_cast<float>(n + 1);
        right[static_cast<std::size_t>(i)] = -static_cast<float>(n + 1);
    }
    small.write(src, 64);
    big.write(src, 64);
    std::vector<float> a(128);
    std::vector<float> b(128);
    float* dstA[2] = {a.data(), a.data() + 64};
    float* dstB[2] = {b.data(), b.data() + 64};
    for (int delay : {0, 1, 100, 192}) // hasta capacidad - bloque: lo que puede leer una toma que no cambió
    {
        small.read(dstA, 64, delay);
        big.read(dstB, 64, delay);
        CHECK(a == b);
    }
    big.read(dstB, 64, 256); // ventana [384, 448): la rampa, de 0 a 63/64
    for (int r = 0; r < 64; ++r)
    {
        const float expected = static_cast<float>(384 + r + 1) * static_cast<float>(r) / 64.0f;
        CHECK(b[static_cast<std::size_t>(r)] == expected);
        CHECK(b[static_cast<std::size_t>(64 + r)] == -expected);
    }
    big.read(dstB, 64, 320); // ventana [320, 384): no se copió
    CHECK(std::all_of(b.begin(), b.end(), [](float s) { return s == 0.0f; }));
}
