// WS-050 (a): botón de pánico en el grafo (AudioGraph::setPanic). Todos los plugins pasan al seco retrasado con la
// rampa de bypass existente (5 ms, kPanicRampMs) y los envíos a bus se silencian; el PDC no cambia, no se asigna en el
// audio, los controles propios y los recalls se aplican "por debajo" y el pánico sobrevive a commits y a
// prepareToRender(). Fakes de retardo puro con ganancia y DeviceBlock sintéticos, sin dispositivo. Nombres ASCII.
// WS-050 (c): el seco se toma en la entrada de cada canal y se cruza en su pre (una sola vez, por muchas ramas que
// tenga), retrasado la ruta más larga; los tests "ws050c" cubren ramas, alineación, buses, canales sin plugins,
// asignaciones, recompilación con el pánico activo y la memoria de la línea del seco.

#include "../plugins/AllocationCounter.h"
#include "GraphHost.h"
#include "graph/HostControls.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;
using Catch::Approx;

namespace
{
float dcHalf(int, std::int64_t)
{
    return 0.5f;
}

int panicRamp48k()
{
    return graph_detail::panicRampSamples(48000.0);
}
} // namespace

TEST_CASE("ws050 panic crossfades every plugin to dry without a click", "[ws050][graph][panic]")
{
    // pl1: latencia 64 y polaridad invertida (procesado = -x retrasado 64, seco = +x retrasado 64): el peor caso, una
    // diferencia de hasta 1,0 entre los dos caminos.
    GraphHost host(64, 1, 1);
    FakePlugin& pl1 = host.addPlugin(1, 1, lat(64, -1.0f));
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    host.start();
    const InputFn input = dcWithSlowSine();
    host.render(16, input);
    const auto onAt = static_cast<std::size_t>(host.position());
    const float natural = maxStep(host.out(1), 256, onAt); // derivada propia de la señal, sin cambios

    host.graph.setPanic(true);
    CHECK(host.graph.panic());
    host.render(16, input);
    const auto offAt = static_cast<std::size_t>(host.position());
    host.graph.setPanic(false);
    host.render(16, input);
    const auto& out = host.out(1);
    const auto& in = host.in(1);

    // Tras la rampa, la salida es exactamente el seco retrasado 64 (PDC intacto) y process() siguió llamándose.
    const auto ramp = static_cast<std::size_t>(panicRamp48k());
    REQUIRE(ramp == 240u);
    float dryError = 0.0f;
    for (std::size_t t = onAt + ramp; t < offAt; ++t)
        dryError = std::max(dryError, std::fabs(out[t] - in[t - 64]));
    CHECK(dryError < 1e-6f);
    float wetError = 0.0f;
    for (std::size_t t = offAt + ramp; t < out.size(); ++t)
        wetError = std::max(wetError, std::fabs(out[t] + in[t - 64]));
    CHECK(wetError < 1e-6f);
    CHECK(pl1.processCount() == 48);

    // Discontinuidad: derivada máxima con la rampa frente al salto que daría un cambio duro en el mismo punto.
    const float withRamp = std::max(maxStep(out, onAt, onAt + ramp + 2), maxStep(out, offAt, offAt + ramp + 2));
    float jump = 0.0f; // |seco - procesado| = 2|x| en la ventana del cambio: el clic de un cambio duro ahí
    for (std::size_t begin : {onAt, offAt})
        for (std::size_t t = begin; t <= begin + ramp; ++t)
            jump = std::max(jump, std::fabs(in[t - 64] - (-in[t - 64])));
    const float bound = natural + jump / static_cast<float>(ramp) + 1e-4f;
    std::printf(
        "WS-050 discontinuidad (derivada maxima por muestra, 48 kHz, bloque 64, seco vs procesado invertido)\n");
    std::printf("  senal sin cambios:      %.6f\n", static_cast<double>(natural));
    std::printf("  sin rampa (cambio duro): %.6f\n", static_cast<double>(jump));
    std::printf("  con rampa de %d ms:      %.6f  (cota natural + salto/%zu = %.6f)\n", graph_detail::kPanicRampMs,
                static_cast<double>(withRamp), ramp, static_cast<double>(bound));
    CHECK(jump > 0.5f);
    CHECK(withRamp <= bound);
    CHECK(withRamp < jump / 50.0f);
}

TEST_CASE("ws050 panic keeps PDC: impulses stay aligned with and without panic", "[ws050][graph][panic][pdc]")
{
    // ch1: in1 -> pl1 (latencia 64, ganancia -1) -> out 1. ch2: in2 -> out 1 (el PDC le añade 64). Sin pánico se
    // anulan; con pánico suman 2,0 en la misma muestra: el seco lleva la misma latencia que el procesado.
    GraphHost host(64, 2, 1);
    host.addPlugin(1, 1, lat(64, -1.0f));
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1}), linearChannel(2, {2}, {1}, {})}}).ok());
    host.start();
    const auto generation = host.graph.committer().generation();
    host.render(8, {});

    const std::int64_t before = host.position() + 10;
    host.render(8, impulseAtSample(before));
    CHECK(nonZeroFrom(host.out(1), 0).empty());

    host.graph.setPanic(true);
    host.render(8, {}); // más que la rampa
    const std::int64_t during = host.position() + 21;
    const auto from = static_cast<std::size_t>(host.position());
    host.render(8, impulseAtSample(during));
    CHECK(nonZeroFrom(host.out(1), from) == std::map<std::int64_t, float>{{during + 64, 2.0f}});

    host.graph.setPanic(false);
    host.render(8, {});
    const std::int64_t after = host.position() + 3;
    const auto from2 = static_cast<std::size_t>(host.position());
    host.render(8, impulseAtSample(after));
    CHECK(nonZeroFrom(host.out(1), from2).empty());
    CHECK(host.graph.committer().generation() == generation); // un control: sin recompilar
    CHECK(host.graph.transitionBlocks() == 0);
}

TEST_CASE("ws050 panic does not allocate during 1000 toggles", "[ws050][graph][panic][rt]")
{
    constexpr int kBlock = 64;
    constexpr int kChannels = 8;
    GraphHost host(kBlock, kChannels, kChannels + 2);
    RackLayout rack;
    for (std::uint32_t c = 1; c <= kChannels; ++c)
    {
        host.addPlugin(c, 1, lat(c % 2 == 0 ? 0 : 32 * static_cast<int>(c), -1.0f));
        ChannelStrip strip = linearChannel(c, {static_cast<int>(c)}, {static_cast<int>(c)}, {c});
        strip.sends = {sendToBus(c, kChannels + 1)};
        rack.channels.push_back(strip);
    }
    host.addPlugin(100, 2, lat(16));
    rack.channels.push_back(busChannel(kChannels + 1, 2, {kChannels + 1, kChannels + 2}, {100}));
    REQUIRE(host.commitRack(rack).ok());
    host.start();

    std::vector<std::vector<float>> ins(kChannels, std::vector<float>(kBlock));
    std::vector<std::vector<float>> outs(kChannels + 2, std::vector<float>(kBlock, 0.0f));
    std::vector<const float*> inPtrs;
    std::vector<float*> outPtrs;
    for (std::size_t c = 0; c < ins.size(); ++c)
    {
        for (int i = 0; i < kBlock; ++i)
            ins[c][static_cast<std::size_t>(i)] = 0.25f * std::sin(0.05f * static_cast<float>(i + 7 * c));
        inPtrs.push_back(ins[c].data());
    }
    for (auto& v : outs)
        outPtrs.push_back(v.data());

    // Un cambio por bloque en el mismo hilo, para que el audio vea cada conmutación (setPanic con el callback en
    // marcha sólo publica el bit). El contador cubre las dos cosas.
    std::uint64_t allocations = 0;
    std::uint64_t deallocations = 0;
    bool finite = true;
    {
        const ScopedAllocationCounter counter;
        for (int b = 0; b < 1000; ++b)
        {
            host.graph.setPanic(b % 2 == 0);
            for (float* out : outPtrs)
                std::fill_n(out, kBlock, 0.0f);
            const DeviceBlock device{
                inPtrs.data(), kChannels, outPtrs.data(), kChannels + 2, kBlock, static_cast<std::uint64_t>(b), 0};
            host.graph.render(device);
            finite = finite && std::isfinite(outPtrs[0][kBlock - 1]) && std::isfinite(outPtrs[kChannels][0]);
        }
        allocations = counter.allocations();
        deallocations = counter.deallocations();
    }
    CHECK(allocations == 0);
    CHECK(deallocations == 0);
    CHECK(finite);
    CHECK(host.graph.transitionBlocks() == 0);
    CHECK(host.graph.oversizeBlocks() == 0);
}

TEST_CASE("ws050 snapshot recall during panic applies underneath and keeps panic", "[ws050][graph][panic][recall]")
{
    // pl1 invierte la polaridad: procesado = -x, seco = +x (latencia 0).
    GraphHost host(64, 1, 1);
    FakePlugin& pl1 = host.addPlugin(1, 1, lat(0, -1.0f));
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    host.start();
    host.render(4, dcHalf);
    CHECK(host.out(1).back() == -0.5f);

    host.graph.setPanic(true);
    host.render(8, dcHalf);
    CHECK(host.out(1).back() == 0.5f);

    auto plan = std::make_unique<RecallPlan>();
    plan->params.push_back({PluginId{1}, {ParamEvent{ParamIndex{0}, 0.3f, 0}}});
    plan->channels = {{ChannelId{1}, -6.0206f, false}};
    plan->plugins = {{PluginId{1}, false}};
    host.graph.submitRecall(std::move(plan));
    host.render(12, dcHalf);
    CHECK(host.graph.recallsApplied() == 1);
    CHECK(pl1.recallEventCount() == 1);                      // los parámetros del recall llegan al plugin igual
    CHECK(host.graph.panic());                               // el recall no quita el pánico
    CHECK(host.out(1).back() == Approx(0.25f).margin(1e-5)); // trim del recall aplicado, plugin aún en seco
    CHECK_FALSE(host.graph.controls().plugins[0].bypass);    // vista de main: el bypass propio del recall

    host.graph.setPanic(false);
    host.render(12, dcHalf);
    CHECK(host.out(1).back() == Approx(-0.25f).margin(1e-5)); // al salir suena el estado recuperado
}

TEST_CASE("ws050 own bypass changed during panic is remembered and applied on exit", "[ws050][graph][panic]")
{
    GraphHost host(64, 2, 2);
    host.addPlugin(1, 1, lat(32, -1.0f));
    host.addPlugin(2, 1, lat(0, -1.0f));
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1}), linearChannel(2, {2}, {2}, {2})}}).ok());
    host.start();
    host.render(4, dcHalf);
    CHECK(host.out(1).back() == -0.5f);
    CHECK(host.out(2).back() == -0.5f);

    host.graph.setPanic(true);
    host.render(8, dcHalf);
    host.graph.setPluginControl({PluginId{1}, true}); // bypass propio durante el pánico: se aplica sin oírse (c)
    host.render(8, dcHalf);
    CHECK(host.out(1).back() == 0.5f);
    CHECK(host.out(2).back() == 0.5f);
    CHECK(host.graph.controls().plugins[0].bypass);

    host.graph.setPanic(false);
    host.render(8, dcHalf);
    CHECK(host.out(1).back() == 0.5f);  // pl1 sigue en seco: su bypass propio
    CHECK(host.out(2).back() == -0.5f); // pl2 vuelve al procesado

    host.graph.setPluginControl({PluginId{1}, false});
    host.render(12, dcHalf); // rampa de host de 10 ms
    CHECK(host.out(1).back() == -0.5f);
}

TEST_CASE("ws050 panic mutes bus sends and keeps sidechain keys", "[ws050][graph][panic][sends]")
{
    // ch1 (in1 -> out1) envía post-fader al bus ch2 (-> out2) y a la key de pl3 (ch3: in1 -> pl3 -> out3).
    GraphHost host(64, 1, 3);
    FakePlugin::Config keyed = lat(0, -1.0f);
    keyed.sidechainChannels = 1;
    FakePlugin& pl3 = host.addPlugin(3, 1, keyed);
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {});
    ch1.sends = {sendToBus(1, 2), sendToKey(2, 3)};
    REQUIRE(host.commitRack({{ch1, busChannel(2, 1, {2}, {}), linearChannel(3, {1}, {3}, {3})}}).ok());

    // Con el callback parado el pánico se aplica en el acto: el primer bloque ya sale en su destino.
    host.graph.setPanic(true);
    host.start();
    host.render(12, dcHalf);
    CHECK(host.out(1).back() == 0.5f);          // trim y patch siguen
    CHECK(host.out(2).back() == 0.0f);          // envío a bus en silencio
    CHECK(host.out(3).back() == 0.5f);          // pl3 en seco
    CHECK(pl3.sidechainPeak() == Approx(0.5f)); // la key sigue llegando (estado del detector para la vuelta)

    host.graph.setPanic(false);
    host.render(12, dcHalf);
    CHECK(host.out(2).back() == 0.5f);
    CHECK(host.out(3).back() == -0.5f);

    // Un nivel de envío movido durante el pánico se aplica al salir.
    host.graph.setPanic(true);
    host.render(12, dcHalf);
    host.graph.setSendControl({ndNode(1), -6.0206f, false});
    host.render(12, dcHalf);
    CHECK(host.out(2).back() == 0.0f);
    host.graph.setPanic(false);
    host.render(12, dcHalf);
    CHECK(host.out(2).back() == Approx(0.25f).margin(1e-5));
}

TEST_CASE("ws050 panic survives commits and device restarts", "[ws050][graph][panic]")
{
    GraphHost host(64, 1, 1);
    host.addPlugin(1, 1, lat(0, -1.0f));
    host.addPlugin(2, 1, lat(16, 0.25f));
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    host.start();
    host.graph.setPanic(true);
    host.render(8, dcHalf);
    CHECK(host.out(1).back() == 0.5f);

    // Un plugin insertado durante el pánico no se oye: el canal sigue en su seco (el retardo del seco pasa de 0 a 16,
    // con la transición fundida).
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1, 2})}}).ok());
    host.render(12, dcHalf);
    CHECK(host.graph.panic());
    CHECK(host.out(1).back() == 0.5f);

    // Reabrir el dispositivo (prepareToRender) no lo quita.
    host.start(128);
    host.render(8, dcHalf);
    CHECK(host.graph.panic());
    CHECK(host.out(1).back() == 0.5f);

    host.graph.setPanic(false);
    host.render(8, dcHalf);
    CHECK(host.out(1).back() == Approx(-0.125f).margin(1e-6)); // -1 * 0,25 * 0,5
}

TEST_CASE("ws050 parallel dry branch gives the input once during panic", "[ws050][ws050c][graph][panic]")
{
    // Actualizado en (c): en (a) cada plugin pasaba a seco y la rama seca más la procesada (que se anulaban) sumaban
    // dos veces la entrada (1,0 = +6 dB). Ahora el pre del canal cruza hacia la entrada, una sola vez.
    GraphHost host(64, 1, 1);
    host.addPlugin(1, 1, lat(0, -1.0f));
    REQUIRE(host.commitRack({{parallelChannel(1, 1, 1, {1}, 1, true)}}).ok());
    host.start();
    host.render(4, dcHalf);
    CHECK(host.out(1).back() == 0.0f);
    host.graph.setPanic(true);
    host.render(8, dcHalf);
    CHECK(host.out(1).back() == 0.5f);
    host.graph.setPanic(false);
    host.render(8, dcHalf);
    CHECK(host.out(1).back() == 0.0f);
}

// --- WS-050 (c): pánico en la entrada del canal
// -----------------------------------------------------------------------

namespace
{
/// Canal libre mono: in -> pl<a> -> nd<sum>; in -> pl<b> -> nd<send> (Send interno) -> nd<sum>; nd<sum> -> pre.
ChannelStrip branchWithSend(std::uint32_t id, std::uint32_t a, std::uint32_t b, std::uint32_t sum, std::uint32_t send)
{
    ChannelStrip strip = linearChannel(id, {static_cast<int>(id)}, {static_cast<int>(id)}, {a, b});
    strip.nodes = {{ndNode(sum), NodeKind::Sum, 0, {}, 1, ChannelId{id}},
                   {ndNode(send), NodeKind::Send, 0, {}, 1, ChannelId{id}}};
    strip.routing = {{inNode(id), plNode(a), InputPort::Main},     {plNode(a), ndNode(sum), InputPort::Main},
                     {inNode(id), plNode(b), InputPort::Main},     {plNode(b), ndNode(send), InputPort::Main},
                     {ndNode(send), ndNode(sum), InputPort::Main}, {ndNode(sum), preNode(id), InputPort::Main}};
    return strip;
}

/// Máximo de |out[t] - gain * in[t - delay]| en [begin, end).
float maxError(const std::vector<float>& out, const std::vector<float>& in, std::size_t begin, std::size_t end,
               std::size_t delay, float gain)
{
    float error = 0.0f;
    for (std::size_t t = begin; t < end; ++t)
        error = std::max(error, std::fabs(out[t] - gain * in[t - delay]));
    return error;
}

/// Muestras de [begin, end) en las que out[t] no es bit a bit in[t - delay].
std::size_t inexact(const std::vector<float>& out, const std::vector<float>& in, std::size_t begin, std::size_t end,
                    std::size_t delay)
{
    std::size_t count = 0;
    for (std::size_t t = begin; t < end; ++t)
        count += out[t] != in[t - delay] ? 1u : 0u;
    return count;
}

const graph_detail::DelayLine* panicLine(GraphHost& host, std::uint32_t channel)
{
    return host.graph.panicLines().findConnection(inNode(channel), preNode(channel), InputPort::Main);
}
} // namespace

TEST_CASE("ws050c two equal parallel branches give the input exactly once during panic",
          "[ws050][ws050c][graph][panic]")
{
    // ch1: in -> pl1 (latencia 32) -> nd1 <- pl2 (latencia 32) <- in; nd1 -> pre. Sin pánico la salida es 2x retrasado
    // 32; con pánico, x retrasado 32 bit a bit (el seco se copia de su línea), no 2x como en (a).
    GraphHost host(64, 1, 1);
    host.addPlugin(1, 1, lat(32));
    host.addPlugin(2, 1, lat(32));
    REQUIRE(host.commitRack({{parallelChannel(1, 1, 1, {1, 2}, 1, false)}}).ok());
    host.start();
    const auto generation = host.graph.committer().generation();
    const InputFn input = dcWithSlowSine();
    host.render(8, input);
    const auto onAt = static_cast<std::size_t>(host.position());
    host.graph.setPanic(true);
    host.render(16, input);
    const auto offAt = static_cast<std::size_t>(host.position());
    host.graph.setPanic(false);
    host.render(16, input);
    const auto& out = host.out(1);
    const auto& in = host.in(1);
    const auto ramp = static_cast<std::size_t>(panicRamp48k());

    const float normal = maxError(out, in, 256, onAt, 32, 2.0f);
    const float during = maxError(out, in, onAt + ramp, offAt, 32, 1.0f);
    const float doubled = maxError(out, in, onAt + ramp, offAt, 32, 2.0f); // lo que daba (a)
    const float after = maxError(out, in, offAt + ramp, out.size(), 32, 2.0f);
    std::printf("WS-050 (c) suma con dos ramas iguales (latencia 32, 48 kHz, bloque 64)\n");
    std::printf("  sin panico  max|salida - 2x| = %.9f\n", static_cast<double>(normal));
    std::printf("  con panico  max|salida - x|  = %.9f  (muestras no exactas: %zu de %zu)\n",
                static_cast<double>(during), inexact(out, in, onAt + ramp, offAt, 32), offAt - onAt - ramp);
    std::printf("  con panico  max|salida - 2x| = %.6f  (semantica de (a): la suma recibia 2x)\n",
                static_cast<double>(doubled));
    std::printf("  al salir    max|salida - 2x| = %.9f\n", static_cast<double>(after));
    CHECK(normal < 1e-6f);
    CHECK(inexact(out, in, onAt + ramp, offAt, 32) == 0);
    CHECK(doubled > 0.25f);
    CHECK(after < 1e-6f);

    // Sin recompilar, una línea del seco de 32 + 64 -> 128 muestras.
    CHECK(host.graph.committer().generation() == generation);
    CHECK(host.graph.transitionBlocks() == 0);
    REQUIRE(panicLine(host, 1) != nullptr);
    CHECK(panicLine(host, 1)->capacity() == 128);
    CHECK(host.graph.panicLines().lineCount() == 1);
    CHECK(host.graph.panicBlockCount() == 1);
}

TEST_CASE("ws050c impulse stays aligned with branches of different latency", "[ws050][ws050c][graph][panic][pdc]")
{
    // ch1: in1 -> pl1 (64, x0,5) y pl2 (16, x0,25) -> nd1 -> pre (el PDC retrasa 48 la rama de pl2); ch2: in2 -> out1
    // sin plugins (el PDC le añade 64 en trim -> salida). Sin pánico: 0,75 + 1 en la muestra +64. Con pánico: 1 + 1 en
    // la misma muestra (el seco de ch1 va retrasado la ruta más larga, 64) y ch2 no cambia.
    GraphHost host(64, 2, 1);
    host.addPlugin(1, 1, lat(64, 0.5f));
    host.addPlugin(2, 1, lat(16, 0.25f));
    REQUIRE(host.commitRack({{parallelChannel(1, 1, 1, {1, 2}, 1, false), linearChannel(2, {2}, {1}, {})}}).ok());
    host.start();
    host.render(8, {});

    const std::int64_t before = host.position() + 10;
    auto from = static_cast<std::size_t>(host.position());
    host.render(8, impulseAtSample(before));
    CHECK(nonZeroFrom(host.out(1), from) == std::map<std::int64_t, float>{{before + 64, 1.75f}});

    host.graph.setPanic(true);
    host.render(8, {});
    const std::int64_t during = host.position() + 21;
    from = static_cast<std::size_t>(host.position());
    host.render(8, impulseAtSample(during));
    CHECK(nonZeroFrom(host.out(1), from) == std::map<std::int64_t, float>{{during + 64, 2.0f}});

    host.graph.setPanic(false);
    host.render(8, {});
    const std::int64_t after = host.position() + 3;
    from = static_cast<std::size_t>(host.position());
    host.render(8, impulseAtSample(after));
    CHECK(nonZeroFrom(host.out(1), from) == std::map<std::int64_t, float>{{after + 64, 1.75f}});

    REQUIRE(panicLine(host, 1) != nullptr);
    CHECK(panicLine(host, 1)->capacity() == 128); // 64 + 64
    CHECK(panicLine(host, 2) == nullptr);         // ch2 sin plugins: sin cruce
    CHECK(host.graph.panicLines().lineCount() == 1);
    CHECK(host.graph.transitionBlocks() == 0);
}

TEST_CASE("ws050c bus with plugins goes silent, keys keep flowing", "[ws050][ws050c][graph][panic][sends]")
{
    // ch1: in1 -> pl1 (0, -1) -> out1, envía post-fader al bus ch2 (pl2, latencia 16, -> out2) y a la key de pl3 (ch3:
    // in1 -> pl3 -> out3). Con pánico ch1 y ch3 dan su entrada una vez; el bus queda en silencio (su entrada es su seco
    // y el envío a bus se silencia); la key sigue llegando a pl3.
    GraphHost host(64, 1, 3);
    host.addPlugin(1, 1, lat(0, -1.0f));
    host.addPlugin(2, 1, lat(16));
    FakePlugin::Config keyed = lat(0, -1.0f);
    keyed.sidechainChannels = 1;
    FakePlugin& pl3 = host.addPlugin(3, 1, keyed);
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1});
    ch1.sends = {sendToBus(1, 2), sendToKey(2, 3)};
    REQUIRE(host.commitRack({{ch1, busChannel(2, 1, {2}, {2}), linearChannel(3, {1}, {3}, {3})}}).ok());
    host.start();
    host.render(12, dcHalf);
    CHECK(host.out(1).back() == -0.5f);
    CHECK(host.out(2).back() == -0.5f);
    CHECK(host.out(3).back() == -0.5f);
    CHECK(host.graph.panicLines().lineCount() == 3); // ch1, el bus ch2 (su entrada es un Sum) y ch3
    CHECK(host.graph.panicBlockCount() == 3);

    host.graph.setPanic(true);
    host.render(12, dcHalf);
    CHECK(host.out(1).back() == 0.5f);
    CHECK(host.out(2).back() == 0.0f);
    CHECK(host.out(3).back() == 0.5f);
    const int processed = pl3.processCount();
    host.render(4, dcHalf);
    CHECK(pl3.processCount() == processed + 4); // pl3 sigue procesando con su key detrás del cruce
    CHECK(pl3.sidechainPeak() == Approx(0.5f));

    host.graph.setPanic(false);
    host.render(12, dcHalf);
    CHECK(host.out(1).back() == -0.5f);
    CHECK(host.out(2).back() == -0.5f);
    CHECK(host.out(3).back() == -0.5f);
}

TEST_CASE("ws050c channels without plugins are bit exact with panic", "[ws050][ws050c][graph][panic]")
{
    // ch1 lineal sin plugins y ch3 libre sin plugins (routing in -> pre) suman en out1; ch2 lleva pl1 y sale por out2.
    // Con el pánico conmutando, out1 es bit a bit igual que sin pánico y sólo ch2 tiene cruce y línea.
    GraphHost host(64, 3, 2);
    GraphHost reference(64, 3, 2);
    const ChannelStrip ch3 = toFreeForm(linearChannel(3, {3}, {1}, {}));
    REQUIRE_FALSE(ch3.routing.empty());
    for (GraphHost* h : {&host, &reference})
    {
        h->addPlugin(1, 1, lat(32, -1.0f));
        REQUIRE(h->commitRack({{linearChannel(1, {1}, {1}, {}), linearChannel(2, {2}, {2}, {1}), ch3}}).ok());
        h->start();
    }
    const InputFn x = sine(997.0, 0.5f);
    for (int b = 0; b < 40; ++b)
    {
        if (b % 5 == 0)
            host.graph.setPanic(b % 10 == 0);
        host.render(1, x);
        reference.render(1, x);
    }
    CHECK(host.out(1) == reference.out(1));
    CHECK(host.out(2) != reference.out(2)); // el pánico sí actuó en ch2
    CHECK(host.graph.panicLines().lineCount() == 1);
    CHECK(host.graph.panicBlockCount() == 1);
    CHECK(panicLine(host, 1) == nullptr);
    CHECK(panicLine(host, 3) == nullptr);
}

TEST_CASE("ws050c parallel channels do not allocate during 1000 panic toggles", "[ws050][ws050c][graph][panic][rt]")
{
    constexpr int kBlock = 64;
    constexpr int kChannels = 4;
    GraphHost host(kBlock, kChannels, kChannels + 1);
    RackLayout rack;
    for (std::uint32_t c = 1; c <= kChannels; ++c)
    {
        host.addPlugin(2 * c - 1, 1, lat(16 * static_cast<int>(c), -1.0f));
        host.addPlugin(2 * c, 1, lat(0, 0.5f));
        ChannelStrip strip = parallelChannel(c, static_cast<int>(c), static_cast<int>(c), {2 * c - 1, 2 * c}, c, true);
        strip.sends = {sendToBus(10 + c, kChannels + 1)};
        rack.channels.push_back(strip);
    }
    host.addPlugin(100, 1, lat(8));
    rack.channels.push_back(busChannel(kChannels + 1, 1, {kChannels + 1}, {100}));
    REQUIRE(host.commitRack(rack).ok());
    host.start();
    CHECK(host.graph.panicLines().lineCount() == kChannels + 1);

    std::vector<std::vector<float>> ins(kChannels, std::vector<float>(kBlock));
    std::vector<std::vector<float>> outs(kChannels + 1, std::vector<float>(kBlock, 0.0f));
    std::vector<const float*> inPtrs;
    std::vector<float*> outPtrs;
    for (std::size_t c = 0; c < ins.size(); ++c)
    {
        for (int i = 0; i < kBlock; ++i)
            ins[c][static_cast<std::size_t>(i)] = 0.25f * std::sin(0.05f * static_cast<float>(i + 7 * c));
        inPtrs.push_back(ins[c].data());
    }
    for (auto& v : outs)
        outPtrs.push_back(v.data());

    std::uint64_t allocations = 0;
    std::uint64_t deallocations = 0;
    bool finite = true;
    {
        const ScopedAllocationCounter counter;
        for (int b = 0; b < 1000; ++b)
        {
            host.graph.setPanic(b % 2 == 0);
            for (float* out : outPtrs)
                std::fill_n(out, kBlock, 0.0f);
            const DeviceBlock device{
                inPtrs.data(), kChannels, outPtrs.data(), kChannels + 1, kBlock, static_cast<std::uint64_t>(b), 0};
            host.graph.render(device);
            for (float* out : outPtrs)
                finite = finite && std::isfinite(out[0]) && std::isfinite(out[kBlock - 1]);
        }
        allocations = counter.allocations();
        deallocations = counter.deallocations();
    }
    CHECK(allocations == 0);
    CHECK(deallocations == 0);
    CHECK(finite);
    CHECK(host.graph.transitionBlocks() == 0);
}

TEST_CASE("ws050c channel crossfade has no click with branches and an internal send", "[ws050][ws050c][graph][panic]")
{
    // ch1: in -> pl1 (latencia 64, -1) -> nd1; in -> pl2 (latencia 16, 0,5) -> nd2 (Send interno) -> nd1 -> pre.
    // Procesado = -0,5 x retrasado 64 y seco = +x retrasado 64: diferencia de 1,5 |x|. Una sola rampa, la del cruce: ni
    // los plugins ni el Send interno cambian por su cuenta, así que la derivada cabe en la cota de una rampa de 5 ms.
    GraphHost host(64, 1, 1);
    host.addPlugin(1, 1, lat(64, -1.0f));
    host.addPlugin(2, 1, lat(16, 0.5f));
    REQUIRE(host.commitRack({{branchWithSend(1, 1, 2, 1, 2)}}).ok());
    host.start();
    const InputFn input = dcWithSlowSine();
    host.render(16, input);
    const auto onAt = static_cast<std::size_t>(host.position());
    host.graph.setPanic(true);
    host.render(16, input);
    const auto offAt = static_cast<std::size_t>(host.position());
    host.graph.setPanic(false);
    host.render(16, input);
    const auto& out = host.out(1);
    const auto& in = host.in(1);
    const auto ramp = static_cast<std::size_t>(panicRamp48k());

    CHECK(maxError(out, in, 256, onAt, 64, -0.5f) < 1e-6f);
    CHECK(inexact(out, in, onAt + ramp, offAt, 64) == 0);
    CHECK(maxError(out, in, offAt + ramp, out.size(), 64, -0.5f) < 1e-6f);

    const float natural = maxStep(in, 256, out.size()); // derivada propia de la entrada (la del seco)
    const float withRamp = std::max(maxStep(out, onAt, onAt + ramp + 2), maxStep(out, offAt, offAt + ramp + 2));
    float jump = 0.0f; // |seco - procesado| = 1,5 |x| en la ventana del cambio: el clic de un cambio duro ahí
    for (std::size_t begin : {onAt, offAt})
        for (std::size_t t = begin; t <= begin + ramp; ++t)
            jump = std::max(jump, 1.5f * std::fabs(in[t - 64]));
    const float bound = natural + jump / static_cast<float>(ramp) + 1e-4f;
    std::printf("WS-050 (c) discontinuidad del cruce en el pre (ramas de latencia 64 y 16 con Send interno, 48 kHz, "
                "bloque 64)\n");
    std::printf("  senal sin cambios:       %.6f\n", static_cast<double>(natural));
    std::printf("  sin rampa (cambio duro): %.6f\n", static_cast<double>(jump));
    std::printf("  con rampa de %d ms:       %.6f  (cota natural + salto/%zu = %.6f)\n", graph_detail::kPanicRampMs,
                static_cast<double>(withRamp), ramp, static_cast<double>(bound));
    CHECK(jump > 0.5f);
    CHECK(withRamp <= bound);
    CHECK(withRamp < jump / 50.0f);
}

TEST_CASE("ws050c latency jump during panic recompiles without a click", "[ws050][ws050c][graph][panic][latency]")
{
    // Pánico activo y pl1 dispara su latencia de 16 a 1000 (el caso del técnico): tras la espera se recompila, el seco
    // pasa de 16 a 1000 muestras de retardo y su línea crece (128 -> 2048) heredando el historial. Las salidas del pre
    // se funden en los dos planes: sin clic, con el hueco que exige el retardo nuevo, y luego seco exacto retrasado
    // 1000. Al salir, el procesado llega alineado con ese retardo.
    GraphHost host(64, 1, 1);
    FakePlugin& pl1 = host.addPlugin(1, 1, lat(16, -1.0f, 2048));
    host.addPlugin(2, 1, lat(0, 0.5f));
    REQUIRE(host.commitRack({{parallelChannel(1, 1, 1, {1, 2}, 1, false)}}).ok());
    host.start();
    const InputFn input = dcWithSlowSine();
    host.render(8, input);
    host.graph.setPanic(true);
    host.render(16, input);
    const auto changeAt = static_cast<std::size_t>(host.position());
    const graph_detail::DelayLine* before = panicLine(host, 1);
    REQUIRE(before != nullptr);
    CHECK(before->capacity() == 128);

    pl1.setLatency(1000);
    host.render(1, input); // el mantenimiento ve la latencia nueva y empieza la espera
    host.advanceMs(kLatencySettleMs + 50);
    host.render(1, input); // recompila
    CHECK(host.graph.latencyRecompiles() == 1);
    host.render(40, input);
    CHECK(host.graph.panic());
    CHECK(host.graph.transitionBlocks() == 1);
    const graph_detail::DelayLine* after = panicLine(host, 1);
    REQUIRE(after != nullptr);
    CHECK(after != before);
    CHECK(after->capacity() == 2048);

    const auto& out = host.out(1);
    const auto& in = host.in(1);
    const auto end = static_cast<std::size_t>(host.position());
    const float natural = maxStep(in, 256, end);
    const float across = maxStep(out, changeAt, end);
    float level = 0.0f; // salto de un cambio duro: del seco al silencio de la línea nueva
    for (std::size_t t = 256; t < end; ++t)
        level = std::max(level, std::fabs(in[t]));
    const float bound = natural + level / 64.0f + 1e-4f; // fundido de 64 muestras (anexo I) y rampa de la copia
    std::printf("WS-050 (c) recompilacion con el panico activo (latencia de pl1 16 -> 1000, bloque 64)\n");
    std::printf("  salto sin fundido:        %.6f\n", static_cast<double>(level));
    std::printf("  derivada maxima medida:   %.6f  (cota %.6f)\n", static_cast<double>(across),
                static_cast<double>(bound));
    CHECK(across <= bound);
    CHECK(inexact(out, in, end - 512, end, 1000) == 0);

    host.graph.setPanic(false);
    host.render(16, input);
    const auto& out2 = host.out(1);
    const auto ramp = static_cast<std::size_t>(panicRamp48k());
    CHECK(maxError(out2, host.in(1), end + ramp, out2.size(), 1000, -0.5f) < 1e-6f);
}

TEST_CASE("ws050c input used only as a key is never made audible", "[ws050][ws050c][graph][panic]")
{
    // ch1: in1 sólo entra como key de pl1 (generador que emite 1,0) y pl1 -> pre. ch2: in1 -> pl2 (generador) -> pre.
    // Con pánico, ch2 da su entrada (0,5) y ch1 da silencio: su entrada no llega al pre por Main.
    GraphHost host(64, 1, 2);
    FakePlugin::Config keyed;
    keyed.generator = true;
    keyed.sidechainChannels = 1;
    host.addPlugin(1, 1, keyed);
    FakePlugin::Config generator;
    generator.generator = true;
    host.addPlugin(2, 1, generator);
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1});
    ch1.routing = {{inNode(1), plNode(1), InputPort::Sidechain}, {plNode(1), preNode(1), InputPort::Main}};
    REQUIRE(host.commitRack({{ch1, linearChannel(2, {1}, {2}, {2})}}).ok());
    host.start();
    host.render(8, dcHalf);
    CHECK(host.out(1).back() == 1.0f);
    CHECK(host.out(2).back() == 1.0f);

    host.graph.setPanic(true);
    host.render(8, dcHalf);
    CHECK(host.out(1).back() == 0.0f);
    CHECK(host.out(2).back() == 0.5f);
    CHECK(host.graph.panicBlockCount() == 2);
    CHECK(host.graph.panicLines().lineCount() == 1); // ch1 cruza hacia el silencio, sin línea
    CHECK(panicLine(host, 1) == nullptr);
}

TEST_CASE("ws050c panic line memory per channel", "[ws050][ws050c][graph][panic][measure]")
{
    // Memoria de la línea del seco de un canal estéreo con un plugin de latencia D: nextPow2(D + bloque) x 2 lanes x 4
    // B.
    struct Case
    {
        int block;
        int delay;
    };
    std::printf("WS-050 (c) memoria de la linea del seco por canal (estereo)\n");
    for (const Case c : {Case{64, 0}, Case{64, 64}, Case{256, 2048}, Case{512, 65536}})
    {
        GraphHost host(c.block, 2, 2);
        host.addPlugin(1, 2, lat(c.delay));
        REQUIRE(host.commitRack({{linearChannel(1, {1, 2}, {1, 2}, {1})}}).ok());
        host.start();
        const std::size_t expected =
            static_cast<std::size_t>(graph_detail::nextPowerOfTwo(static_cast<std::uint32_t>(c.delay + c.block))) * 2 *
            sizeof(float);
        CHECK(host.graph.panicLines().lineCount() == 1);
        CHECK(host.graph.panicLines().memoryBytes() == expected);
        std::printf("  bloque %4d  D = %5d  ->  %8zu B (%.1f KiB) + bloque de cruce %zu B\n", c.block, c.delay,
                    host.graph.panicLines().memoryBytes(),
                    static_cast<double>(host.graph.panicLines().memoryBytes()) / 1024.0,
                    sizeof(graph_detail::ChannelPanicBlock));
    }
}
