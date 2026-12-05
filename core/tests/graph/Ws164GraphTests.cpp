// Tests de WS-164 en el grafo (ADR-0013 dec. 6 y 8): salida de un canal a un bus (`outBus`: trim -> entrada del bus) y
// toma intermedia de los envíos (`tap`: la entrada, un plugin o un Sum del propio canal). Descripción (describeRack),
// forma del canal en el Rack, ciclos, PDC con impulsos (como T06/T07), transición local (como T14) y pánico (4f no
// atraviesa los Send). Fakes de retardo puro con ganancia, sin dispositivo. Nombres de TEST_CASE en ASCII.

#include "GraphHost.h"
#include "graph/GraphCompiler.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::test;
using Catch::Approx;

namespace
{
bool hasConnection(const GraphDescription& desc, Connection connection)
{
    return std::find(desc.connections.begin(), desc.connections.end(), connection) != desc.connections.end();
}

/// ¿Alguna conexión llega al Send `send`? Devuelve su origen (o un id inválido).
NodeId sourceOf(const GraphDescription& desc, NodeId send)
{
    for (const auto& c : desc.connections)
        if (c.to == send)
            return c.from;
    return NodeId{};
}

const NodeDesc* findNode(const GraphDescription& desc, NodeId id)
{
    for (const auto& node : desc.nodes)
        if (node.id == id)
            return &node;
    return nullptr;
}

SendStrip tappedSend(std::uint32_t nd, std::uint32_t bus, NodeId tap, bool preFader = false)
{
    SendStrip send = sendToBus(nd, bus, preFader);
    send.tap = tap;
    return send;
}

float dcHalf(int, std::int64_t)
{
    return 0.5f;
}

/// Paso del plan compilado de `node` (nullptr si no está en el plan).
const graph_detail::PlanStep* stepOf(const CompiledGraph& graph, NodeId node)
{
    for (const auto& step : graph.steps)
        if (step.id == node)
            return &step;
    return nullptr;
}
} // namespace

TEST_CASE("describeRack: out bus adds trim to bus input", "[ws164][graph][rack]")
{
    ChannelStrip voice = linearChannel(1, {1}, {}, {1});
    voice.outBus = ChannelId{3};
    const ChannelStrip guitar = linearChannel(2, {2}, {1, 2}, {});
    const ChannelStrip group = busChannel(3, 2, {1, 2}, {});
    const GraphDescription desc = describeRack({{voice, guitar, group}});

    // Una conexión más hacia la entrada del bus (un Sum), sin nodo nuevo; la salida física del canal sigue descrita
    // aunque `out` esté vacío (ids estables).
    CHECK(hasConnection(desc, {trimNode(1), inNode(3), InputPort::Main}));
    CHECK(hasConnection(desc, {trimNode(1), outNode(1), InputPort::Main}));
    REQUIRE(findNode(desc, outNode(1)) != nullptr);
    CHECK(findNode(desc, outNode(1))->physicalChannels.empty());
    ChannelStrip direct = voice;
    direct.outBus = ChannelId{};
    const GraphDescription without = describeRack({{direct, guitar, group}});
    CHECK(desc.nodes == without.nodes);
    CHECK(desc.connections.size() == without.connections.size() + 1);
    CHECK_FALSE(hasConnection(without, {trimNode(1), inNode(3), InputPort::Main}));
    // El ancho se adapta en la conexión: canal mono, bus estéreo (1 -> 2 duplica, ADR-0006 §3).
    CHECK(findNode(desc, trimNode(1))->numChannels == 1);
    CHECK(findNode(desc, inNode(3))->numChannels == 2);

    // D9: salida física y grupo a la vez.
    ChannelStrip both = voice;
    both.outputs = {1, 2};
    const GraphDescription twoWays = describeRack({{both, guitar, group}});
    CHECK(hasConnection(twoWays, {trimNode(1), inNode(3), InputPort::Main}));
    CHECK(hasConnection(twoWays, {trimNode(1), outNode(1), InputPort::Main}));
    CHECK(findNode(twoWays, outNode(1))->physicalChannels == std::vector<int>{1, 2});

    // Un canal de entrada no es un destino de salida: no se describe nada.
    ChannelStrip toInput = voice;
    toInput.outBus = ChannelId{2};
    CHECK_FALSE(hasConnection(describeRack({{toInput, guitar, group}}), {trimNode(1), inNode(2), InputPort::Main}));

    // Un bus también sale a otro bus (Batería -> Máster).
    ChannelStrip drums = busChannel(4, 2, {}, {});
    drums.outBus = ChannelId{3};
    CHECK(hasConnection(describeRack({{voice, guitar, group, drums}}), {trimNode(4), inNode(3), InputPort::Main}));
}

TEST_CASE("describeRack: inactive out bus is skipped", "[ws164][graph][rack]")
{
    ChannelStrip voice = linearChannel(1, {1}, {1, 2}, {});
    voice.outBus = ChannelId{3};
    ChannelStrip group = busChannel(3, 2, {1, 2}, {});
    group.active = false; // por encima del límite de la edición: no procesa
    const GraphDescription desc = describeRack({{voice, group}});
    CHECK(findNode(desc, inNode(3)) == nullptr);
    CHECK_FALSE(hasConnection(desc, {trimNode(1), inNode(3), InputPort::Main}));
    CHECK(hasConnection(desc, {trimNode(1), outNode(1), InputPort::Main})); // suena por su `out`
    for (const auto& c : desc.connections)
    {
        CHECK(findNode(desc, c.from) != nullptr);
        CHECK(findNode(desc, c.to) != nullptr);
    }

    // Un canal inactivo con salida a un bus activo no describe nada suyo.
    voice.active = false;
    group.active = true;
    const GraphDescription silent = describeRack({{voice, group}});
    CHECK(findNode(silent, trimNode(1)) == nullptr);
    CHECK_FALSE(hasConnection(silent, {trimNode(1), inNode(3), InputPort::Main}));
}

TEST_CASE("describeRack: send tap from sum plugin and input", "[ws164][graph][rack][tap]")
{
    // ch1 libre: in -> pl1 (x0,5) y in -> pl2 (x0,25) se unen en nd5; nd5 -> pl3 (x-1) -> pre -> out 1.
    // Tres envíos a tres buses: tras la Suma (nd5), tras pl1 y desde la entrada (pre-fader).
    GraphRig rig(64, 1, 4);
    rig.addPlugin(1, 1, lat(0, 0.5f));
    rig.addPlugin(2, 1, lat(0, 0.25f));
    rig.addPlugin(3, 1, lat(0, -1.0f));
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1, 2, 3});
    ch1.nodes = {{ndNode(5), NodeKind::Sum, 0, {}, 1, ChannelId{1}}};
    ch1.routing = {{inNode(1), plNode(1), InputPort::Main}, {plNode(1), ndNode(5), InputPort::Main},
                   {inNode(1), plNode(2), InputPort::Main}, {plNode(2), ndNode(5), InputPort::Main},
                   {ndNode(5), plNode(3), InputPort::Main}, {plNode(3), preNode(1), InputPort::Main}};
    ch1.sends = {tappedSend(10, 2, ndNode(5)), tappedSend(11, 3, plNode(1)), tappedSend(12, 4, inNode(1), true)};
    const RackLayout rack{{ch1, busChannel(2, 1, {2}, {}), busChannel(3, 1, {3}, {}), busChannel(4, 1, {4}, {})}};

    const GraphDescription desc = describeRack(rack);
    CHECK(sourceOf(desc, ndNode(10)) == ndNode(5));
    CHECK(sourceOf(desc, ndNode(11)) == plNode(1));
    CHECK(sourceOf(desc, ndNode(12)) == inNode(1));
    CHECK_FALSE(hasConnection(desc, {trimNode(1), ndNode(10), InputPort::Main}));
    CHECK_FALSE(hasConnection(desc, {preNode(1), ndNode(12), InputPort::Main}));

    // Con audio: cada bus recibe la señal del punto elegido (todas las latencias son 0: llega en la muestra 0).
    REQUIRE(rig.commitRack(rack).ok());
    const Capture out = rig.render(2, impulseAt({1}));
    CHECK(nonZero(out[0]) == std::map<std::int64_t, float>{{0, -0.75f}}); // canal: (0,5 + 0,25) x -1
    CHECK(nonZero(out[1]) == std::map<std::int64_t, float>{{0, 0.75f}});  // tras la Suma
    CHECK(nonZero(out[2]) == std::map<std::int64_t, float>{{0, 0.5f}});   // tras pl1
    CHECK(nonZero(out[3]) == std::map<std::int64_t, float>{{0, 1.0f}});   // la entrada, sin procesar
}

TEST_CASE("describeRack: missing tap falls back to classic tap", "[ws164][graph][rack][tap]")
{
    // Canal lineal: una toma en un plugin que no está en su cadena (inactivo por el límite o faltante: el motor lo
    // quita de `chain`) cae a la toma clásica en vez de quedarse muda: trim si es post, pre si es pre-fader.
    ChannelStrip ch1 = linearChannel(1, {1}, {1, 2}, {1, 2});
    ch1.sends = {tappedSend(10, 4, plNode(9)), tappedSend(11, 4, plNode(9), true)};
    const ChannelStrip ch2 = linearChannel(2, {2}, {1, 2}, {3});
    const ChannelStrip bus = busChannel(4, 2, {1, 2}, {});
    GraphDescription desc = describeRack({{ch1, ch2, bus}});
    CHECK(sourceOf(desc, ndNode(10)) == trimNode(1));
    CHECK(sourceOf(desc, ndNode(11)) == preNode(1));

    // Un nodo de OTRO canal (pl3 es de ch2) tampoco vale como toma; ni el pre o el trim, que son la toma clásica.
    ch1.sends = {tappedSend(10, 4, plNode(3)), tappedSend(11, 4, preNode(1)), tappedSend(12, 4, trimNode(1), true),
                 tappedSend(13, 4, inNode(2))};
    desc = describeRack({{ch1, ch2, bus}});
    CHECK(sourceOf(desc, ndNode(10)) == trimNode(1));
    CHECK(sourceOf(desc, ndNode(11)) == trimNode(1)); // post: el pre como toma no lo convierte en pre-fader
    CHECK(sourceOf(desc, ndNode(12)) == preNode(1));
    CHECK(sourceOf(desc, ndNode(13)) == trimNode(1));

    // Canal libre: un plugin de `routing` que no está en `chain` es un Sum de paso con su mismo id y sí es toma.
    ChannelStrip freeCh = linearChannel(1, {1}, {1, 2}, {1});
    freeCh.routing = {{inNode(1), plNode(7), InputPort::Main},
                      {plNode(7), plNode(1), InputPort::Main},
                      {plNode(1), preNode(1), InputPort::Main}};
    freeCh.sends = {tappedSend(10, 4, plNode(7))};
    desc = describeRack({{freeCh, ch2, bus}});
    REQUIRE(findNode(desc, plNode(7)) != nullptr);
    CHECK(findNode(desc, plNode(7))->kind == NodeKind::Sum);
    CHECK(sourceOf(desc, ndNode(10)) == plNode(7));
}

TEST_CASE("projection: send tap keeps linear shape", "[ws164][graph][rack][T26]")
{
    // Un canal lineal con un envío tomado tras su EQ sigue siendo columna en el Rack («↗ Reverb · tras EQ voz») y la
    // salida a un grupo no cambia la forma (ADR-0006 §6): las dos son de la descripción, no del routing del canal.
    ChannelStrip voice = linearChannel(1, {1}, {}, {1, 2, 3});
    voice.outBus = ChannelId{4};
    voice.sends = {tappedSend(10, 5, plNode(1)), tappedSend(11, 5, inNode(1), true)};
    CHECK(classifyChannel(voice) == ChannelShape::Linear);
    const ChannelStrip freeForm = toFreeForm(voice);
    CHECK_FALSE(freeForm.routing.empty());
    CHECK(classifyChannel(freeForm) == ChannelShape::Linear);
    CHECK(freeForm.sends == voice.sends);
    CHECK(freeForm.outBus == voice.outBus);
    CHECK(toLinearForm(freeForm) == voice);

    // Las dos formas describen el mismo grafo, tomas incluidas (como T03).
    const ChannelStrip group = busChannel(4, 2, {1, 2}, {});
    const ChannelStrip reverb = busChannel(5, 2, {1, 2}, {});
    CHECK(describeRack({{freeForm, group, reverb}}) == describeRack({{voice, group, reverb}}));
}

TEST_CASE("cycle: out bus to itself and A to B to A", "[ws164][graph][cycle]")
{
    // Bus «Reverb» que sale a sí mismo: trim(R) -> in(R) -> ... -> trim(R).
    ChannelStrip reverb = busChannel(4, 2, {1, 2}, {});
    reverb.outBus = ChannelId{4};
    CHECK(hasCycle(describeRack({{reverb}})));

    // A sale a B y B sale a A; o B envía (envío clásico) a A.
    ChannelStrip a = busChannel(5, 2, {}, {});
    ChannelStrip b = busChannel(6, 2, {1, 2}, {});
    a.outBus = ChannelId{6};
    CHECK_FALSE(hasCycle(describeRack({{a, b}})));
    b.outBus = ChannelId{5};
    CHECK(hasCycle(describeRack({{a, b}})));
    b.outBus = ChannelId{};
    b.sends = {sendToBus(1, 5)};
    CHECK(hasCycle(describeRack({{a, b}})));

    // Envío de «Reverb» tomado de su propio plugin hacia «Reverb»: pl(R) -> Send -> in(R) -> pl(R).
    ChannelStrip ownTap = busChannel(4, 2, {1, 2}, {7});
    ownTap.sends = {tappedSend(2, 4, plNode(7))};
    CHECK(hasCycle(describeRack({{ownTap}})));

    // No es ciclo: Voz envía a «Reverb» y el compresor de «Reverb» toma su key de la entrada de Voz.
    ChannelStrip voice = linearChannel(1, {1}, {1, 2}, {});
    voice.sends = {sendToBus(3, 4)};
    ChannelStrip keyed = busChannel(4, 2, {1, 2}, {8});
    keyed.routing = {{inNode(4), plNode(8), InputPort::Main},
                     {plNode(8), preNode(4), InputPort::Main},
                     {inNode(1), plNode(8), InputPort::Sidechain}};
    CHECK_FALSE(hasCycle(describeRack({{voice, keyed}})));
}

TEST_CASE("cycle: out bus and key loop", "[ws164][graph][cycle]")
{
    // Voz (de-esser pl1 con key) sale a «Batería» y «Batería» envía a la key del de-esser:
    // trim(Voz) -> in(Bat) -> ... -> Send -> pl1.sidechain -> pl1 -> ... -> trim(Voz).
    ChannelStrip voice = linearChannel(1, {1}, {}, {1});
    ChannelStrip drums = busChannel(2, 2, {1, 2}, {});
    drums.sends = {sendToKey(3, 1)};
    CHECK_FALSE(hasCycle(describeRack({{voice, drums}})));
    voice.outBus = ChannelId{2};
    CHECK(hasCycle(describeRack({{voice, drums}})));

    // Con la toma en la entrada de Voz (antes del de-esser) el envío de Voz a «Batería» no cierra el bucle, pero la
    // salida a bus sí: es la salida, no el envío, la que pasa por el de-esser.
    voice.outBus = ChannelId{};
    voice.sends = {tappedSend(4, 2, inNode(1))};
    CHECK_FALSE(hasCycle(describeRack({{voice, drums}})));
    voice.sends = {sendToBus(4, 2)}; // toma clásica (trim): tras el de-esser
    CHECK(hasCycle(describeRack({{voice, drums}})));
}

TEST_CASE("pdc: channels into a bus align at its input", "[ws164][graph][pdc]")
{
    // ch1: in1 -> pl1 (latencia 64) -> salida a ch3; ch2: in2 -> salida a ch3 (el PDC le añade 64 en la entrada del
    // bus); además ch1 envía a ch3 tomando de su ENTRADA (llega en 0: también se retrasa 64). El bus ch3 sale por
    // out 1. Un impulso en las dos entradas llega al bus alineado: 3,0 en la muestra 64. Como T06/T07.
    GraphRig rig(64, 2, 2);
    rig.addPlugin(1, 1, lat(64));
    ChannelStrip ch1 = linearChannel(1, {1}, {}, {1});
    ch1.outBus = ChannelId{3};
    ch1.sends = {tappedSend(9, 3, inNode(1))};
    ChannelStrip ch2 = linearChannel(2, {2}, {}, {});
    ch2.outBus = ChannelId{3};
    const RackLayout rack{{ch1, ch2, busChannel(3, 1, {1}, {})}};
    const CommitResult result = rig.commitRack(rack);
    REQUIRE(result.ok());
    const LatencyReport& report = rig.committer.latencyReport();
    const auto delays = delayMap(report);
    CHECK(delays.at("ch2.trim->ch3.in") == 64);
    CHECK(delays.count("ch1.trim->ch3.in") == 0);
    CHECK(delays.at("nd9->ch3.in") + (delays.count("ch1.in->nd9") ? delays.at("ch1.in->nd9") : 0) == 64);
    CHECK(report.maxOutputSamples == 64);

    const Capture out = rig.render(3, impulseAt({1, 2}));
    CHECK(nonZero(out[0]) == std::map<std::int64_t, float>{{64, 3.0f}});
}

TEST_CASE("transition: changing out bus fades only affected edges", "[ws164][graph][T14]")
{
    // ch1 sale al grupo ch3 y pasa al grupo ch4; ch2 sale directo por out 2. Sólo se funden trim(ch1) -> in(ch3) (sale)
    // y trim(ch1) -> in(ch4) (entra); el resto conserva su identidad y ch2 sigue bit a bit.
    const auto layout = [](std::uint32_t group)
    {
        ChannelStrip ch1 = linearChannel(1, {1}, {}, {1});
        ch1.outBus = ChannelId{group};
        return RackLayout{{ch1, linearChannel(2, {2}, {2}, {}), busChannel(3, 1, {3}, {}), busChannel(4, 1, {4}, {})}};
    };
    GraphRig rig(64, 2, 4);
    rig.addPlugin(1, 1, lat(0, 0.5f));
    const GraphDescription before = describeRack(layout(3));
    const GraphDescription after = describeRack(layout(4));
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
    CHECK(t.fadeOut == std::set<std::string>{"ch1.trim->ch3.in"});
    CHECK(t.fadeIn == std::set<std::string>{"ch1.trim->ch4.in"});
    CHECK(t.kept.count("ch1.in->pl1") == 1);
    CHECK(t.kept.count("ch2.trim->ch2.out") == 1);

    GraphHost reference(64, 2, 4);
    GraphHost changed(64, 2, 4);
    for (GraphHost* host : {&reference, &changed})
    {
        host->addPlugin(1, 1, lat(0, 0.5f));
        REQUIRE(host->commitRack(layout(3)).ok());
        host->start();
    }
    const InputFn input = [](int channel, std::int64_t sample)
    { return channel == 1 ? sine(997.0, 0.5f)(1, sample) : sine(440.0, 0.3f)(2, sample); };
    reference.render(10, input);
    changed.render(10, input);
    REQUIRE(changed.commitRack(layout(4)).ok());
    reference.render(30, input);
    changed.render(30, input);
    CHECK(changed.graph.transitionBlocks() == 1);
    CHECK(changed.out(2) == reference.out(2)); // el canal que no cambió, muestra a muestra
    CHECK(changed.out(3) != reference.out(3)); // ch1 deja el grupo ch3...
    CHECK(changed.out(4) != reference.out(4)); // ...y entra en ch4
    CHECK(changed.out(4).back() == Approx(changed.in(1).back() * 0.5f).margin(1e-6));
    CHECK(changed.out(3).back() == 0.0f);
}

TEST_CASE("panic: channel routed to bus stays audible", "[ws164][graph][panic]")
{
    // ch1: in1 -> pl1 (x-1) -> salida al grupo ch2 (sin `out` propio) y envío post-fader al bus de efecto ch3.
    // ch2 (grupo) lleva pl2 (x0,5) y sale por out 1; ch3 sale por out 2. Con el pánico el grupo sigue sonando con el
    // seco de ch1 (su entrada da la de ch1 una vez) y el envío a ch3 se calla (D3).
    GraphHost host(64, 1, 2);
    host.addPlugin(1, 1, lat(0, -1.0f));
    host.addPlugin(2, 1, lat(0, 0.5f));
    ChannelStrip ch1 = linearChannel(1, {1}, {}, {1});
    ch1.outBus = ChannelId{2};
    ch1.sends = {sendToBus(1, 3)};
    REQUIRE(host.commitRack({{ch1, busChannel(2, 1, {1}, {2}), busChannel(3, 1, {2}, {})}}).ok());
    host.start();
    host.render(12, dcHalf);
    CHECK(host.out(1).back() == Approx(-0.25f)); // 0,5 x -1 x 0,5
    CHECK(host.out(2).back() == Approx(-0.5f));

    host.graph.setPanic(true);
    host.render(12, dcHalf);
    CHECK(host.out(1).back() == 0.5f); // el subgrupo sigue sonando: el seco del canal, sin plugins
    CHECK(host.out(2).back() == 0.0f); // el envío, callado

    host.graph.setPanic(false);
    host.render(12, dcHalf);
    CHECK(host.out(1).back() == Approx(-0.25f));
    CHECK(host.out(2).back() == Approx(-0.5f));
}

TEST_CASE("panic: tap send is muted and does not bypass upstream plugins", "[ws164][graph][panic][tap]")
{
    // ch1: in1 -> pl1 (x0,5) -> pl2 (x-1) -> out 1; envío nd1 tomado tras pl1 hacia el bus ch2 (out 2).
    const auto layout = []
    {
        ChannelStrip ch1 = linearChannel(1, {1}, {1}, {1, 2});
        ch1.sends = {tappedSend(1, 2, plNode(1))};
        return RackLayout{{ch1, busChannel(2, 1, {2}, {})}};
    };
    // Plan: el Send se silencia con el pánico (panicMute), pero el recorrido de 4f no entra por él en pl1: pl1 y pl2
    // siguen detrás del cruce del pre de ch1 (una sola rampa) y no pasan a su seco por su cuenta (panicBypass).
    GraphRig rig(64, 1, 2);
    rig.addPlugin(1, 1, lat(0, 0.5f));
    rig.addPlugin(2, 1, lat(0, -1.0f));
    const GraphDescription desc = describeRack(layout());
    const auto table = rig.slots();
    graph_detail::DelayLinePool pool;
    graph_detail::CompileRequest request;
    request.plugins = table;
    request.maxBlockSize = 64;
    request.description = &desc;
    const auto compiled = graph_detail::compileGraph(request, pool);
    REQUIRE(compiled.graph != nullptr);
    const graph_detail::PlanStep* send = stepOf(*compiled.graph, ndNode(1));
    const graph_detail::PlanStep* pl1 = stepOf(*compiled.graph, plNode(1));
    const graph_detail::PlanStep* pl2 = stepOf(*compiled.graph, plNode(2));
    const graph_detail::PlanStep* pre = stepOf(*compiled.graph, preNode(1));
    REQUIRE(send != nullptr);
    REQUIRE(pl1 != nullptr);
    REQUIRE(pl2 != nullptr);
    REQUIRE(pre != nullptr);
    CHECK(send->panicMute);
    CHECK_FALSE(pl1->panicBypass);
    CHECK_FALSE(pl2->panicBypass);
    CHECK(pre->panicCross);

    // Con audio: el canal pasa a su seco en el cruce, el envío calla y pl1 sigue procesando detrás.
    GraphHost host(64, 1, 2);
    FakePlugin& first = host.addPlugin(1, 1, lat(0, 0.5f));
    host.addPlugin(2, 1, lat(0, -1.0f));
    REQUIRE(host.commitRack(layout()).ok());
    host.start();
    host.render(12, dcHalf);
    CHECK(host.out(1).back() == Approx(-0.25f));
    CHECK(host.out(2).back() == Approx(0.25f)); // la toma: tras pl1, antes de pl2
    host.graph.setPanic(true);
    host.render(12, dcHalf);
    CHECK(host.out(1).back() == 0.5f);
    CHECK(host.out(2).back() == 0.0f);
    const int processed = first.processCount();
    host.render(4, dcHalf);
    CHECK(first.processCount() == processed + 4);
    host.graph.setPanic(false);
    host.render(12, dcHalf);
    CHECK(host.out(1).back() == Approx(-0.25f));
    CHECK(host.out(2).back() == Approx(0.25f));
}

TEST_CASE("controls: combined send ceiling is two host controls", "[ws164][graph][controls]")
{
    // Corrección tras el QA: el `gainDb` de un envío que sigue al fader (SendControl::followsChannel) es la suma de su
    // nivel y el del canal; main lo publica con el tope de dos controles en serie (+12 dB), como trim x envío en un
    // envío clásico post. Cualquier otro control conserva la red de seguridad de WS-188 (+6 dB) y el fondo es el mismo
    // para todos (-60 dB = silencio). También en el plan de recall.
    GraphHost host(64, 1, 1);
    ChannelStrip ch1 = linearChannel(1, {1}, {}, {});
    ch1.sends = {sendToBus(1, 2)};
    REQUIRE(host.commitRack({{ch1, busChannel(2, 1, {1}, {})}}).ok());
    host.start();
    const InputFn input = [](int, std::int64_t) { return 0.1f; };
    const auto gainOf = [](float db) { return static_cast<float>(std::pow(10.0, static_cast<double>(db) / 20.0)); };
    const auto level = [&](SendControl control)
    {
        host.graph.setSendControl(control);
        host.render(12, input); // más que la rampa de 10 ms
        return host.out(1).back();
    };
    CHECK(level({ndNode(1), 12.0f, false, true}) == Approx(0.1f * gainOf(12.0f)).epsilon(1e-4));
    CHECK(level({ndNode(1), 9.0f, false, true}) == Approx(0.1f * gainOf(9.0f)).epsilon(1e-4));
    CHECK(level({ndNode(1), 20.0f, false, true}) == Approx(0.1f * gainOf(12.0f)).epsilon(1e-4)); // tope de la suma
    CHECK(level({ndNode(1), 12.0f, false, false}) == Approx(0.1f * gainOf(6.0f)).epsilon(1e-4)); // WS-188 intacto
    CHECK(level({ndNode(1), -60.0f, false, true}) == 0.0f); // fondo: silencio, como siempre
    CHECK(level({ndNode(1), 12.0f, true, true}) == 0.0f);   // mute

    host.graph.setSendControl({ndNode(1), 12.0f, false, true});
    const HostControls published = host.graph.controls();
    REQUIRE(published.sends.size() == 1);
    CHECK(published.sends[0].gainDb == 12.0f);
    CHECK(published.sends[0].followsChannel);

    // Recall: el mismo tope en el plan (un recall que baja y otro que vuelve a +12 combinados).
    auto down = std::make_unique<RecallPlan>();
    down->sends.push_back({ndNode(1), 0.0f, false, true});
    host.graph.submitRecall(std::move(down));
    host.render(12, input);
    CHECK(host.out(1).back() == Approx(0.1f).epsilon(1e-4));
    auto up = std::make_unique<RecallPlan>();
    up->sends.push_back({ndNode(1), 12.0f, false, true});
    host.graph.submitRecall(std::move(up));
    host.render(12, input);
    CHECK(host.out(1).back() == Approx(0.1f * gainOf(12.0f)).epsilon(1e-4));
    CHECK(host.graph.recallsApplied() >= 2);
}
