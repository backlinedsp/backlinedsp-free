// WS-211 (a) · ADR-0017: ganancia de entrada de un canal en el grafo. Suena en la salida del nodo de entrada del canal
// (la ven la cadena, una key tomada de su entrada, la toma `from: "in"` y el seco del pánico). Sin nodos ni conexiones
// nuevas: cambiarla no recompila ni toca el PDC. Rampa de host sin escalones, que sobrevive a un commit; a 0 dB la
// salida es bit a bit; medidor ChannelInput. Fakes de retardo puro con ganancia y DeviceBlock sintéticos, sin
// dispositivo. Plan B de ADR-0017 (06-measure.log): el grafo sólo mide en el audio el ChannelInput de las entradas que
// son una suma (buses); el de una entrada física lo publica sin carril y lo compone el motor (Ws211HostTests.cpp).
// WS-215 retiró la ganancia de salida de la cadena y su medidor ChainOutput: sus tests se quitaron o pasaron a la de
// entrada (Ws215Tests.cpp cubre la retirada). Nombres de TEST_CASE en ASCII.

#include "GraphHost.h"
#include "graph/GainRange.h"
#include "graph/HostControls.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <tuple>
#include <utility>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;
using Catch::Approx;

namespace
{
/// 20·log10(2): duplica (+6 dB) o reduce a la mitad (−6 dB).
constexpr float kDouble = 6.0205999f;

/// Margen sobre el paso teórico de la rampa: LinearRamp suma su paso en float 479 veces y fija el destino exacto en la
/// última muestra, así que el último salto puede apartarse del teórico en el error acumulado (< 1 % con −24…+12 dB).
constexpr float kStepTolerance = 1.01f;

float gainOf(float db)
{
    return graph_detail::stageLinearGain(db);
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

float peakOf(const std::map<MeterIndex, MeterReading>& meters, MeterPoint point, std::uint32_t owner,
             std::uint16_t lane = 0)
{
    const auto it = meters.find({point, owner, lane});
    return it == meters.end() ? -1.0f : it->second.peak;
}

/// ch1 mono (entrada 1) con dos plugins y un envío pre-fader y otro post a la reverb ch3; ch2 libre con un paralelo
/// (pl4 de 32 muestras y la rama seca: PDC); ch3 bus estéreo con un plugin; ch4 inactivo. La ganancia de entrada va en
/// el strip (describeRack no debe usarla).
RackLayout stageRack(float inputDb)
{
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1, 2});
    ch1.sends = {sendToBus(1, 3, true), sendToBus(2, 3)};
    ChannelStrip ch2 = parallelChannel(2, 2, 2, {4}, 5, true);
    ChannelStrip ch3 = busChannel(3, 2, {3, 4}, {3});
    ChannelStrip ch4 = linearChannel(4, {2}, {4}, {});
    ch4.active = false;
    RackLayout rack{{ch1, ch2, ch3, ch4}};
    for (ChannelStrip& strip : rack.channels)
        strip.inputGainDb = inputDb;
    return rack;
}

void addStagePlugins(GraphHost& host)
{
    host.addPlugin(1, 1, lat(16));
    host.addPlugin(2, 1, lat(0));
    host.addPlugin(3, 2, lat(0));
    host.addPlugin(4, 1, lat(32));
}
} // namespace

TEST_CASE("stage: gain range saturation and linear gain", "[ws211a][graph][range]")
{
    using namespace graph_detail;
    CHECK(kStageGainMinDb == -24.0f);
    CHECK(kStageGainMaxDb == 12.0f);
    for (const float ok : {-24.0f, -23.9f, -0.1f, 0.0f, 6.0f, 12.0f})
        CHECK(isAcceptedStageGainDb(ok));
    for (const float bad : {-24.01f, 12.01f, 18.0f, 24.0f, 100.0f, // WS-229 b: 18 y 24 valían hasta la beta.20
                            std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                            -std::numeric_limits<float>::infinity()})
        CHECK_FALSE(isAcceptedStageGainDb(bad));

    const auto check = [](double saved, float value, bool saturated)
    {
        INFO("guardado " << saved);
        const SavedGain gain = saturateStageGainDb(saved);
        CHECK(gain.value == value);
        CHECK(gain.saturated == saturated);
    };
    check(6.0, 6.0f, false);
    check(-2.5, -2.5f, false);
    check(12.0, 12.0f, false);
    check(-24.0, -24.0f, false);
    check(18.0, 12.0f, true); // WS-229 (b): valía hasta la beta.20; ahora se carga en +12
    check(24.0, 12.0f, true);
    check(30.0, 12.0f, true);
    check(-100.0, -24.0f, true);
    check(1.0e300, 12.0f, true); // cabe en un double, no en un float
    check(-1.0e300, -24.0f, true);
    check(std::numeric_limits<double>::infinity(), 12.0f, true);
    check(-std::numeric_limits<double>::infinity(), -24.0f, true);
    check(std::numeric_limits<double>::quiet_NaN(), 0.0f, true);

    CHECK(stageLinearGain(0.0f) == 1.0f); // exacto: a 0 dB el audio no toca la señal
    CHECK(stageLinearGain(-0.0f) == 1.0f);
    CHECK(stageLinearGain(kDouble) == Approx(2.0f).epsilon(1e-6));
    CHECK(stageLinearGain(-kDouble) == Approx(0.5f).epsilon(1e-6));
    CHECK(stageLinearGain(-24.0f) == Approx(0.0630957f).epsilon(1e-5)); // sin suelo de silencio
    CHECK(stageLinearGain(12.0f) == Approx(3.9810717f).epsilon(1e-6));
    CHECK(stageLinearGain(1000.0f) == stageLinearGain(12.0f)); // red de seguridad
    CHECK(stageLinearGain(-1000.0f) == stageLinearGain(-24.0f));
    CHECK(stageLinearGain(std::numeric_limits<float>::quiet_NaN()) == 1.0f);
    CHECK(stageLinearGain(std::numeric_limits<float>::infinity()) == stageLinearGain(12.0f));
}

TEST_CASE("stage: no new nodes and no recompile", "[ws211a][graph]")
{
    // describeRack no usa la ganancia de entrada: la descripción (nodos, ids, conexiones) es la misma.
    CHECK(describeRack(stageRack(6.0f)) == describeRack(stageRack(0.0f)));
    CHECK(describeRack(stageRack(-24.0f)) == describeRack(stageRack(0.0f)));

    GraphHost host(64, 2, 4);
    addStagePlugins(host);
    REQUIRE(host.commitRack(stageRack(0.0f)).ok());
    host.start();
    host.render(8, sine(440.0, 0.25f));
    const LatencyReport before = host.graph.latencyReport();
    const std::uint64_t generation = host.graph.committer().generation();
    const std::uint64_t transitions = host.graph.transitionBlocks();
    CHECK(host.graph.stageBlockCount() == 3); // ch1, ch2 y ch3; ch4 inactivo no tiene nodos ni bloque

    for (std::uint32_t c = 1; c <= 4; ++c)
        host.graph.setChannelStageControl({ChannelId{c}, 6.0f});
    host.render(20, sine(440.0, 0.25f));

    // Cambiarlas no recompila: misma generación, sin transiciones, mismo informe de latencia y mismo PDC.
    CHECK(host.graph.committer().generation() == generation);
    CHECK(host.graph.transitionBlocks() == transitions);
    const LatencyReport after = host.graph.latencyReport();
    CHECK(after.generation == before.generation);
    CHECK(pathMap(after) == pathMap(before));
    CHECK(delayMap(after) == delayMap(before));
    CHECK(after.maxOutputSamples == before.maxOutputSamples);
    REQUIRE(after.nodes.size() == before.nodes.size());
    for (std::size_t i = 0; i < after.nodes.size(); ++i)
    {
        CHECK(after.nodes[i].node == before.nodes[i].node);
        CHECK(after.nodes[i].inputSamples == before.nodes[i].inputSamples);
        CHECK(after.nodes[i].outputSamples == before.nodes[i].outputSamples);
    }

    // Un grafo compilado con las ganancias ya puestas (otro host) da el mismo informe y el mismo PDC que a 0 dB.
    GraphHost other(64, 2, 4);
    addStagePlugins(other);
    for (std::uint32_t c = 1; c <= 4; ++c)
        other.graph.setChannelStageControl({ChannelId{c}, -24.0f});
    REQUIRE(other.commitRack(stageRack(-24.0f)).ok());
    other.start();
    CHECK(pathMap(other.graph.latencyReport()) == pathMap(before));
    CHECK(delayMap(other.graph.latencyReport()) == delayMap(before));

    // El enlace está en la entrada de cada canal del plan: un ChannelInput por lane de cada canal activo, que salen del
    // mismo bucle que enlaza PlanStep::stageGain (el del bus ch3 lo mide el audio; el de ch1 y ch2, entradas físicas,
    // va sin carril y lo compone el motor: plan B, WS-215); ninguno del inactivo. WS-215: ningún punto de la salida
    // de la cadena.
    const auto meters = readAll(host);
    for (const auto& [channel, lanes] : std::map<std::uint32_t, int>{{1, 1}, {2, 1}, {3, 2}})
        for (int lane = 0; lane < lanes; ++lane)
        {
            INFO("ch" << channel << " lane " << lane);
            CHECK(meters.count({kMeterPointChannelInput, channel, static_cast<std::uint16_t>(lane)}) == 1);
            CHECK(meters.count({MeterPoint::RetiredChainOutput, channel, static_cast<std::uint16_t>(lane)}) == 0);
        }
    CHECK(meters.count({kMeterPointChannelInput, 4, 0}) == 0);

    // La vista de main: una etapa por canal descrito, con el valor publicado.
    const HostControls controls = host.graph.controls();
    REQUIRE(controls.stages.size() == 3);
    for (std::size_t i = 0; i < 3; ++i)
    {
        CHECK(controls.stages[i].channel == ChannelId{static_cast<std::uint32_t>(i + 1)});
        CHECK(controls.stages[i].inputGainDb == 6.0f);
    }
}

TEST_CASE("stage: input gain reaches chain keys taps and panic dry", "[ws211a][graph][signal]")
{
    // ch1 (entrada 1 a 0,25): pl1 invierte la polaridad (procesado = −x, seco = +x) y un envío toma desde su ENTRADA
    // (WS-164, `from: "in"`) hacia el bus ch3. ch2 (entrada 2 en silencio) es libre: su pl2 recibe como key la entrada
    // de ch1 (`ch1.in` -> pl2:sidechain).
    GraphHost host(64, 2, 3);
    host.addPlugin(1, 1, lat(0, -1.0f));
    FakePlugin::Config keyed = lat(0);
    keyed.sidechainChannels = 1;
    FakePlugin& pl2 = host.addPlugin(2, 1, keyed);
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1});
    SendStrip fromInput = sendToBus(1, 3);
    fromInput.tap = inNode(1);
    ch1.sends = {fromInput};
    ChannelStrip ch2 = linearChannel(2, {2}, {2}, {2});
    ch2.routing = {{inNode(2), plNode(2), InputPort::Main},
                   {inNode(1), plNode(2), InputPort::Sidechain},
                   {plNode(2), preNode(2), InputPort::Main}};
    REQUIRE(host.commitRack({{ch1, ch2, busChannel(3, 1, {3}, {})}}).ok());
    host.start();
    const InputFn input = constantInputs({0.25f, 0.0f});

    host.render(12, input);
    auto meters = readAll(host);
    CHECK(peakOf(meters, kMeterPointChannelInput, 1) == -1.0f);  // entrada física: lo compone el motor (plan B)
    CHECK(peakOf(meters, MeterPoint::PluginOutput, 1) == 0.25f); // lo que llega a pl1 (ganancia 1 en valor absoluto)
    CHECK(pl2.sidechainPeak() == 0.25f);
    CHECK(host.out(1).back() == -0.25f);
    CHECK(host.out(3).back() == 0.25f);

    // +6 dB de entrada: todo lo que sale de la entrada de ch1 se duplica.
    host.graph.setChannelStageControl({ChannelId{1}, kDouble});
    host.render(20, input);
    meters = readAll(host);
    CHECK(peakOf(meters, MeterPoint::PluginOutput, 1) == Approx(0.5f).epsilon(1e-5)); // entrada del primer plugin
    CHECK(pl2.sidechainPeak() == Approx(0.5f).epsilon(1e-5));                         // key tomada de ch1.in
    CHECK(host.out(1).back() == Approx(-0.5f).epsilon(1e-5));
    CHECK(host.out(3).back() == Approx(0.5f).epsilon(1e-5)); // toma `from: "in"`
    CHECK(host.out(2).back() == 0.0f);                       // la key no suena por ch2

    // PÁNICO: el seco de ch1 (+x, sin pl1) lleva la ganancia de entrada; el envío a bus se calla.
    host.graph.setPanic(true);
    host.render(20, input);
    CHECK(host.out(1).back() == Approx(0.5f).epsilon(1e-5));
    CHECK(host.out(3).back() == 0.0f);
    host.graph.setPanic(false);
    host.render(20, input);
    CHECK(host.out(1).back() == Approx(-0.5f).epsilon(1e-5));
}

TEST_CASE("stage: unity gain is bit exact", "[ws211a][graph][signal]")
{
    // Dos hosts iguales con un seno: A nunca toca la ganancia de entrada; B la mueve (canal y bus) y la devuelve a
    // 0 dB. Acabada la rampa, B es A bit a bit; y A es la entrada retrasada 16 muestras bit a bit.
    const auto build = [](GraphHost& host)
    {
        host.addPlugin(1, 1, lat(16));
        host.addPlugin(2, 1, lat(0));
        ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1});
        ch1.sends = {sendToBus(1, 2, true)};
        REQUIRE(host.commitRack({{ch1, busChannel(2, 1, {2}, {2})}}).ok());
        host.start();
    };
    GraphHost a(64, 1, 2);
    GraphHost b(64, 1, 2);
    build(a);
    build(b);
    const InputFn input = sine(997.0, 0.3f);
    a.render(4, input);
    b.render(4, input);
    b.graph.setChannelStageControl({ChannelId{1}, 12.0f});
    b.graph.setChannelStageControl({ChannelId{2}, -24.0f});
    a.render(10, input);
    b.render(10, input);
    b.graph.setChannelStageControl({ChannelId{1}, 0.0f});
    b.graph.setChannelStageControl({ChannelId{2}, 0.0f});
    const auto back = static_cast<std::size_t>(b.position());
    a.render(20, input);
    b.render(20, input);

    // Acabada la rampa en los dos canales y pasada la latencia de pl1 (16): la de entrada suena 16 muestras después.
    const std::size_t settled = back + static_cast<std::size_t>(rampSamples()) + 64;
    bool same = true;
    for (int channel = 1; channel <= 2; ++channel)
        for (std::size_t t = settled; t < a.out(channel).size(); ++t)
            same = same && a.out(channel)[t] == b.out(channel)[t];
    CHECK(same);
    bool delayed = true;
    for (std::size_t t = 128; t < a.out(1).size(); ++t)
        delayed = delayed && a.out(1)[t] == a.in(1)[t - 16] && a.out(2)[t] == a.in(1)[t - 16];
    CHECK(delayed);
}

TEST_CASE("stage: bus input gain", "[ws211a][graph][signal]")
{
    // ch1 (0,1) y ch2 (0,15) envían post-fader al bus mono ch3: su entrada (una Suma) vale 0,25.
    GraphHost host(64, 2, 3);
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {});
    ch1.sends = {sendToBus(1, 3)};
    ChannelStrip ch2 = linearChannel(2, {2}, {2}, {});
    ch2.sends = {sendToBus(2, 3)};
    REQUIRE(host.commitRack({{ch1, ch2, busChannel(3, 1, {3}, {})}}).ok());
    host.start();
    host.graph.setStageMeters(true); // medición de etapas bajo demanda
    const InputFn input = constantInputs({0.1f, 0.15f});
    host.render(12, input);
    CHECK(host.out(3).back() == Approx(0.25f).epsilon(1e-6));

    host.graph.setChannelStageControl({ChannelId{3}, kDouble});
    host.render(20, input);
    auto meters = readAll(host);
    CHECK(host.out(3).back() == Approx(0.5f).epsilon(1e-5)); // la suma de los envíos, duplicada
    CHECK(peakOf(meters, kMeterPointChannelInput, 3) == Approx(0.5f).epsilon(1e-5));
    CHECK(host.out(1).back() == 0.1f); // los canales que envían, intactos
    CHECK(host.out(2).back() == 0.15f);

    // De vuelta a 0 dB: la suma tal cual, también en su medidor.
    host.graph.setChannelStageControl({ChannelId{3}, 0.0f});
    host.render(20, input);
    readAll(host); // descarta los picos de la rampa de bajada
    host.render(4, input);
    meters = readAll(host);
    CHECK(host.out(3).back() == Approx(0.25f).epsilon(1e-5));
    CHECK(peakOf(meters, kMeterPointChannelInput, 3) == Approx(0.25f).epsilon(1e-5));
}

TEST_CASE("stage: ramp has no step", "[ws211a][graph][ramp]")
{
    // Continua de 0,01: de −24 a +12 dB (×0,063 -> ×3,98) en la rampa de host de 10 ms (480 muestras a 48 kHz).
    GraphHost host(64, 1, 1);
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {})}}).ok());
    host.graph.setChannelStageControl({ChannelId{1}, -24.0f}); // callback parado: en el acto
    host.start();
    const InputFn input = constantInputs({0.01f});
    host.render(10, input);
    const auto& out = host.out(1);
    const float low = 0.01f * gainOf(-24.0f);
    const float high = 0.01f * gainOf(12.0f);
    const auto ramp = static_cast<std::size_t>(rampSamples());
    REQUIRE(ramp == 480);
    CHECK(out.back() == Approx(low).epsilon(1e-6));

    SECTION("input gain from -24 to +12 dB")
    {
        const auto at = static_cast<std::size_t>(host.position());
        host.graph.setChannelStageControl({ChannelId{1}, 12.0f});
        host.render(20, input);
        const float step = (high - low) / static_cast<float>(ramp);
        CHECK(maxStep(out, at - 64, out.size()) <= step * kStepTolerance);
        CHECK(out[at] > out[at - 1]);                            // la rampa empieza en la primera muestra del bloque
        CHECK(out[at] - out[at - 1] <= step * kStepTolerance);   // sin salto al empezar
        CHECK(out[at + ramp - 1] == Approx(high).epsilon(1e-6)); // llega en 10 ms exactos
        CHECK(out[at + ramp - 2] < high * 0.999f);
        CHECK(out.back() == Approx(high).epsilon(1e-6));
    }
    SECTION("input gain from +12 to -24 dB")
    {
        // WS-215: antes esta sección movía la ganancia de salida de la cadena; la bajada se comprueba con la de
        // entrada.
        host.graph.setChannelStageControl({ChannelId{1}, 12.0f});
        host.render(20, input);
        const auto at = static_cast<std::size_t>(host.position());
        host.graph.setChannelStageControl({ChannelId{1}, -24.0f});
        host.render(20, input);
        const float top = 0.01f * gainOf(12.0f);
        const float bottom = 0.01f * gainOf(-24.0f);
        const float step = (top - bottom) / static_cast<float>(ramp);
        CHECK(out[at - 1] == Approx(top).epsilon(1e-6));
        CHECK(maxStep(out, at - 64, out.size()) <= step * kStepTolerance);
        CHECK(out[at + ramp - 1] == Approx(bottom).epsilon(1e-5));
        CHECK(out[at + ramp - 2] > bottom * 1.001f);
    }
}

TEST_CASE("stage: control survives recompile", "[ws211a][graph][ramp]")
{
    // ch1 (continua de 0,01) mueve su ganancia de entrada de 0 a +12 dB; a mitad de rampa se añade un plugin a ch2
    // (commit con transición local: ch1 no cambia). La rampa sigue donde iba, con el mismo bloque, y acaba a los 10 ms.
    GraphHost host(64, 2, 2);
    host.addPlugin(1, 1, lat(0));
    const RackLayout before{{linearChannel(1, {1}, {1}, {}), linearChannel(2, {2}, {2}, {})}};
    const RackLayout after{{linearChannel(1, {1}, {1}, {}), linearChannel(2, {2}, {2}, {1})}};
    REQUIRE(host.commitRack(before).ok());
    host.start();
    const InputFn input = constantInputs({0.01f, 0.2f});
    host.render(4, input);
    const graph_detail::ChannelStageBlock* block = host.graph.stageBlock(ChannelId{1});
    REQUIRE(block != nullptr);
    const auto ramp = rampSamples();

    const auto at = static_cast<std::size_t>(host.position());
    host.graph.setChannelStageControl({ChannelId{1}, 12.0f});
    host.render(2, input);
    CHECK(block->input.ramp.remaining == ramp - 128);
    const std::uint64_t transitions = host.graph.transitionBlocks();
    REQUIRE(host.commitRack(after).ok());
    host.render(2, input); // bloque k (escenifica y funde de salida) y k+1 (adopta y funde de entrada)
    CHECK(host.graph.transitionBlocks() == transitions + 1);
    CHECK(host.graph.stageBlock(ChannelId{1}) == block); // el grafo nuevo hereda el bloque estable
    CHECK(block->input.ramp.remaining == ramp - 256);    // la rampa no se reinició
    host.render(10, input);
    CHECK(block->input.ramp.steady());

    const auto& out = host.out(1);
    const float low = 0.01f;
    const float high = 0.01f * gainOf(12.0f);
    const float step = (high - low) / static_cast<float>(ramp);
    const auto r = static_cast<std::size_t>(ramp);
    CHECK(maxStep(out, at, out.size()) <= step * kStepTolerance);
    CHECK(out[at + r - 1] == Approx(high).epsilon(1e-6)); // acaba a los 10 ms del cambio, no 10 ms después del commit
    CHECK(out[at + r - 2] < high * 0.999f);
    CHECK(host.out(2).back() == 0.2f); // ch2 con su plugin nuevo (retardo 0, ganancia 1)
}

TEST_CASE("meters: channel input", "[ws211a][graph][meters]")
{
    // ch1 estéreo (continua de 0,4) con pl1 a ×0,5: entrada +6 (×2) y fader −6 (×0,5); envío post-fader al bus mono
    // ch2 (salida 3) con +6 de entrada. WS-215: sin la ganancia de salida de la cadena ni su medidor ChainOutput.
    GraphHost host(64, 2, 3);
    host.addPlugin(1, 2, lat(0, 0.5f));
    ChannelStrip ch1 = linearChannel(1, {1, 2}, {1, 2}, {1});
    ch1.sends = {sendToBus(1, 2)};
    REQUIRE(host.commitRack({{ch1, busChannel(2, 1, {3}, {})}}).ok());
    host.graph.setChannelStageControl({ChannelId{1}, kDouble});
    host.graph.setChannelControl({ChannelId{1}, -kDouble, false});
    host.graph.setChannelStageControl({ChannelId{2}, kDouble});
    host.graph.setStageMeters(true); // medición de etapas bajo demanda
    host.start();
    host.render(400, constantInputs({0.4f, 0.4f})); // 533 ms: el RMS (300 ms) ya se acerca al valor

    std::vector<MeterReading> readings(16);
    REQUIRE(host.graph.meters().meterCount() == 8);
    REQUIRE(host.graph.meters().readMeters(readings) == 8);
    const auto check = [&readings](std::size_t i, MeterPoint point, std::uint32_t owner, int lane, float peak)
    {
        INFO("lectura " << i);
        CHECK(readings[i].key.point == point);
        CHECK(readings[i].key.owner == owner);
        CHECK(readings[i].key.lane == lane);
        CHECK(readings[i].peak == Approx(peak).epsilon(1e-5));
        CHECK(readings[i].rms > 0.7f * peak);
        CHECK(readings[i].rms <= peak * 1.0001f);
    };
    // Primero los puntos de siempre (sus índices no cambian) y al final los de etapa, por canal y lane. El ChannelInput
    // de ch1 (entradas físicas) no lo mide el grafo: sale sin carril, con 0 (hay dato: la medición está encendida), y
    // lo compone el motor (plan B de ADR-0017; Ws211HostTests.cpp).
    check(0, MeterPoint::ChannelPost, 1, 0, 0.2f); // entrada ×2, pl1 ×0,5 y fader ×0,5
    check(1, MeterPoint::ChannelPost, 1, 1, 0.2f);
    check(2, MeterPoint::ChannelPost, 2, 0, 0.4f);
    check(3, MeterPoint::PluginOutput, 1, 0, 0.4f); // entrada ×2 y pl1 ×0,5
    check(4, MeterPoint::PluginOutput, 1, 1, 0.4f);
    for (const std::size_t i : {std::size_t{5}, std::size_t{6}})
    {
        INFO("lectura " << i);
        CHECK(readings[i].key.point == kMeterPointChannelInput);
        CHECK(readings[i].key.owner == 1);
        CHECK(readings[i].key.lane == i - 5);
        CHECK(readings[i].peak == 0.0f);
        CHECK(readings[i].rms == 0.0f);
    }
    check(7, kMeterPointChannelInput, 2, 0, 0.4f); // bus: (0,2 + 0,2) / 2 del envío estéreo -> mono, ×2

    // Con el pánico, ChannelPost mide lo que suena: el seco de la entrada (con la de entrada) × el fader.
    host.graph.setPanic(true);
    host.render(30, constantInputs({0.4f, 0.4f}));
    const auto meters = readAll(host);
    CHECK(peakOf(meters, MeterPoint::ChannelPost, 1, 0) == Approx(0.4f).epsilon(1e-5)); // seco × fader
}

TEST_CASE("stage: meters on demand switch without click or stale reading", "[ws211a][graph][meters]")
{
    // Dos hosts iguales (ch1 con un plugin y envío pre-fader al bus ch2): A enciende y apaga la medición de etapas en
    // caliente; B nunca. Las dos mueven las mismas ganancias en los mismos bloques: el audio es el mismo bit a bit (la
    // medición no toca la señal). Apagada, los puntos de etapa salen «sin dato» (kMeterNoData = -1), no silencio; al
    // encender, «sin dato» hasta que termina el primer bloque y ese primer bloque ya trae su valor exacto (pico y RMS
    // de ese bloque, sin restos de un encendido anterior). WS-215: se comprueba con el ChannelInput del bus (una suma,
    // medida en el audio) en lugar del ChainOutput retirado; el de ch1 (entrada física, sin carril) sigue la misma
    // regla de «sin dato».
    const auto build = [](GraphHost& host)
    {
        host.addPlugin(1, 1, lat(0));
        ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1});
        ch1.sends = {sendToBus(1, 2, true)};
        REQUIRE(host.commitRack({{ch1, busChannel(2, 1, {2}, {})}}).ok());
        host.start();
    };
    GraphHost a(64, 1, 2);
    GraphHost b(64, 1, 2);
    build(a);
    build(b);
    const InputFn input = constantInputs({0.5f});
    const auto both = [&](int blocks)
    {
        a.render(blocks, input);
        b.render(blocks, input);
    };
    const auto stage = [&](float busDb)
    {
        for (GraphHost* host : {&a, &b})
            host->graph.setChannelStageControl({ChannelId{2}, busDb});
    };
    const auto noData = [](const std::map<MeterIndex, MeterReading>& meters, MeterPoint point, std::uint32_t owner)
    {
        const auto it = meters.find({point, owner, 0});
        return it != meters.end() && !hasMeterData(it->second) && it->second.peak == kMeterNoData &&
               it->second.rms == kMeterNoData;
    };

    CHECK_FALSE(a.graph.stageMeters()); // apagada por defecto
    both(12);
    auto meters = readAll(a);
    CHECK(noData(meters, kMeterPointChannelInput, 1));         // entrada física (la compone el motor)
    CHECK(noData(meters, kMeterPointChannelInput, 2));         // la entrada del bus (una suma)
    CHECK(peakOf(meters, MeterPoint::ChannelPost, 1) == 0.5f); // los puntos de siempre, igual que antes

    // Apagada, la ganancia suena igual (rampa incluida).
    stage(-kDouble);
    both(20);
    CHECK(a.out(2).back() == Approx(0.25f).epsilon(1e-5));
    CHECK(a.out(1).back() == 0.5f);

    // Encender: «sin dato» hasta el primer bloque; tras él, el valor exacto de ese bloque.
    a.graph.setStageMeters(true);
    CHECK(a.graph.stageMeters());
    meters = readAll(a);
    CHECK(noData(meters, kMeterPointChannelInput, 2));
    CHECK(noData(meters, kMeterPointChannelInput, 1));
    both(1);
    meters = readAll(a);
    CHECK(peakOf(meters, kMeterPointChannelInput, 2) == Approx(0.25f).epsilon(1e-5));
    CHECK(meters.at({kMeterPointChannelInput, 2, 0}).rms == Approx(0.25f).epsilon(1e-5)); // RMS del bloque, no 0
    CHECK(hasMeterData(meters.at({kMeterPointChannelInput, 1, 0}))); // con dato (0): el motor pone el valor

    // Encendida, sigue la ganancia.
    stage(0.0f);
    both(20);
    readAll(a);
    both(4);
    meters = readAll(a);
    CHECK(peakOf(meters, kMeterPointChannelInput, 2) == 0.5f);

    // Apagar: «sin dato» en el acto, sin esperar a un bloque.
    a.graph.setStageMeters(false);
    meters = readAll(a);
    CHECK(noData(meters, kMeterPointChannelInput, 2));
    CHECK(noData(meters, kMeterPointChannelInput, 1));

    // Bajar −6 dB con la medición apagada y volver a encender: el primer bloque mide 0,25 (pico y RMS), no el 0,5 que
    // quedó en el medidor del encendido anterior.
    stage(-kDouble);
    both(20);
    a.graph.setStageMeters(true);
    both(1);
    meters = readAll(a);
    CHECK(peakOf(meters, kMeterPointChannelInput, 2) == Approx(0.25f).epsilon(1e-5));
    CHECK(meters.at({kMeterPointChannelInput, 2, 0}).rms == Approx(0.25f).epsilon(1e-5));

    // Encender y apagar en caliente nunca tocó el audio: A == B bit a bit en las dos salidas.
    CHECK(a.out(1) == b.out(1));
    CHECK(a.out(2) == b.out(2));
    CHECK(a.out(1).size() == static_cast<std::size_t>(a.position()));
}

TEST_CASE("stage: plan step keeps its size", "[ws211a][graph]")
{
    // QA C1 (3.ª ronda): la ganancia de etapa es un índice de 4 bytes en el hueco de alineación tras `panicDelay` (una
    // tabla lateral en CompiledGraph), así que PlanStep mide lo mismo que antes de WS-211 (db35be3: 144 bytes en 64
    // bits). Un puntero más por paso se veía en el render del anexo F (06-measure-3.log).
    if constexpr (sizeof(void*) == 8)
        CHECK(sizeof(graph_detail::PlanStep) == 144);
    CHECK(graph_detail::PlanStep{}.stageGain == graph_detail::kNoIndex);
}

TEST_CASE("stage: two changes during a ramp have no step", "[ws211a][graph][ramp]")
{
    // QA H7: de 0 a +12 dB y, a mitad de esa rampa, a −24 dB. La segunda rampa sale del valor en curso (sin salto),
    // dura otros 10 ms y el mayor incremento entre muestras no pasa del paso de la más empinada de las dos.
    GraphHost host(64, 1, 1);
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {})}}).ok());
    host.start();
    const InputFn input = constantInputs({0.01f});
    host.render(4, input);
    const auto& out = host.out(1);
    const auto ramp = static_cast<std::size_t>(rampSamples());
    const auto at = static_cast<std::size_t>(host.position());
    host.graph.setChannelStageControl({ChannelId{1}, 12.0f});
    host.render(2, input); // 128 de las 480 muestras de la primera rampa
    const auto at2 = static_cast<std::size_t>(host.position());
    const float reached = out[at2 - 1];
    host.graph.setChannelStageControl({ChannelId{1}, -24.0f});
    host.render(20, input);

    const float step1 = 0.01f * (gainOf(12.0f) - 1.0f) / static_cast<float>(ramp);
    const float step2 = (reached - 0.01f * gainOf(-24.0f)) / static_cast<float>(ramp);
    CHECK(reached > 0.01f);
    CHECK(reached < 0.01f * gainOf(12.0f));
    CHECK(maxStep(out, at - 1, out.size()) <= std::max(step1, step2) * kStepTolerance);
    CHECK(out[at2] < reached); // cambia de sentido en la primera muestra del bloque, sin pasarse
    CHECK(*std::max_element(out.begin() + static_cast<std::ptrdiff_t>(at2), out.end()) <= reached);
    CHECK(out[at2 + ramp - 1] == Approx(0.01f * gainOf(-24.0f)).epsilon(1e-5)); // 10 ms desde el segundo cambio
    CHECK(out[at2 + ramp - 2] > 0.01f * gainOf(-24.0f) * 1.001f);
}

TEST_CASE("stage: invalid values are rejected or saturated", "[ws211a][graph][range]")
{
    // QA H10: setChannelStageControl rechaza NaN (la ganancia no cambia) y satura lo que sale de −24…+12 dB, ±inf
    // incluido.
    GraphHost host(64, 1, 1);
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {})}}).ok());
    host.start();
    const auto stage = [&host]
    {
        const auto stages = host.graph.controls().stages;
        REQUIRE(stages.size() == 1);
        return stages[0].inputGainDb;
    };
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
    constexpr float kInf = std::numeric_limits<float>::infinity();
    host.graph.setChannelStageControl({ChannelId{1}, 6.0f});
    CHECK(stage() == 6.0f);
    host.graph.setChannelStageControl({ChannelId{1}, kNaN});
    CHECK(stage() == 6.0f); // NaN: rechazado
    host.graph.setChannelStageControl({ChannelId{1}, -kInf});
    CHECK(stage() == -24.0f); // ±inf: saturado
    host.graph.setChannelStageControl({ChannelId{1}, -1.0e9f});
    CHECK(stage() == -24.0f);
    host.graph.setChannelStageControl({ChannelId{1}, kInf});
    CHECK(stage() == 12.0f);
    host.graph.setChannelStageControl({ChannelId{1}, 100.0f});
    CHECK(stage() == 12.0f);
    host.graph.setChannelStageControl({ChannelId{1}, kNaN});
    CHECK(stage() == 12.0f);
    host.render(20, constantInputs({0.01f}));
    CHECK(host.out(1).back() == Approx(0.01f * gainOf(12.0f)).epsilon(1e-5));
    CHECK(std::all_of(host.out(1).begin(), host.out(1).end(), [](float v) { return std::isfinite(v); }));
}

TEST_CASE("stage: golden render with send order and panic at unity", "[ws211a][graph][signal]")
{
    // QA H8: el ejecutor aplica el fader y los envíos donde lo hacía antes de WS-211 (dentro del `switch`) y el cruce
    // del pánico pasa al caso Sum (sólo los pre lo llevan). Este test fija, con todo a 0 dB, el orden y las rampas
    // frente a un modelo. No demuestra la igualdad con el binario anterior (QA, 2.ª pasada, N1): esa se apoya en que
    // los casos ChannelTrim y Send del ejecutor son idénticos a los de db35be3. Los valores de oro se calculan aquí con
    // la misma aritmética del ejecutor (no se pueden generar con el binario base, que no tiene este test): entrada
    // diádica exacta, pl1 = −x retrasado 16, seco = x retrasado 16 (panicDelay), rampas del pánico de kPanicRampMs con
    // LinearRamp, cruce (1 − m)·procesado + m·seco y envíos a bus × su rampa hacia 0 y vuelta. ch1: pl1 (16 muestras,
    // polaridad invertida), envío PRE-fader al bus ch2 (salida 2) y POST-fader al ch3 (salida 3).
    GraphHost host(64, 1, 3);
    host.addPlugin(1, 1, lat(16, -1.0f));
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1});
    ch1.sends = {sendToBus(1, 2, true), sendToBus(2, 3)};
    REQUIRE(host.commitRack({{ch1, busChannel(2, 1, {2}, {}), busChannel(3, 1, {3}, {})}}).ok());
    host.start();
    const auto x = [](std::int64_t n) { return static_cast<float>(static_cast<int>(n % 61) - 30) / 64.0f; };
    const InputFn input = [&x](int, std::int64_t n) { return x(n); };
    host.render(8, input);
    host.graph.setPanic(true);
    host.render(16, input);
    host.graph.setPanic(false);
    host.render(16, input);

    constexpr std::int64_t kOn = 8 * 64;
    constexpr std::int64_t kOff = 24 * 64;
    const int panicRamp = graph_detail::panicRampSamples(48000.0);
    graph_detail::LinearRamp cross{0.0f, 0.0f, 0.0f, 0};
    graph_detail::LinearRamp send{1.0f, 1.0f, 0.0f, 0};
    bool crossAudible = false;
    bool sendSteady = true;
    std::size_t mismatches = 0;
    std::size_t compared = 0;
    for (std::int64_t t = 0; t < host.position(); ++t)
    {
        if (t % 64 == 0)
        {
            if (t == kOn || t == kOff)
            {
                cross.retarget(t == kOn ? 1.0f : 0.0f, panicRamp);
                send.retarget(t == kOn ? 0.0f : 1.0f, panicRamp);
            }
            crossAudible = cross.current != 0.0f || !cross.steady(); // ChannelPanicBlock::audible(), una vez por bloque
            sendSteady = send.steady();                              // applyRampedGain decide por bloque
        }
        const float wet = t >= 16 ? -x(t - 16) : 0.0f;
        const float dry = t >= 16 ? x(t - 16) : 0.0f;
        float pre = wet;
        if (crossAudible)
        {
            const float m = cross.next();
            pre = (1.0f - m) * wet + m * dry;
        }
        float sent = pre;
        if (sendSteady)
            sent = send.current == 0.0f ? 0.0f : (send.current == 1.0f ? pre : pre * send.current);
        else
            sent = pre * send.next();
        if (t < 256)
            continue; // fundido de arranque y relleno del retardo de pl1
        const auto i = static_cast<std::size_t>(t);
        ++compared;
        const bool same = host.out(1)[i] == pre && host.out(2)[i] == sent && host.out(3)[i] == sent;
        if (!same && mismatches++ == 0)
            FAIL_CHECK("primera diferencia en la muestra " << t << ": salida 1 " << host.out(1)[i] << " (oro " << pre
                                                           << "), 2 " << host.out(2)[i] << ", 3 " << host.out(3)[i]
                                                           << " (oro " << sent << ")");
    }
    CHECK(compared == static_cast<std::size_t>(host.position() - 256));
    CHECK(mismatches == 0);
}
