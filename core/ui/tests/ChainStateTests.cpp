// WS-044: proyeccion SessionModel -> ChainState (columnas, cables, envios, forma del canal). Nombres solo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainState.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace chain_test;
using Catch::Approx;

namespace
{
const ChainNodeView* node(const ChainState& st, NodeId id)
{
    return st.findNode(id);
}

bool hasEdge(const ChainState& st, NodeId from, NodeId to, InputPort port = InputPort::Main)
{
    for (const auto& e : st.edges)
        if (e.from == from && e.to == to && e.port == port)
            return true;
    return false;
}

const std::string kArrowLeft = "\xE2\x86\x90";
const std::string kArrowRight = "\xE2\x86\x92";
} // namespace

TEST_CASE("ChainState: canal lineal, una columna por plugin", "[chain][state]")
{
    const auto s = makeSession();
    const auto st = buildChainState(s, ch(1));
    REQUIRE(st.valid);
    CHECK(st.shape == ChannelShape::Linear);
    CHECK(st.shapeReason.empty());
    CHECK_FALSE(st.freeForm);
    CHECK_FALSE(st.canReturnToLinear);
    CHECK(st.position == 1);
    CHECK(st.name == "Voz");
    REQUIRE(st.nodes.size() == 6); // entrada, 2 plugins, pre, trim, salida
    CHECK(node(st, inNode(1))->column == 0);
    CHECK(node(st, plNode(1))->column == 1);
    CHECK(node(st, plNode(2))->column == 2);
    CHECK(node(st, preNode(1))->column == 3);
    CHECK(node(st, trimNode(1))->column == 4);
    CHECK(node(st, outNode(1))->column == 5);
    CHECK(st.columnCount == 6);
    CHECK(st.rowCount == 1);
    CHECK(st.edges.size() == 5);
    CHECK(hasEdge(st, inNode(1), plNode(1)));
    CHECK(hasEdge(st, plNode(1), plNode(2)));
    CHECK(hasEdge(st, plNode(2), preNode(1)));
    CHECK(hasEdge(st, preNode(1), trimNode(1)));
    CHECK(hasEdge(st, trimNode(1), outNode(1)));
    CHECK(st.totalLatencyMs == Approx(1.2f).margin(0.05f)); // 0.4 + 0.8 estimados
}

TEST_CASE("ChainState: ramas paralelas comparten columna y el PDC alinea", "[chain][state]")
{
    auto s = makeSession();
    makeParallel(*std::find_if(s.channels.begin(), s.channels.end(), [](auto& c) { return c.id == ch(2); }));
    const auto st = buildChainState(s, ch(2));
    CHECK(st.shape == ChannelShape::Parallel);
    CHECK(st.shapeReason == "ramas en paralelo");
    CHECK(st.freeForm);
    CHECK_FALSE(st.canReturnToLinear);
    const auto* a = node(st, plNode(3));
    const auto* b = node(st, plNode(4));
    REQUIRE((a != nullptr && b != nullptr));
    CHECK(a->column == 1);
    CHECK(b->column == 1);
    CHECK(a->row == 0);
    CHECK(b->row == 1);
    CHECK(node(st, preNode(2))->column == 2);
    CHECK(st.rowCount == 2);
    // La rama corta (1.3 ms) espera a la larga (2.7 ms): el PDC pondria ~1.4 ms en su cable hacia el pre.
    for (const auto& e : st.edges)
        if (e.from == plNode(3) && e.to == preNode(2))
            CHECK(e.pdcDelayMs == Approx(1.4f).margin(0.05f));
        else if (e.from == plNode(4) && e.to == preNode(2))
            CHECK(e.pdcDelayMs == Approx(0.0f).margin(0.001f));
    CHECK(st.totalLatencyMs == Approx(2.7f).margin(0.05f)); // la ruta mas larga manda
}

TEST_CASE("ChainState: sidechain por routing dibuja la entrada de otro canal y la insignia", "[chain][state]")
{
    auto s = makeSession();
    s.channels[1].routing = {link(epIn(), epPlugin(3)), link(epPlugin(3), epPlugin(4)), link(epPlugin(4), epPre()),
                             link(epOther(1), epPlugin(3), InputPort::Sidechain)};
    const auto st = buildChainState(s, ch(2));
    CHECK(st.shape == ChannelShape::SidechainRouting);
    CHECK(st.shapeReason == "una key de otro canal");
    const auto* ext = node(st, inNode(1));
    REQUIRE(ext != nullptr);
    CHECK(ext->kind == ChainNodeKind::External);
    CHECK(ext->label == "Entrada de 1 Voz");
    CHECK(ext->column == 0);
    CHECK(ext->row == 1);
    CHECK(hasEdge(st, inNode(1), plNode(3), InputPort::Sidechain));
    CHECK(node(st, plNode(3))->badge == "KEY " + kArrowLeft + " 1 Voz");
    CHECK(node(st, plNode(4))->badge.empty());
}

TEST_CASE("ChainState: un bus muestra los envios que recibe", "[chain][state]")
{
    auto s = makeSession();
    s.channels[0].sends = {SendModel{makeNodeId(NodeSpace::Host, 1), ch(3), PluginId{}, false, -6.0f, false}};
    s.channels[1].sends = {SendModel{makeNodeId(NodeSpace::Host, 2), ch(3), PluginId{}, true, 0.0f, false}};
    s.nextId.nd = 3;
    const auto st = buildChainState(s, ch(3));
    REQUIRE(st.valid);
    CHECK(st.isBus);
    CHECK(st.shape == ChannelShape::Linear);
    const auto* in = node(st, inNode(3));
    REQUIRE(in != nullptr);
    CHECK(in->label == "Entrada del bus");
    CHECK(in->column == 1);
    const auto* e1 = node(st, makeNodeId(NodeSpace::Host, 1));
    const auto* e2 = node(st, makeNodeId(NodeSpace::Host, 2));
    REQUIRE((e1 != nullptr && e2 != nullptr));
    CHECK(e1->kind == ChainNodeKind::External);
    CHECK(e1->column == 0);
    CHECK(e2->column == 0);
    CHECK(e1->row != e2->row);
    CHECK(e1->label == "Env\xC3\xADo de 1 Voz (post)");
    CHECK(e2->label == "Env\xC3\xADo de 2 Bajo (pre)");
    CHECK(hasEdge(st, e1->id, inNode(3)));
    CHECK(hasEdge(st, e2->id, inNode(3)));
    CHECK(node(st, plNode(5))->column == 2);
}

TEST_CASE("ChainState: un nodo Sum propio pone el canal en HostNodes", "[chain][state]")
{
    auto s = makeSession();
    const NodeId sum = makeNodeId(NodeSpace::Host, 1);
    s.channels[1].nodes = {HostNodeModel{sum, HostNodeKind::Sum}};
    s.channels[1].routing = {link(epIn(), epPlugin(3)), link(epPlugin(3), epNode(1)), link(epNode(1), epPlugin(4)),
                             link(epPlugin(4), epPre())};
    s.nextId.nd = 2;
    const auto st = buildChainState(s, ch(2));
    CHECK(st.shape == ChannelShape::HostNodes);
    CHECK(st.shapeReason == "bloques propios (uni\xC3\xB3n o env\xC3\xADo)");
    const auto* n = node(st, sum);
    REQUIRE(n != nullptr);
    CHECK(n->kind == ChainNodeKind::Sum);
    CHECK(n->label == "\xE2\x8A\x95 1 rama"); // WS-203: «⊕ N ramas» con las entradas que tiene
    CHECK(n->inputs == 1);
    CHECK(n->column == 2);
    CHECK(node(st, plNode(4))->column == 3);
    CHECK(node(st, preNode(2))->column == 4);
}

TEST_CASE("ChainState: NotAChain da el motivo y deja el plugin huerfano en la columna 1", "[chain][state]")
{
    auto s = makeSession();
    s.channels[0].routing = {link(epIn(), epPlugin(1)), link(epPlugin(1), epPre())}; // pl2 sin conectar
    const auto st = buildChainState(s, ch(1));
    CHECK(st.shape == ChannelShape::NotAChain);
    CHECK(st.shapeReason == "conexiones libres");
    CHECK_FALSE(st.canReturnToLinear);
    CHECK(node(st, plNode(2))->column == 1);
    CHECK(node(st, plNode(2))->row == 1);
    CHECK(node(st, plNode(1))->row == 0);
}

TEST_CASE("ChainState: el envio a sidechain se ve en el origen y en el destino", "[chain][state]")
{
    auto s = makeSession();
    s.channels[0].sends = {SendModel{makeNodeId(NodeSpace::Host, 1), ChannelId{}, pl(3), false, 0.0f, false}};
    s.nextId.nd = 2;
    const auto origin = buildChainState(s, ch(1));
    CHECK(origin.shape == ChannelShape::Linear); // un envio no rompe la forma lineal
    REQUIRE(origin.sends.size() == 1);
    CHECK(origin.sends[0].destination == "Key de Comp bajo \xC2\xB7 2 Bajo");
    const auto* sendNode = node(origin, makeNodeId(NodeSpace::Host, 1));
    REQUIRE(sendNode != nullptr);
    CHECK(sendNode->label == kArrowRight + " Key de Comp bajo \xC2\xB7 2 Bajo");
    CHECK(sendNode->column == node(origin, outNode(1))->column);
    CHECK(sendNode->row == 1);
    CHECK(hasEdge(origin, trimNode(1), sendNode->id));

    const auto dest = buildChainState(s, ch(2));
    CHECK(node(dest, plNode(3))->badge == "KEY " + kArrowLeft + " 1 Voz");

    // Y en el Rack: linea de envio en el origen e insignia en el slot de destino.
    MockEngine engine(s, EditionLimits::unlimited());
    const auto* v1 = viewOf(engine.state(), ch(1));
    const auto* v2 = viewOf(engine.state(), ch(2));
    REQUIRE((v1 != nullptr && v2 != nullptr));
    REQUIRE(v1->sends.size() == 1);
    CHECK(v1->sends[0].text == kArrowRight + " Key de Comp bajo \xC2\xB7 2 Bajo");
    CHECK(v2->slots[0].scBadge == "KEY " + kArrowLeft + " 1 Voz");
    CHECK(v2->slots[1].scBadge.empty());
}

TEST_CASE("ChainState: el orden topologico es estable y manda sobre el orden de chain", "[chain][state]")
{
    auto s = makeSession();
    s.channels[0].routing = {link(epIn(), epPlugin(2)), link(epPlugin(2), epPlugin(1)), link(epPlugin(1), epPre())};
    const auto a = buildChainState(s, ch(1));
    const auto b = buildChainState(s, ch(1));
    CHECK(a == b);
    CHECK(a.shape == ChannelShape::Linear);
    CHECK(a.freeForm);
    CHECK(a.canReturnToLinear);
    CHECK(node(a, plNode(2))->column == 1);
    CHECK(node(a, plNode(1))->column == 2);
    // El Rack lista los slots en el orden de proceso, no en el de chain.
    MockEngine engine(s, EditionLimits::unlimited());
    const auto* v = viewOf(engine.state(), ch(1));
    REQUIRE(v != nullptr);
    REQUIRE(v->slots.size() == 2);
    CHECK(v->slots[0].id == pl(2));
    CHECK(v->slots[1].id == pl(1));
}

TEST_CASE("ChainState: un canal que no existe no es valido", "[chain][state]")
{
    const auto s = makeSession();
    CHECK_FALSE(buildChainState(s, ch(99)).valid);
    CHECK_FALSE(buildChainState(s, ChannelId{}).valid);
    CHECK(shapeReasonText(ChannelShape::Linear).empty());
    CHECK(channelPosition(s, ch(4)) == 4);
    CHECK(channelPosition(s, ch(99)) == 0);
}

TEST_CASE("ChainState: una key que apunta a un plugin sin bus no ofrece puerto", "[chain][state]")
{
    auto s = makeSession();
    s.plugins[2].sidechainChannels = 0;
    s.plugins[3].sidechainChannels = 2;
    const auto st = buildChainState(s, ch(2));
    CHECK_FALSE(node(st, plNode(3))->sidechainable);
    CHECK(node(st, plNode(4))->sidechainable);
}
