// WS-217: el motor simulado (MockEngine) quita una unión como el motor real (`routing.removeNode`): la unión de una
// entrada se puentea, la de dos o más se rechaza, y los envíos que tomaban de ella vuelven a la toma clásica. Sin JUCE.
// Nombres de TEST_CASE sólo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace chain_test;

namespace
{
bool hasLink(const ChannelModel& c, Endpoint from, Endpoint to, InputPort port = InputPort::Main)
{
    return std::find(c.routing.begin(), c.routing.end(), ConnectionModel{from, to, port}) != c.routing.end();
}

const ChannelModel& channelOf(MockEngine& e, std::uint32_t id)
{
    const auto& channels = e.session().channels;
    const auto it =
        std::find_if(channels.begin(), channels.end(), [id](const ChannelModel& c) { return c.id == ch(id); });
    REQUIRE(it != channels.end());
    return *it;
}

/// ch2 Bajo: in -> pl3 -> nd7 -> pl4 -> pre, con la unión nd7 de una sola entrada. Devuelve el id de la unión.
NodeId serialJoin(MockEngine& e)
{
    // El motor simulado sólo se edita por sus órdenes: una rama en paralelo y quitar la rama deja la unión que se
    // quiere probar; más sencillo, se arma el estado con addSumNode y connect.
    REQUIRE(e.addSumNode(ch(2)) == CommandResult::Ok);
    const auto join = channelOf(e, 2).nodes.back().id;
    const auto number = nodeNumber(join);
    REQUIRE(e.disconnect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main) == CommandResult::Ok);
    REQUIRE(e.connect(ch(2), epPlugin(3), epNode(number), InputPort::Main) == CommandResult::Ok);
    REQUIRE(e.connect(ch(2), epNode(number), epPlugin(4), InputPort::Main) == CommandResult::Ok);
    return join;
}
} // namespace

TEST_CASE("ws217 mock: quitar una union de una entrada la puentea", "[ws217][mock]")
{
    auto e = makeEngine();
    const auto join = serialJoin(*e);
    REQUIRE(e->removeHostNode(ch(2), join) == CommandResult::Ok);
    const auto& c = channelOf(*e, 2);
    CHECK(c.nodes.empty());
    CHECK(hasLink(c, epPlugin(3), epPlugin(4))); // el camino de la senal sigue
    CHECK(hasLink(c, epIn(), epPlugin(3)));
    CHECK(hasLink(c, epPlugin(4), epPre()));
}

TEST_CASE("ws217 mock: una union con dos entradas no se quita", "[ws217][mock]")
{
    auto e = makeEngine();
    const auto join = serialJoin(*e);
    REQUIRE(e->connect(ch(2), epIn(), epNode(nodeNumber(join)), InputPort::Main) == CommandResult::Ok);
    const auto before = channelOf(*e, 2);
    CHECK(e->removeHostNode(ch(2), join) == CommandResult::Invalid);
    CHECK(channelOf(*e, 2) == before);
}

TEST_CASE("ws217 mock: quitar la union devuelve a la toma clasica los envios que tomaban de ella", "[ws217][mock]")
{
    auto e = makeEngine();
    const auto join = serialJoin(*e);
    REQUIRE(e->addSend(ch(2), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    const auto send = channelOf(*e, 2).sends.back().id;
    SendTap tap;
    tap.kind = SendTap::Kind::Node;
    tap.node = join;
    REQUIRE(e->setSendTap(ch(2), send, tap) == CommandResult::Ok);
    REQUIRE(channelOf(*e, 2).sends.back().from.has_value());
    REQUIRE(e->removeHostNode(ch(2), join) == CommandResult::Ok);
    const auto& c = channelOf(*e, 2);
    REQUIRE(c.sends.size() == 1);
    CHECK(c.sends.back().id == send);
    CHECK_FALSE(c.sends.back().from.has_value());
}

TEST_CASE("ws217 logic: los rotulos de cable que chocan se omiten por prioridad", "[ws217][logic]")
{
    const auto drawn = [](const std::vector<CableLabelCandidate>& c, const std::vector<IRect>& o = {})
    { return chooseCableLabels(c, o); };

    // Dos rótulos en el mismo sitio: se queda el de mayor retardo, sea cual sea su orden.
    const IRect spot{100, 20, 70, 20};
    CHECK(drawn({{spot, 90}, {spot, 50}}) == std::vector<bool>{true, false});
    CHECK(drawn({{spot, 50}, {spot, 90}}) == std::vector<bool>{false, true});
    // A igual prioridad se queda el primero.
    CHECK(drawn({{spot, 50}, {spot, 50}}) == std::vector<bool>{true, false});
    // La key va antes que cualquier retardo.
    CHECK(drawn({{spot, 900}, {spot, 1000000}}) == std::vector<bool>{false, true});
    // Los que no se tocan se dibujan todos.
    CHECK(drawn({{{100, 20, 70, 20}, 90}, {{100, 60, 70, 20}, 50}}) == std::vector<bool>{true, true});
    // Rótulos pegados (un píxel de hueco) no chocan; con un píxel de solape sí.
    CHECK(drawn({{{100, 20, 70, 20}, 90}, {{100, 40, 70, 20}, 50}}) == std::vector<bool>{true, true});
    CHECK(drawn({{{100, 20, 70, 20}, 90}, {{100, 39, 70, 20}, 50}}) == std::vector<bool>{true, false});
    // Un obstáculo (el rótulo «N ramas · PDC») gana a cualquier rótulo de cable.
    CHECK(drawn({{{100, 43, 70, 20}, 90}}, {{80, 49, 120, 14}}) == std::vector<bool>{false});
    // Un rectángulo vacío nunca se dibuja.
    CHECK(drawn({{IRect{}, 90}}) == std::vector<bool>{false});
}
