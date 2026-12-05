// WS-219 b1 · ADR-0018: «Escuchar entrada» en el grafo. Un interruptor por canal (ChannelPanicBlock::inputListen) que
// lleva el cruce del pánico de su pre hacia el seco de su entrada (con la ganancia de entrada, retrasado el PDC del
// canal hasta el pre) sin recompilar ni asignar, y lo devuelve a su cadena al soltar (WS-215 retiró la ganancia de
// salida de la cadena: ajustes mínimos en dos tests del anexo A). Una
// prueba por criterio de b1 y una por fila del anexo A del ADR (el solo de otro canal y el plugin ausente en forma
// lineal, que dependen del motor, van en core/tests/engine/Ws219HostTests.cpp). Fakes de retardo puro con ganancia y
// DeviceBlock sintéticos, sin dispositivo. Nombres de TEST_CASE en ASCII.

#include "../plugins/AllocationCounter.h"
#include "GraphHost.h"
#include "graph/GainRange.h"
#include "graph/HostControls.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <numbers>
#include <tuple>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;
using Catch::Approx;

namespace
{
/// 20·log10(2): duplica (+6 dB) o reduce a la mitad (−6 dB).
constexpr float kDouble = 6.0205999f;

/// Muestras del cruce (kPanicRampMs) a 48 kHz.
std::size_t panicRamp()
{
    return static_cast<std::size_t>(graph_detail::panicRampSamples(48000.0));
}

float dbToGain(float db)
{
    return static_cast<float>(std::pow(10.0, static_cast<double>(db) / 20.0));
}

InputFn constantInputs(std::vector<float> values)
{
    return [values](int channel, std::int64_t)
    {
        return channel >= 1 && channel <= static_cast<int>(values.size())
                   ? values[static_cast<std::size_t>(channel - 1)]
                   : 0.0f;
    };
}

/// Entrada 1: seno de 997 Hz a 0,5. Entrada 2: seno de 441 Hz a 0,3 con otra fase. El resto: seno de 220 Hz a 0,2.
InputFn twoSines()
{
    return [](int channel, std::int64_t sample)
    {
        const double t = static_cast<double>(sample) / 48000.0;
        if (channel == 1)
            return 0.5f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 997.0 * t));
        if (channel == 2)
            return 0.3f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 441.0 * t + 0.7));
        return 0.2f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 220.0 * t));
    };
}

/// Muestras de [begin, end) en las que `a` y `b` no son iguales bit a bit.
std::size_t mismatches(const std::vector<float>& a, const std::vector<float>& b, std::size_t begin, std::size_t end)
{
    std::size_t count = 0;
    for (std::size_t t = begin; t < end; ++t)
        count += a[t] != b[t] ? 1u : 0u;
    return count;
}

/// Muestras de [begin, end) en las que out[t] no es bit a bit gain · in[t − delay] (el seco de la entrada).
std::size_t dryMismatches(const std::vector<float>& out, const std::vector<float>& in, std::size_t begin,
                          std::size_t end, std::size_t delay, float gain = 1.0f)
{
    std::size_t count = 0;
    for (std::size_t t = begin; t < end; ++t)
        count += out[t] != in[t - delay] * gain ? 1u : 0u;
    return count;
}

using MeterIndex = std::tuple<MeterPoint, std::uint32_t, std::uint16_t>;

/// Lee todos los medidores (pone los picos a cero) y los indexa por (punto, dueño, lane).
std::map<MeterIndex, MeterReading> readAll(GraphHost& host)
{
    std::vector<MeterReading> readings(host.graph.meters().meterCount());
    const std::size_t count = host.graph.meters().readMeters(readings);
    std::map<MeterIndex, MeterReading> result;
    for (std::size_t i = 0; i < count; ++i)
        result[{readings[i].key.point, readings[i].key.owner, readings[i].key.lane}] = readings[i];
    return result;
}

float peakOf(const std::map<MeterIndex, MeterReading>& meters, MeterPoint point, std::uint32_t owner)
{
    const auto it = meters.find({point, owner, 0});
    return it == meters.end() ? -1.0f : it->second.peak;
}

void listen(GraphHost& host, std::uint32_t channel, bool on)
{
    host.graph.setInputListen(ChannelId{channel}, on);
}
} // namespace

// --- b1-CA1 · señal -------------------------------------------------------------------------------------------------

TEST_CASE("ws219 listen gives the input with its gain aligned and returns exactly", "[ws219b1][graph][listen]")
{
    // ch1: entrada 1 (+6 dB de entrada) -> pl1 (−12 dB, latencia 64) -> salida 1. ch2: entrada 2 -> pl2 (latencia 32,
    // polaridad invertida) -> salida 2. `reference` es el mismo grafo, con la misma entrada, sin escucha.
    const float pluginGain = dbToGain(-12.0f);
    const auto build = [pluginGain](GraphHost& h)
    {
        h.addPlugin(1, 1, lat(64, pluginGain));
        h.addPlugin(2, 1, lat(32, -1.0f));
        h.graph.setChannelStageControl({ChannelId{1}, 6.0f});
        REQUIRE(h.commitRack({{linearChannel(1, {1}, {1}, {1}), linearChannel(2, {2}, {2}, {2})}}).ok());
        h.start();
    };
    GraphHost host(64, 2, 2);
    GraphHost reference(64, 2, 2);
    build(host);
    build(reference);
    CHECK(host.graph.inputListenKind(ChannelId{1}) == InputListenKind::Dry);
    const auto generation = host.graph.committer().generation();
    const InputFn input = twoSines();
    const auto both = [&](int blocks)
    {
        host.render(blocks, input);
        reference.render(blocks, input);
    };

    both(8);
    const auto onAt = static_cast<std::size_t>(host.position());
    listen(host, 1, true);
    CHECK(host.graph.inputListen(ChannelId{1}));
    both(32);
    const auto offAt = static_cast<std::size_t>(host.position());
    listen(host, 1, false);
    both(32);
    const auto end = static_cast<std::size_t>(host.position());

    const auto& out = host.out(1);
    const auto& in = host.in(1);
    const float inputGain = graph_detail::stageLinearGain(6.0f);
    const std::size_t ramp = panicRamp();
    REQUIRE(ramp == 240u);
    // La rampa del cruce llega a 1 en su última muestra (onAt + ramp − 1): desde ahí, el seco exacto.
    const std::size_t before = mismatches(out, reference.out(1), 0, onAt);
    const std::size_t during = dryMismatches(out, in, onAt + ramp - 1, offAt, 64, inputGain);
    const std::size_t after = mismatches(out, reference.out(1), offAt + ramp - 1, end);
    const std::size_t other = mismatches(host.out(2), reference.out(2), 0, end);
    std::printf("WS-219 b1-CA1: ch1 +6 dB de entrada -> pl1 (-12 dB, latencia 64); ch2 -> pl2 (latencia 32, -1)\n");
    std::printf("  antes:     muestras distintas de la referencia          %zu de %zu\n", before, onAt);
    std::printf("  escucha:   muestras distintas de entrada x %.6f (-64)  %zu de %zu\n", static_cast<double>(inputGain),
                during, offAt - onAt - ramp + 1);
    std::printf("  al soltar: muestras distintas de la referencia          %zu de %zu\n", after,
                end - offAt - ramp + 1);
    std::printf("  ch2 entera: muestras distintas de la referencia         %zu de %zu\n", other, end);
    CHECK(before == 0);
    CHECK(during == 0);
    CHECK(after == 0);
    CHECK(other == 0);
    // En la escucha suena otra cosa que la cadena (la ganancia de pl1 es −12 dB).
    CHECK(mismatches(out, reference.out(1), onAt + ramp, offAt) == offAt - onAt - ramp);

    // Un control: sin recompilar ni transiciones; los plugins siguieron procesando.
    CHECK(host.graph.committer().generation() == generation);
    CHECK(host.graph.transitionBlocks() == 0);
    CHECK(host.plugin(1).processCount() == reference.plugin(1).processCount());
    CHECK_FALSE(host.graph.inputListen(ChannelId{1}));
}

// --- b1-CA2 · alineación y ramas ------------------------------------------------------------------------------------

TEST_CASE("ws219 impulse stays aligned with branches", "[ws219b1][graph][listen][pdc]")
{
    // Como «ws050c impulse stays aligned…»: ch1 libre con pl1 (64, ×0,5) y pl2 (16, ×0,25) en paralelo (el PDC retrasa
    // 48 la rama de pl2); ch2 sin plugins a la misma salida (el PDC le añade 64). Sin escucha: 0,75 + 1 en la muestra
    // +64. Escuchando ch1: 1 + 1 en la MISMA muestra (el seco de ch1 va retrasado la ruta más larga, 64). La escucha de
    // ch2 (sin cruce) no cambia nada.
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

    listen(host, 1, true);
    listen(host, 2, true);
    host.render(8, {}); // más que la rampa
    const std::int64_t during = host.position() + 21;
    from = static_cast<std::size_t>(host.position());
    host.render(8, impulseAtSample(during));
    CHECK(nonZeroFrom(host.out(1), from) == std::map<std::int64_t, float>{{during + 64, 2.0f}});

    listen(host, 1, false);
    host.render(8, {});
    const std::int64_t after = host.position() + 3;
    from = static_cast<std::size_t>(host.position());
    host.render(8, impulseAtSample(after));
    CHECK(nonZeroFrom(host.out(1), from) == std::map<std::int64_t, float>{{after + 64, 1.75f}});
    CHECK(host.graph.inputListenKind(ChannelId{2}) == InputListenKind::Unchanged);
    CHECK(host.graph.transitionBlocks() == 0);
}

TEST_CASE("ws219 parallel branches give the input once", "[ws219b1][graph][listen]")
{
    // ch1: in -> pl1 (latencia 32) y pl2 (latencia 32) -> nd1 -> pre. Sin escucha la salida es 2x retrasado 32;
    // escuchando, x retrasado 32 bit a bit (el seco se copia de su línea): la entrada una sola vez.
    GraphHost host(64, 1, 1);
    host.addPlugin(1, 1, lat(32));
    host.addPlugin(2, 1, lat(32));
    REQUIRE(host.commitRack({{parallelChannel(1, 1, 1, {1, 2}, 1, false)}}).ok());
    host.start();
    const InputFn input = dcWithSlowSine();
    host.render(8, input);
    const auto onAt = static_cast<std::size_t>(host.position());
    listen(host, 1, true);
    host.render(16, input);
    const auto offAt = static_cast<std::size_t>(host.position());
    listen(host, 1, false);
    host.render(16, input);
    const auto& out = host.out(1);
    const auto& in = host.in(1);
    const std::size_t ramp = panicRamp();

    CHECK(dryMismatches(out, in, 256, onAt, 32, 2.0f) == 0);
    CHECK(dryMismatches(out, in, onAt + ramp - 1, offAt, 32) == 0);
    CHECK(dryMismatches(out, in, offAt + ramp - 1, out.size(), 32, 2.0f) == 0);
    CHECK(host.graph.panicLines().lineCount() == 1);
}

// --- b1-CA3 · sin clics, sin asignar, sin recompilar ----------------------------------------------------------------

TEST_CASE("ws219 listen crossfade has no click and lasts the panic ramp", "[ws219b1][graph][listen][click]")
{
    // ch1: entrada 1 (seno de 1 kHz a 0,5) -> pl1 (latencia 64, polaridad invertida) -> salida 1. Procesado = −x y seco
    // = +x, retrasados 64: diferencia de 2|x|, el peor caso. Una sola rampa, la del cruce, de kPanicRampMs.
    GraphHost host(64, 1, 1);
    host.addPlugin(1, 1, lat(64, -1.0f));
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    host.start();
    const InputFn input = sine(1000.0, 0.5f);
    host.render(16, input);
    const auto onAt = static_cast<std::size_t>(host.position());
    const std::size_t ramp = panicRamp();
    REQUIRE(ramp == static_cast<std::size_t>(graph_detail::kPanicRampMs * 48));

    // Duración: tras 1, 2 y 3 bloques de 64 la rampa aún no acabó (240 muestras); tras el 4.º, sí.
    listen(host, 1, true);
    const graph_detail::ChannelPanicBlock* block = host.graph.panicBlock(ChannelId{1});
    REQUIRE(block != nullptr);
    std::vector<int> remaining;
    for (int b = 0; b < 4; ++b)
    {
        host.render(1, input);
        remaining.push_back(block->mix.remaining);
    }
    CHECK(remaining == std::vector<int>{176, 112, 48, 0});
    CHECK(block->mix.current == 1.0f);
    host.render(12, input);
    const auto offAt = static_cast<std::size_t>(host.position());
    listen(host, 1, false);
    host.render(16, input);
    CHECK(block->mix.steady());
    CHECK(block->mix.current == 0.0f);

    const auto& out = host.out(1);
    const auto& in = host.in(1);
    // Fuera de la rampa, bit a bit: procesado, seco desde la última muestra de la rampa y procesado otra vez.
    std::size_t mixedOn = 0;
    std::size_t mixedOff = 0;
    for (std::size_t t = onAt; t < offAt; ++t)
        mixedOn += out[t] != in[t - 64] ? 1u : 0u;
    for (std::size_t t = offAt; t < out.size(); ++t)
        mixedOff += out[t] != -in[t - 64] ? 1u : 0u;
    CHECK(dryMismatches(out, in, onAt + ramp - 1, offAt, 64) == 0);
    CHECK(dryMismatches(out, in, offAt + ramp - 1, out.size(), 64, -1.0f) == 0);
    CHECK(mixedOn <= ramp - 1);
    CHECK(mixedOff <= ramp - 1);

    // Clic: criterio de «ws050c channel crossfade has no click» (derivada máxima dentro de la cota de la rampa).
    const float natural = maxStep(in, 256, out.size());
    const float withRamp = std::max(maxStep(out, onAt, onAt + ramp + 2), maxStep(out, offAt, offAt + ramp + 2));
    float jump = 0.0f; // |seco − procesado| = 2|x| en la ventana del cambio: el clic de un cambio duro ahí
    for (std::size_t begin : {onAt, offAt})
        for (std::size_t t = begin; t <= begin + ramp; ++t)
            jump = std::max(jump, 2.0f * std::fabs(in[t - 64]));
    const float bound = natural + jump / static_cast<float>(ramp) + 1e-4f;
    std::printf("WS-219 b1-CA3: cruce de la escucha, seno de 1 kHz a 0,5, procesado = -seco (48 kHz, bloque 64)\n");
    std::printf(
        "  rampa: %zu muestras (%d ms); muestras mezcla al pulsar %zu y al soltar %zu (las %zu primeras de cada "
        "rampa)\n",
        ramp, graph_detail::kPanicRampMs, mixedOn, mixedOff, ramp - 1);
    std::printf("  salto maximo de la senal sin cambios: %.6f\n", static_cast<double>(natural));
    std::printf("  sin rampa (cambio duro):              %.6f\n", static_cast<double>(jump));
    std::printf("  con la rampa del cruce:               %.6f  (cota senal + salto/%zu = %.6f)\n",
                static_cast<double>(withRamp), ramp, static_cast<double>(bound));
    CHECK(jump > 0.9f);
    CHECK(withRamp <= bound);
    CHECK(withRamp < jump / 10.0f);
}

TEST_CASE("ws219 listen toggles do not allocate or recompile", "[ws219b1][graph][listen][rt]")
{
    // Como «ws050c parallel channels do not allocate during 1000 panic toggles»: 4 canales con dos ramas y un envío a
    // un bus con plugin. En cada bloque cambia la escucha de uno de los 5 (1000 pulsaciones). Contador armado alrededor
    // de render() (el hilo de audio) y, aparte, alrededor de setInputListen() (main: el conjunto es un vector ordenado
    // que conserva su capacidad, así que tras el primer paso de cada canal tampoco asigna).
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
    REQUIRE(host.graph.panicBlockCount() == kChannels + 1);
    const auto generation = host.graph.committer().generation();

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

    // Calentamiento de main: cada canal entra y sale una vez del conjunto.
    for (std::uint32_t c = 1; c <= kChannels + 1; ++c)
        listen(host, c, true);
    for (std::uint32_t c = 1; c <= kChannels + 1; ++c)
        listen(host, c, false);

    std::uint64_t audioAllocations = 0;
    std::uint64_t audioDeallocations = 0;
    std::uint64_t mainAllocations = 0;
    int toggles = 0;
    bool finite = true;
    for (int b = 0; b < 1000; ++b)
    {
        const auto channel = static_cast<std::uint32_t>(1 + b % (kChannels + 1));
        const bool on = (b / (kChannels + 1)) % 2 == 0;
        {
            const ScopedAllocationCounter counter;
            const bool before = host.graph.inputListen(ChannelId{channel});
            listen(host, channel, on);
            toggles += before != host.graph.inputListen(ChannelId{channel}) ? 1 : 0;
            mainAllocations += counter.allocations() + counter.deallocations();
        }
        for (float* out : outPtrs)
            std::fill_n(out, kBlock, 0.0f);
        const DeviceBlock device{
            inPtrs.data(), kChannels, outPtrs.data(), kChannels + 1, kBlock, static_cast<std::uint64_t>(b), 0};
        {
            const ScopedAllocationCounter counter;
            host.graph.render(device);
            audioAllocations += counter.allocations();
            audioDeallocations += counter.deallocations();
        }
        for (float* out : outPtrs)
            finite = finite && std::isfinite(out[0]) && std::isfinite(out[kBlock - 1]);
    }
    std::printf("WS-219 b1-CA3: %d pulsaciones (una por bloque); asignaciones en render() %llu / liberaciones %llu; en "
                "setInputListen() %llu\n",
                toggles, static_cast<unsigned long long>(audioAllocations),
                static_cast<unsigned long long>(audioDeallocations), static_cast<unsigned long long>(mainAllocations));
    CHECK(toggles == 1000);
    CHECK(audioAllocations == 0);
    CHECK(audioDeallocations == 0);
    CHECK(mainAllocations == 0);
    CHECK(finite);
    CHECK(host.graph.committer().generation() == generation);
    CHECK(host.graph.transitionBlocks() == 0);
    CHECK(host.graph.oversizeBlocks() == 0);
}

// --- b1-CA4 · anexo A del ADR, una prueba por fila ------------------------------------------------------------------

TEST_CASE("ws219 annex A pre and post sends carry the input without the chain", "[ws219b1][graph][listen][annexA]")
{
    // ch1 (entrada 1 a 0,5) -> pl1 (latencia 16, polaridad invertida); envío pre-fader al bus ch2 (salida 2) y
    // post-fader al bus ch3 (salida 3); fader −6 dB. Escuchando, los dos envíos llevan +x (el post, con el fader): D1.
    // La escucha sola no calla los envíos a bus (eso es del pánico).
    GraphHost host(64, 1, 3);
    host.addPlugin(1, 1, lat(16, -1.0f));
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1});
    ch1.sends = {sendToBus(1, 2, true), sendToBus(2, 3)};
    host.graph.setChannelControl({ChannelId{1}, -kDouble, false});
    REQUIRE(host.commitRack({{ch1, busChannel(2, 1, {2}, {}), busChannel(3, 1, {3}, {})}}).ok());
    host.start();
    const InputFn input = constantInputs({0.5f});
    host.render(12, input);
    CHECK(host.out(1).back() == Approx(-0.25f).epsilon(1e-5));
    CHECK(host.out(2).back() == -0.5f);
    CHECK(host.out(3).back() == Approx(-0.25f).epsilon(1e-5));

    listen(host, 1, true);
    host.render(12, input);
    CHECK(host.out(1).back() == Approx(0.25f).epsilon(1e-5));
    CHECK(host.out(2).back() == 0.5f); // pre-fader: el seco tal cual
    CHECK(host.out(3).back() == Approx(0.25f).epsilon(1e-5));

    listen(host, 1, false);
    host.render(12, input);
    CHECK(host.out(1).back() == Approx(-0.25f).epsilon(1e-5));
    CHECK(host.out(2).back() == -0.5f);
    CHECK(host.out(3).back() == Approx(-0.25f).epsilon(1e-5));
}

TEST_CASE("ws219 annex A send tapped from the input is unchanged", "[ws219b1][graph][listen][annexA]")
{
    // ch1 -> pl1 (polaridad invertida) -> salida 1, con un envío que toma desde su ENTRADA (WS-164, `from: "in"`) al
    // bus ch2 (salida 2). Escuchando ch1 cambia la salida 1; la salida 2 es bit a bit la de un grafo sin escucha.
    const auto build = [](GraphHost& h)
    {
        h.addPlugin(1, 1, lat(0, -1.0f));
        ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1});
        SendStrip fromInput = sendToBus(1, 2);
        fromInput.tap = inNode(1);
        ch1.sends = {fromInput};
        h.graph.setChannelStageControl({ChannelId{1}, kDouble});
        REQUIRE(h.commitRack({{ch1, busChannel(2, 1, {2}, {})}}).ok());
        h.start();
    };
    GraphHost host(64, 1, 2);
    GraphHost reference(64, 1, 2);
    build(host);
    build(reference);
    const InputFn input = twoSines();
    host.render(8, input);
    reference.render(8, input);
    listen(host, 1, true);
    host.render(16, input);
    reference.render(16, input);
    listen(host, 1, false);
    host.render(8, input);
    reference.render(8, input);
    CHECK(mismatches(host.out(2), reference.out(2), 0, host.out(2).size()) == 0);
    CHECK(mismatches(host.out(1), reference.out(1), 0, host.out(1).size()) > 0); // la escucha sí actuó en ch1
}

TEST_CASE("ws219 annex A send tapped after a plugin is unchanged", "[ws219b1][graph][listen][annexA]")
{
    // ch1: entrada -> pl1 (×0,5) -> pl2 (polaridad invertida) -> salida 1, con un envío que toma tras pl1 (WS-164) al
    // bus ch2 (salida 2). Escuchando ch1: la salida 1 es +x bit a bit y la 2 sigue siendo x·0,5 (los plugins procesan
    // detrás del cruce), bit a bit igual que sin escucha.
    const auto build = [](GraphHost& h)
    {
        h.addPlugin(1, 1, lat(0, 0.5f));
        h.addPlugin(2, 1, lat(0, -1.0f));
        ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1, 2});
        SendStrip afterPl1 = sendToBus(1, 2);
        afterPl1.tap = plNode(1);
        ch1.sends = {afterPl1};
        REQUIRE(h.commitRack({{ch1, busChannel(2, 1, {2}, {})}}).ok());
        h.start();
    };
    GraphHost host(64, 1, 2);
    GraphHost reference(64, 1, 2);
    build(host);
    build(reference);
    const InputFn input = twoSines();
    host.render(8, input);
    reference.render(8, input);
    const auto onAt = static_cast<std::size_t>(host.position());
    listen(host, 1, true);
    host.render(16, input);
    reference.render(16, input);
    const auto offAt = static_cast<std::size_t>(host.position());
    CHECK(mismatches(host.out(2), reference.out(2), 0, offAt) == 0);
    CHECK(dryMismatches(host.out(1), host.in(1), onAt + panicRamp() - 1, offAt, 0) == 0);
}

TEST_CASE("ws219 annex A classic key send carries the input without the chain", "[ws219b1][graph][listen][annexA]")
{
    // ch1: entrada 1 -> pl1 (×0,25) -> salida 1, con un envío a la key de pl3 con su toma clásica pre-fader (ADR-0013
    // dec. 3: sale del pre). ch3: entrada 2 -> pl3 -> salida 3. Un impulso unidad en la entrada antes, durante y
    // después de escuchar ch1: la key recibe 0,25 (procesado), 1,0 (la entrada sin la cadena: D1) y 0,25.
    GraphHost host(64, 2, 3);
    host.addPlugin(1, 1, lat(0, 0.25f));
    FakePlugin::Config keyed = lat(0);
    keyed.sidechainChannels = 1;
    FakePlugin& pl3 = host.addPlugin(3, 1, keyed);
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1});
    SendStrip key = sendToKey(2, 3);
    key.preFader = true;
    ch1.sends = {key};
    REQUIRE(host.commitRack({{ch1, linearChannel(3, {2}, {3}, {3})}}).ok());
    host.start();
    host.render(4, {});
    host.render(4, impulseAtSample(host.position() + 5));
    listen(host, 1, true);
    host.render(8, {});
    host.render(4, impulseAtSample(host.position() + 9));
    listen(host, 1, false);
    host.render(8, {});
    host.render(4, impulseAtSample(host.position() + 3));
    const auto hits = pl3.sidechainHits();
    REQUIRE(hits.size() == 3);
    CHECK(hits[0].value == 0.25f);
    CHECK(hits[1].value == 1.0f);
    CHECK(hits[2].value == 0.25f);
}

TEST_CASE("ws219 annex A key by cable from the input is unchanged", "[ws219b1][graph][listen][annexA]")
{
    // ch1: entrada 1 (+6 dB de entrada) -> pl1 (×0,25) -> salida 1. ch2 libre: su pl2 recibe como key la entrada de ch1
    // por cable (`ch1.in` -> pl2:sidechain). Escuchando ch1, la key sigue siendo la entrada con su ganancia.
    GraphHost host(64, 2, 2);
    host.addPlugin(1, 1, lat(0, 0.25f));
    FakePlugin::Config keyed = lat(0);
    keyed.sidechainChannels = 1;
    FakePlugin& pl2 = host.addPlugin(2, 1, keyed);
    ChannelStrip ch2 = linearChannel(2, {2}, {2}, {2});
    ch2.routing = {{inNode(2), plNode(2), InputPort::Main},
                   {inNode(1), plNode(2), InputPort::Sidechain},
                   {plNode(2), preNode(2), InputPort::Main}};
    host.graph.setChannelStageControl({ChannelId{1}, 6.0f});
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1}), ch2}}).ok());
    host.start();
    host.render(4, {});
    host.render(4, impulseAtSample(host.position() + 5));
    listen(host, 1, true);
    host.render(8, {});
    host.render(4, impulseAtSample(host.position() + 9));
    listen(host, 1, false);
    host.render(8, {});
    host.render(4, impulseAtSample(host.position() + 3));
    const float inputGain = graph_detail::stageLinearGain(6.0f);
    const auto hits = pl2.sidechainHits();
    REQUIRE(hits.size() == 3);
    for (const ImpulseHit& hit : hits)
        CHECK(hit.value == inputGain);
}

TEST_CASE("ws219 annex A group output processes the input with the group chain", "[ws219b1][graph][listen][annexA]")
{
    // ch1 (entrada 1 a 0,5) -> pl1 (polaridad invertida) sale sólo por el grupo ch2 (`outBus`, WS-164), que lleva pl2
    // (×0,5, latencia 16) -> salida 2. Escuchando ch1, el grupo recibe +0,5 y lo procesa con su cadena (+0,25).
    // Escuchando el grupo (D3), suena la suma que recibe sin su cadena (−0,5).
    GraphHost host(64, 1, 2);
    host.addPlugin(1, 1, lat(0, -1.0f));
    host.addPlugin(2, 1, lat(16, 0.5f));
    ChannelStrip ch1 = linearChannel(1, {1}, {}, {1});
    ch1.outBus = ChannelId{2};
    REQUIRE(host.commitRack({{ch1, busChannel(2, 1, {2}, {2})}}).ok());
    host.start();
    const InputFn input = constantInputs({0.5f});
    host.render(12, input);
    CHECK(host.out(2).back() == -0.25f);

    listen(host, 1, true);
    host.render(12, input);
    CHECK(host.out(2).back() == 0.25f);
    listen(host, 1, false);
    host.render(12, input);
    CHECK(host.out(2).back() == -0.25f);

    CHECK(host.graph.inputListenKind(ChannelId{2}) == InputListenKind::Dry);
    listen(host, 2, true);
    host.render(12, input);
    CHECK(host.out(2).back() == -0.5f);
    listen(host, 2, false);
    host.render(12, input);
    CHECK(host.out(2).back() == -0.25f);
}

TEST_CASE("ws219 annex A bus listens to its sum without its chain", "[ws219b1][graph][listen][annexA]")
{
    // ch1 (entrada 1 a 0,5) -> pl1 (polaridad invertida) -> salida 1, con un envío post-fader al bus ch2 (+6 dB de
    // entrada, pl2 ×0,5 latencia 16 -> salida 2). Escuchando el bus (D3): la suma que recibe × su ganancia de entrada,
    // sin su cadena (−0,5 × 2 = −1). Lo que le llega y la salida de ch1 no cambian.
    GraphHost host(64, 1, 2);
    host.addPlugin(1, 1, lat(0, -1.0f));
    host.addPlugin(2, 1, lat(16, 0.5f));
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1});
    ch1.sends = {sendToBus(1, 2)};
    host.graph.setChannelStageControl({ChannelId{2}, kDouble});
    REQUIRE(host.commitRack({{ch1, busChannel(2, 1, {2}, {2})}}).ok());
    host.start();
    const InputFn input = constantInputs({0.5f});
    host.render(12, input);
    CHECK(host.out(1).back() == -0.5f);
    CHECK(host.out(2).back() == Approx(-0.5f).epsilon(1e-5));
    CHECK(host.graph.inputListenKind(ChannelId{2}) == InputListenKind::Dry);

    listen(host, 2, true);
    host.render(12, input);
    CHECK(host.out(1).back() == -0.5f);
    CHECK(host.out(2).back() == Approx(-1.0f).epsilon(1e-5));
    listen(host, 2, false);
    host.render(12, input);
    CHECK(host.out(2).back() == Approx(-0.5f).epsilon(1e-5));
}

TEST_CASE("ws219 annex A mute keeps the channel silent", "[ws219b1][graph][listen][annexA]")
{
    // ch1 en mute: escuchar no lo abre (fader, mute y solo van después del cruce). Al quitar el mute con la escucha
    // pulsada suena el seco.
    GraphHost host(64, 1, 1);
    host.addPlugin(1, 1, lat(0, -1.0f));
    host.graph.setChannelControl({ChannelId{1}, 0.0f, true});
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    host.start();
    const InputFn input = constantInputs({0.5f});
    host.render(8, input);
    listen(host, 1, true);
    host.render(16, input);
    const auto& out = host.out(1);
    CHECK(std::all_of(out.begin(), out.end(), [](float x) { return x == 0.0f; }));
    host.graph.setChannelControl({ChannelId{1}, 0.0f, false});
    host.render(16, input);
    CHECK(host.out(1).back() == 0.5f);
}

TEST_CASE("ws219 annex A channel without plugins is bit exact", "[ws219b1][graph][listen][annexA]")
{
    // Como «ws050c channels without plugins are bit exact with panic»: ch1 lineal sin plugins y ch3 libre sin plugins
    // suman en la salida 1; ch2 lleva pl1 y sale por la 2. Conmutando la escucha de los tres, la salida 1 es bit a bit
    // la de sin escucha (sus pre no tienen cruce: Unchanged) y sólo ch2 tiene bloque de cruce.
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
    CHECK(host.graph.inputListenKind(ChannelId{1}) == InputListenKind::Unchanged);
    CHECK(host.graph.inputListenKind(ChannelId{2}) == InputListenKind::Dry);
    CHECK(host.graph.inputListenKind(ChannelId{3}) == InputListenKind::Unchanged);
    const InputFn x = sine(997.0, 0.5f);
    for (int b = 0; b < 40; ++b)
    {
        if (b % 5 == 0)
            for (std::uint32_t c = 1; c <= 3; ++c)
                listen(host, c, b % 10 == 0);
        host.render(1, x);
        reference.render(1, x);
    }
    CHECK(host.out(1) == reference.out(1));
    CHECK(host.out(2) != reference.out(2)); // la escucha sí actuó en ch2
    CHECK(host.graph.panicBlockCount() == 1);
    CHECK(host.graph.panicBlock(ChannelId{1}) == nullptr);
    CHECK(host.graph.panicBlock(ChannelId{3}) == nullptr);
}

TEST_CASE("ws219 annex A chain output gain is not applied", "[ws219b1][graph][listen][annexA]")
{
    // ch1 (entrada 1 a 0,5) -> pl1 (polaridad invertida). WS-215 retiró la ganancia de salida de la cadena (antes −6 dB
    // aquí, procesado −0,25): ya no hay nada que aplicar tras la cadena. Procesado −0,5; escuchando, el seco +0,5.
    GraphHost host(64, 1, 1);
    host.addPlugin(1, 1, lat(0, -1.0f));
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    host.start();
    const InputFn input = constantInputs({0.5f});
    host.render(12, input);
    CHECK(host.out(1).back() == -0.5f);
    listen(host, 1, true);
    host.render(12, input);
    CHECK(host.out(1).back() == 0.5f);
    listen(host, 1, false);
    host.render(12, input);
    CHECK(host.out(1).back() == -0.5f);
}

TEST_CASE("ws219 annex A meters", "[ws219b1][graph][listen][annexA][meters]")
{
    // ch1 (entrada 1 a 0,5) -> pl1 (×0,25) -> salida 1, medición de etapas encendida. Escuchando: el medidor de pl1
    // sigue midiendo su salida procesada (0,125); ChannelPost mide lo que suena (el seco, 0,5). WS-215 retiró el
    // medidor ChainOutput, que aquí medía lo mismo que ChannelPost.
    GraphHost host(64, 1, 1);
    host.addPlugin(1, 1, lat(0, 0.25f));
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    host.start();
    host.graph.setStageMeters(true);
    const InputFn input = constantInputs({0.5f});
    const auto settled = [&]
    {
        host.render(12, input);
        readAll(host); // descarta los picos de la rampa
        host.render(4, input);
        return readAll(host);
    };
    auto meters = settled();
    CHECK(peakOf(meters, MeterPoint::PluginOutput, 1) == 0.125f);
    CHECK(peakOf(meters, MeterPoint::ChannelPost, 1) == 0.125f);

    listen(host, 1, true);
    meters = settled();
    CHECK(peakOf(meters, MeterPoint::PluginOutput, 1) == 0.125f);
    CHECK(peakOf(meters, MeterPoint::ChannelPost, 1) == 0.5f);

    listen(host, 1, false);
    meters = settled();
    CHECK(peakOf(meters, MeterPoint::ChannelPost, 1) == 0.125f);
}

// --- b1-CA5 · PÁNICO ------------------------------------------------------------------------------------------------

TEST_CASE("ws219 listen and panic combine", "[ws219b1][graph][listen][panic]")
{
    // ch1: entrada 1 -> pl1 (latencia 16, polaridad invertida) -> salida 1, con un envío post-fader al bus ch2 (pl2 de
    // ganancia 1 -> salida 2). Escucha sola: ch1 da el seco y el envío lo lleva (no se calla). Con el PÁNICO encima, la
    // salida 1 no cambia ni una muestra (el destino ya era el seco) y el envío a bus se calla; soltar la escucha con el
    // PÁNICO y quitar el PÁNICO con la escucha pulsada tampoco cambian la salida 1.
    GraphHost host(64, 1, 2);
    host.addPlugin(1, 1, lat(16, -1.0f));
    host.addPlugin(2, 1, lat(0));
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1});
    ch1.sends = {sendToBus(1, 2)};
    REQUIRE(host.commitRack({{ch1, busChannel(2, 1, {2}, {2})}}).ok());
    host.start();
    const InputFn input = twoSines();
    const std::size_t ramp = panicRamp();
    host.render(8, input);

    const auto t0 = static_cast<std::size_t>(host.position());
    listen(host, 1, true); // escucha sola
    host.render(16, input);
    const auto t1 = static_cast<std::size_t>(host.position());
    host.graph.setPanic(true); // + PÁNICO
    host.render(16, input);
    const auto t2 = static_cast<std::size_t>(host.position());
    listen(host, 1, false); // PÁNICO solo (la escucha se soltó con el PÁNICO)
    host.render(16, input);
    const auto t3 = static_cast<std::size_t>(host.position());
    listen(host, 1, true); // escucha otra vez y fuera el PÁNICO
    host.graph.setPanic(false);
    host.render(16, input);
    const auto t4 = static_cast<std::size_t>(host.position());
    listen(host, 1, false); // nada
    host.render(16, input);
    const auto end = static_cast<std::size_t>(host.position());

    const auto& out1 = host.out(1);
    const auto& out2 = host.out(2);
    const auto& in = host.in(1);
    const std::size_t steadyDry = dryMismatches(out1, in, t0 + ramp - 1, t4, 16);
    std::printf("WS-219 b1-CA5: salida 1 distinta del seco entre pulsar (tras la rampa) y soltar del todo, pasando por "
                "PANICO, soltar con PANICO y quitar el PANICO: %zu de %zu muestras\n",
                steadyDry, t4 - t0 - ramp + 1);
    CHECK(steadyDry == 0);
    CHECK(dryMismatches(out1, in, t4 + ramp - 1, end, 16, -1.0f) == 0);
    // Envío a bus: escucha sola, lleva el seco; con el PÁNICO, silencio; al quitarlo (escucha pulsada), el seco otra
    // vez.
    CHECK(dryMismatches(out2, in, t0 + ramp - 1, t1, 16) == 0);
    CHECK(std::all_of(out2.begin() + static_cast<std::ptrdiff_t>(t2 - 64),
                      out2.begin() + static_cast<std::ptrdiff_t>(t3), [](float x) { return x == 0.0f; }));
    CHECK(dryMismatches(out2, in, t4 - 512, t4, 16) == 0);
    CHECK(host.graph.transitionBlocks() == 0);
}

// --- Transiciones: soltar el último canal (o con PÁNICO) no corta ninguna rampa
// ----------------------------------------

namespace
{
/// Máximo de |out − ((1 − m)·procesado + m·seco)| en las muestras de la rampa del cruce desde `from`, con m de una
/// LinearRamp de `start` a `target` (la misma que sigue el bloque) y seco = in[t − delay].
float rampError(const std::vector<float>& out, const std::vector<float>& wet, const std::vector<float>& in,
                std::size_t from, std::size_t delay, float start, float target)
{
    graph_detail::LinearRamp ramp{start, start, 0.0f, 0};
    ramp.retarget(target, static_cast<int>(panicRamp()));
    float error = 0.0f;
    for (std::size_t i = 0; i < panicRamp(); ++i)
    {
        const std::size_t t = from + i;
        const float m = ramp.next();
        error = std::max(error, std::fabs(out[t] - ((1.0f - m) * wet[t] + m * in[t - delay])));
    }
    return error;
}
} // namespace

TEST_CASE("ws219 releasing the last listener completes every crossfade", "[ws219b1][graph][listen][transition]")
{
    // ch1 y ch2: entrada -> plugin (latencia 16, polaridad invertida) -> su salida. Escuchan los dos; se suelta ch1 y,
    // un bloque después (su rampa va por 64 de 240), ch2: ya no escucha nadie, con la rampa de ch1 a
    // medias. Las dos rampas de vuelta terminan enteras (forma, duración y salto), sin cortarse, y después cada canal
    // es su procesado bit a bit. `reference`: el mismo grafo sin escucha.
    const auto build = [](GraphHost& h)
    {
        h.addPlugin(1, 1, lat(16, -1.0f));
        h.addPlugin(2, 1, lat(16, -1.0f));
        REQUIRE(h.commitRack({{linearChannel(1, {1}, {1}, {1}), linearChannel(2, {2}, {2}, {2})}}).ok());
        h.start();
    };
    GraphHost host(64, 2, 2);
    GraphHost reference(64, 2, 2);
    build(host);
    build(reference);
    const InputFn input = twoSines();
    const auto both = [&](int blocks)
    {
        host.render(blocks, input);
        reference.render(blocks, input);
    };
    CHECK(host.graph.inputListenCount() == 0);
    both(4);
    listen(host, 1, true);
    listen(host, 2, true);
    CHECK(host.graph.inputListenCount() == 2);
    both(8);
    const graph_detail::ChannelPanicBlock* block1 = host.graph.panicBlock(ChannelId{1});
    const graph_detail::ChannelPanicBlock* block2 = host.graph.panicBlock(ChannelId{2});
    REQUIRE(block1 != nullptr);
    REQUIRE(block2 != nullptr);

    const auto off1 = static_cast<std::size_t>(host.position());
    listen(host, 1, false);
    CHECK(host.graph.inputListenCount() == 1); // ch2 sigue
    both(1);
    CHECK(block1->mix.remaining == 176);
    const auto off2 = static_cast<std::size_t>(host.position());
    listen(host, 2, false); // el último, con la rampa de ch1 a medias
    CHECK(host.graph.inputListenCount() == 0);
    std::vector<int> remaining1;
    std::vector<int> remaining2;
    for (int b = 0; b < 4; ++b)
    {
        both(1);
        remaining1.push_back(block1->mix.remaining);
        remaining2.push_back(block2->mix.remaining);
    }
    CHECK(remaining1 == std::vector<int>{112, 48, 0, 0});
    CHECK(remaining2 == std::vector<int>{176, 112, 48, 0});
    CHECK(block1->mix.current == 0.0f);
    CHECK(block2->mix.current == 0.0f);
    both(8);
    const auto end = static_cast<std::size_t>(host.position());

    const std::size_t ramp = panicRamp();
    const float error1 = rampError(host.out(1), reference.out(1), host.in(1), off1, 16, 1.0f, 0.0f);
    const float error2 = rampError(host.out(2), reference.out(2), host.in(2), off2, 16, 1.0f, 0.0f);
    const float step1 = maxStep(host.out(1), off1, off1 + ramp + 2);
    const float step2 = maxStep(host.out(2), off2, off2 + ramp + 2);
    const float bound1 = maxStep(host.in(1), 256, end) + 2.0f * 0.5f / static_cast<float>(ramp) + 1e-4f;
    const float bound2 = maxStep(host.in(2), 256, end) + 2.0f * 0.3f / static_cast<float>(ramp) + 1e-4f;
    std::printf("WS-219 transicion: soltar ch1 y, un bloque despues, ch2 (el ultimo): rampa de ch1 %d/%d/%d/%d, de ch2 "
                "%d/%d/%d/%d muestras pendientes por bloque\n",
                remaining1[0], remaining1[1], remaining1[2], remaining1[3], remaining2[0], remaining2[1], remaining2[2],
                remaining2[3]);
    std::printf(
        "  error frente a la rampa entera: ch1 %.3g, ch2 %.3g; salto maximo ch1 %.6f (cota %.6f), ch2 %.6f (cota "
        "%.6f)\n",
        static_cast<double>(error1), static_cast<double>(error2), static_cast<double>(step1),
        static_cast<double>(bound1), static_cast<double>(step2), static_cast<double>(bound2));
    CHECK(error1 < 1e-6f);
    CHECK(error2 < 1e-6f);
    CHECK(step1 <= bound1);
    CHECK(step2 <= bound2);
    CHECK(mismatches(host.out(1), reference.out(1), off1 + ramp - 1, end) == 0);
    CHECK(mismatches(host.out(2), reference.out(2), off2 + ramp - 1, end) == 0);
    CHECK(mismatches(host.out(1), reference.out(1), 0, 4 * 64) == 0); // antes de escuchar, igual
}

TEST_CASE("ws219 releasing the last listener during panic keeps panic and fades back whole",
          "[ws219b1][graph][listen][transition][panic]")
{
    // ch1 escucha y ch2 no. PÁNICO: ch2 cruza al seco (ch1 ya lo estaba). Un bloque después, con la rampa de pánico de
    // ch2 a medias, se suelta ch1 (el último): ch1 sigue en seco sin una muestra distinta (manda el PÁNICO) y la rampa
    // de ch2 sigue entera. Al quitar el PÁNICO las dos vuelven enteras a su procesado. Además, pulsar y soltar en el
    // bloque siguiente (rampa hacia el seco a medias, nadie más escucha) da la vuelta desde donde iba, sin salto.
    const auto build = [](GraphHost& h)
    {
        h.addPlugin(1, 1, lat(16, -1.0f));
        h.addPlugin(2, 1, lat(16, -1.0f));
        REQUIRE(h.commitRack({{linearChannel(1, {1}, {1}, {1}), linearChannel(2, {2}, {2}, {2})}}).ok());
        h.start();
    };
    GraphHost host(64, 2, 2);
    GraphHost reference(64, 2, 2);
    build(host);
    build(reference);
    const InputFn input = twoSines();
    const auto both = [&](int blocks)
    {
        host.render(blocks, input);
        reference.render(blocks, input);
    };
    const std::size_t ramp = panicRamp();
    both(4);
    const auto t0 = static_cast<std::size_t>(host.position());
    listen(host, 1, true);
    both(8);
    const auto tPanic = static_cast<std::size_t>(host.position());
    host.graph.setPanic(true);
    both(1);
    const graph_detail::ChannelPanicBlock* block2 = host.graph.panicBlock(ChannelId{2});
    REQUIRE(block2 != nullptr);
    CHECK(block2->mix.remaining == 176);
    listen(host, 1, false); // el último, con el PÁNICO puesto y la rampa de ch2 a medias
    CHECK(host.graph.inputListenCount() == 0);
    both(1);
    CHECK(block2->mix.remaining == 112);
    both(6);
    const auto tOff = static_cast<std::size_t>(host.position());
    host.graph.setPanic(false);
    both(8);
    const auto end = static_cast<std::size_t>(host.position());

    CHECK(dryMismatches(host.out(1), host.in(1), t0 + ramp - 1, tOff, 16) == 0); // ch1 en seco de principio a fin
    CHECK(rampError(host.out(2), reference.out(2), host.in(2), tPanic, 16, 0.0f, 1.0f) < 1e-6f);
    CHECK(dryMismatches(host.out(2), host.in(2), tPanic + ramp - 1, tOff, 16) == 0);
    CHECK(rampError(host.out(1), reference.out(1), host.in(1), tOff, 16, 1.0f, 0.0f) < 1e-6f);
    CHECK(rampError(host.out(2), reference.out(2), host.in(2), tOff, 16, 1.0f, 0.0f) < 1e-6f);
    CHECK(mismatches(host.out(1), reference.out(1), tOff + ramp - 1, end) == 0);
    CHECK(mismatches(host.out(2), reference.out(2), tOff + ramp - 1, end) == 0);

    // Pulsar y soltar en el bloque siguiente: la rampa hacia el seco (64 de 240) da la vuelta desde ahí.
    const graph_detail::ChannelPanicBlock* block1 = host.graph.panicBlock(ChannelId{1});
    REQUIRE(block1 != nullptr);
    const auto press = static_cast<std::size_t>(host.position());
    listen(host, 1, true);
    both(1);
    const float reached = block1->mix.current;
    CHECK(reached == Approx(64.0f / 240.0f).margin(1e-5));
    listen(host, 1, false);
    CHECK(host.graph.inputListenCount() == 0);
    both(1);
    CHECK(block1->mix.target == 0.0f);
    CHECK(block1->mix.current < reached);
    both(8);
    const auto end2 = static_cast<std::size_t>(host.position());
    const float bound = maxStep(host.in(1), 256, end2) + 2.0f * 0.5f / static_cast<float>(ramp) + 1e-4f;
    CHECK(maxStep(host.out(1), press, end2) <= bound);
    CHECK(block1->mix.steady());
    CHECK(block1->mix.current == 0.0f);
    CHECK(mismatches(host.out(1), reference.out(1), end2 - 256, end2) == 0);
}

// --- b1-CA6 · persistencia ------------------------------------------------------------------------------------------

TEST_CASE("ws219 listen survives commits restarts and new blocks", "[ws219b1][graph][listen][lifecycle]")
{
    // ch1: entrada 1 -> pl1 (latencia 16, polaridad invertida) -> salida 1; ch2: entrada 2 -> salida 2, sin plugins.
    // Entrada positiva (0,4 + 0,1 sin): el procesado de un plugin de polaridad invertida sería negativo.
    GraphHost host(64, 2, 2);
    FakePlugin& pl1 = host.addPlugin(1, 1, lat(16, -1.0f, 2048));
    host.addPlugin(2, 1, lat(0, 0.5f));
    host.addPlugin(3, 1, lat(32, -1.0f));
    RackLayout rack{{linearChannel(1, {1}, {1}, {1}), linearChannel(2, {2}, {2}, {})}};
    REQUIRE(host.commitRack(rack).ok());
    host.start();
    const InputFn input = dcWithSlowSine();
    const std::size_t ramp = panicRamp();
    host.render(8, input);

    // Escuchar ch1 (con cruce) y ch2 (sin cruce: el conjunto lo guarda, no hay bloque).
    const auto t0 = static_cast<std::size_t>(host.position());
    listen(host, 1, true);
    listen(host, 2, true);
    CHECK(host.graph.inputListenCount() == 2);
    CHECK(host.graph.panicBlock(ChannelId{2}) == nullptr);
    CHECK(host.graph.inputListenKind(ChannelId{2}) == InputListenKind::Unchanged);
    host.render(8, input);

    // 1. ch2 gana su primer plugin (pl3, latencia 32, polaridad invertida): su bloque de cruce nace en seco. ch1 no
    //    cambia ni una muestra.
    const auto t1 = static_cast<std::size_t>(host.position());
    rack.channels[1].chain = {PluginId{3}};
    REQUIRE(host.commitRack(rack).ok());
    const graph_detail::ChannelPanicBlock* born = host.graph.panicBlock(ChannelId{2});
    REQUIRE(born != nullptr);
    CHECK(born->inputListen.load());
    CHECK(born->mix.current == 1.0f);
    CHECK(born->mix.steady());
    host.render(24, input);
    CHECK(host.graph.inputListenKind(ChannelId{2}) == InputListenKind::Dry);
    const auto t2 = static_cast<std::size_t>(host.position());
    const auto& out2 = host.out(2);
    CHECK(std::all_of(out2.begin() + static_cast<std::ptrdiff_t>(t1), out2.end(), [](float x) { return x >= 0.0f; }));
    CHECK(dryMismatches(out2, host.in(2), t2 - 512, t2, 32) == 0);

    // 2. ch1 gana un plugin en su propia cadena (pl2, latencia 0): mismo seco, mismo retardo.
    rack.channels[0].chain = {PluginId{1}, PluginId{2}};
    REQUIRE(host.commitRack(rack).ok());
    host.render(16, input);
    const auto t3 = static_cast<std::size_t>(host.position());
    CHECK(dryMismatches(host.out(1), host.in(1), t0 + ramp - 1, t3, 16) == 0);
    CHECK(host.graph.inputListen(ChannelId{1}));

    // 3. Salto de latencia de pl1 (16 -> 200): recompila, el seco pasa al retardo nuevo con fundido (como ws050c).
    pl1.setLatency(200);
    host.render(1, input);
    host.advanceMs(kLatencySettleMs + 50);
    host.render(1, input);
    CHECK(host.graph.latencyRecompiles() == 1);
    host.render(40, input);
    const auto t4 = static_cast<std::size_t>(host.position());
    const auto& out1 = host.out(1);
    const auto& in1 = host.in(1);
    float level = 0.0f;
    for (std::size_t t = 256; t < t4; ++t)
        level = std::max(level, std::fabs(in1[t]));
    const float across = maxStep(out1, t3, t4);
    const float bound = maxStep(in1, 256, t4) + level / 64.0f + 1e-4f; // fundido de 64 muestras (anexo I)
    std::printf("WS-219 b1-CA6: salto de latencia de pl1 16 -> 200 con la escucha pulsada: salto maximo %.6f (cota "
                "%.6f)\n",
                static_cast<double>(across), static_cast<double>(bound));
    CHECK(across <= bound);
    CHECK(dryMismatches(out1, in1, t4 - 512, t4, 200) == 0);

    // 4. Reabrir el dispositivo (prepareToRender, bloque de 128): sigue escuchando y sale en seco sin rampa.
    host.start(128);
    CHECK(host.graph.inputListen(ChannelId{1}));
    const graph_detail::ChannelPanicBlock* block = host.graph.panicBlock(ChannelId{1});
    REQUIRE(block != nullptr);
    CHECK(block->mix.current == 1.0f);
    CHECK(block->mix.steady());
    host.render(8, input);
    const auto t5 = static_cast<std::size_t>(host.position());
    CHECK(dryMismatches(host.out(1), host.in(1), t5 - 512, t5, 200) == 0);
    CHECK(dryMismatches(host.out(2), host.in(2), t5 - 512, t5, 32) == 0);

    // 5. clearInputListen(): todos vuelven a su cadena.
    host.graph.clearInputListen();
    CHECK(host.graph.inputListenCount() == 0);
    host.render(8, input);
    const auto t6 = static_cast<std::size_t>(host.position());
    CHECK(dryMismatches(host.out(1), host.in(1), t6 - 512, t6, 200, -0.5f) == 0);
    CHECK(dryMismatches(host.out(2), host.in(2), t6 - 512, t6, 32, -1.0f) == 0);

    // 6. Poda: un commit sin ch2 la olvida; si vuelve, vuelve sin escucha.
    listen(host, 2, true);
    REQUIRE(host.commitRack({{rack.channels[0]}}).ok());
    CHECK_FALSE(host.graph.inputListen(ChannelId{2}));
    REQUIRE(host.commitRack(rack).ok());
    host.render(8, input);
    const auto t7 = static_cast<std::size_t>(host.position());
    CHECK(dryMismatches(host.out(2), host.in(2), t7 - 256, t7, 32, -1.0f) == 0);
}

// --- b1-CA7 · InputListenKind ---------------------------------------------------------------------------------------

TEST_CASE("ws219 input listen kind", "[ws219b1][graph][listen][kind]")
{
    // ch1 sin plugins: Unchanged. ch2 con cadena: Dry. ch3: su entrada sólo va como key de pl3 (generador): Silent.
    // ch4: pl4 genera sin entrada: Silent. ch5 bus con plugin: Dry. ch6 bus sin plugins: Unchanged. ch7 inactivo y un
    // canal que no existe: Unchanged.
    GraphHost host(64, 4, 7);
    host.addPlugin(2, 1, lat(0));
    FakePlugin::Config keyedGenerator;
    keyedGenerator.generator = true;
    keyedGenerator.sidechainChannels = 1;
    host.addPlugin(3, 1, keyedGenerator);
    FakePlugin::Config generator;
    generator.generator = true;
    host.addPlugin(4, 1, generator);
    host.addPlugin(5, 1, lat(0));
    host.addPlugin(6, 1, lat(0, -1.0f));
    ChannelStrip ch2 = linearChannel(2, {2}, {2}, {2});
    ch2.sends = {sendToBus(1, 5)};
    ChannelStrip ch3 = linearChannel(3, {3}, {3}, {3});
    ch3.routing = {{inNode(3), plNode(3), InputPort::Sidechain}, {plNode(3), preNode(3), InputPort::Main}};
    ChannelStrip ch4 = linearChannel(4, {4}, {4}, {4});
    ch4.routing = {{plNode(4), preNode(4), InputPort::Main}};
    ChannelStrip ch7 = linearChannel(7, {1}, {7}, {});
    ch7.active = false;
    RackLayout rack{
        {linearChannel(1, {1}, {1}, {}), ch2, ch3, ch4, busChannel(5, 1, {5}, {5}), busChannel(6, 1, {6}, {}), ch7}};
    for (std::uint32_t c : {1u, 2u, 3u, 99u})
        CHECK(host.graph.inputListenKind(ChannelId{c}) == InputListenKind::Unchanged); // sin grafo publicado
    REQUIRE(host.commitRack(rack).ok());
    host.start();
    const std::map<std::uint32_t, InputListenKind> expected{
        {1, InputListenKind::Unchanged}, {2, InputListenKind::Dry},       {3, InputListenKind::Silent},
        {4, InputListenKind::Silent},    {5, InputListenKind::Dry},       {6, InputListenKind::Unchanged},
        {7, InputListenKind::Unchanged}, {99, InputListenKind::Unchanged}};
    for (const auto& [channel, kind] : expected)
    {
        INFO("ch" << channel);
        CHECK(host.graph.inputListenKind(ChannelId{channel}) == kind);
    }

    // Lo anota cada commit: ch1 gana un plugin (Dry) y ch2 lo pierde (Unchanged).
    rack.channels[0].chain = {PluginId{6}};
    rack.channels[1].chain = {};
    REQUIRE(host.commitRack(rack).ok());
    CHECK(host.graph.inputListenKind(ChannelId{1}) == InputListenKind::Dry);
    CHECK(host.graph.inputListenKind(ChannelId{2}) == InputListenKind::Unchanged);
    CHECK(host.graph.inputListenKind(ChannelId{3}) == InputListenKind::Silent);

    // Por qué la orden (b2) rechaza Silent: el grafo obedecería y el generador de ch3 se callaría.
    const InputFn input = constantInputs({0.5f, 0.5f, 0.5f, 0.5f});
    host.render(8, input);
    CHECK(host.out(3).back() == 1.0f);
    listen(host, 3, true);
    host.render(8, input);
    CHECK(host.out(3).back() == 0.0f);
    listen(host, 3, false);
    host.render(8, input);
    CHECK(host.out(3).back() == 1.0f);
}

// --- b1-CA8 · coste fijo --------------------------------------------------------------------------------------------

TEST_CASE("ws219 listen keeps plan step and panic block sizes", "[ws219b1][graph]")
{
    // ADR-0018: ni bytes en PlanStep ni un bloque de cruce mayor. El atómico va en el relleno tras `seenPanic`
    // (static_assert en HostControls.h); PlanStep mide lo mismo que en la base (144 bytes en 64 bits, WS-211).
    std::printf("WS-219 b1-CA8: sizeof(PlanStep) = %zu, sizeof(ChannelPanicBlock) = %zu, sizeof(LinearRamp) = %zu\n",
                sizeof(graph_detail::PlanStep), sizeof(graph_detail::ChannelPanicBlock),
                sizeof(graph_detail::LinearRamp));
    if constexpr (sizeof(void*) == 8)
        CHECK(sizeof(graph_detail::PlanStep) == 144);
    CHECK(sizeof(graph_detail::ChannelPanicBlock) == 20);
    CHECK(sizeof(graph_detail::ChannelPanicBlock) ==
          sizeof(graph_detail::LinearRamp) + alignof(graph_detail::LinearRamp));
}
