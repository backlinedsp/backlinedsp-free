// Tests de WS-164 sobre el editor de sesión (ADR-0013 dec. 6 y 8, D8; diseño de WS-156 §1.8): borrar un bus por el
// que salen canales les da su salida, quitar el plugin o el nodo de una toma la devuelve a la clásica sin quitar el
// envío, la unión de la que toma un envío no se deshace y la comprobación de ciclos ve las salidas a bus. Sin motor ni
// red: SessionEditor aplica las órdenes al modelo. `outBus` y `from` se ponen en el modelo a mano (sus órdenes son de
// WS-165). Nombres de TEST_CASE en ASCII.

#include "Ws025Support.h"
#include "backlinedsp/session/StripBridge.h"
#include "engine/SessionEditor.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace backlinedsp;
using backlinedsp::testing::routingSession;

namespace
{
struct Fixture
{
    Fixture() : editor(session, limits)
    {
    }

    EditOutcome run(const Command& command)
    {
        return editor.apply(command);
    }

    ChannelModel& channel(std::uint32_t id)
    {
        const auto found = std::find_if(session.channels.begin(), session.channels.end(),
                                        [&](const ChannelModel& c) { return c.id.value == id; });
        REQUIRE(found != session.channels.end());
        return *found;
    }

    /// Envío nuevo de `from` al bus `bus` por la orden de siempre; devuelve su id.
    NodeId addSend(std::uint32_t from, std::uint32_t bus)
    {
        SendAdd c;
        c.channelId = ChannelId{from};
        c.toBus = ChannelId{bus};
        c.gainDb = -9.0f;
        const auto added = run(c);
        REQUIRE(added.ok());
        return channel(from).sends.back().id;
    }

    bool cyclic()
    {
        RackLayout rack;
        for (const auto& c : session.channels)
            rack.channels.push_back(toStripDescription(c, session));
        return hasCycle(describeRack(rack));
    }

    SessionModel session = routingSession(); // ch1 (pl1, pl2), ch2, ch3, ch4 y el bus ch5 (salidas 5-6)
    EditionLimits limits;
    SessionEditor editor;
};

constexpr Endpoint pl(std::uint32_t n)
{
    return {EndpointKind::Plugin, n};
}
constexpr Endpoint nd(std::uint32_t n)
{
    return {EndpointKind::Node, n};
}
} // namespace

TEST_CASE("routing: removing bus gives its outputs to routed channels", "[ws164][protocol][routing]")
{
    Fixture f;
    // Máster ch6 (salidas 7-8). Grupo ch5 (salidas 5-6) sale además a Máster. ch1 sale sólo por el grupo (sin `out`)
    // y ch2 sale por su salida 2 y por el grupo.
    REQUIRE(f.run(ChannelAddBus{"Master", 2, {7, 8}}).ok());
    f.channel(5).outBus = ChannelId{6};
    f.channel(1).out.clear();
    f.channel(1).outBus = ChannelId{5};
    f.channel(2).outBus = ChannelId{5};
    REQUIRE_FALSE(f.cyclic());

    REQUIRE(f.run(ChannelRemove{ChannelId{5}}).ok());
    // Nadie se queda mudo ni pierde un destino: ch1 hereda las salidas físicas del grupo y los dos, su salida a Máster.
    CHECK(f.channel(1).out == std::vector<int>{5, 6});
    CHECK(f.channel(1).outBus == ChannelId{6});
    CHECK(f.channel(2).out == std::vector<int>{2}); // tenía salida propia: no cambia
    CHECK(f.channel(2).outBus == ChannelId{6});
    CHECK_FALSE(f.cyclic());

    // Un grupo sin salida a otro grupo: quien salía por él queda sin `outBus` y conserva sus salidas.
    REQUIRE(f.run(ChannelRemove{ChannelId{6}}).ok());
    CHECK_FALSE(f.channel(1).outBus.isValid());
    CHECK(f.channel(1).out == std::vector<int>{5, 6});
    CHECK_FALSE(f.channel(2).outBus.isValid());
}

TEST_CASE("routing: removing tap plugin resets send tap", "[ws164][protocol][routing]")
{
    Fixture f;
    const NodeId afterEq = f.addSend(1, 5);
    const NodeId afterComp = f.addSend(1, 5);
    f.channel(1).sends[0].from = pl(1);
    f.channel(1).sends[0].pre = true;
    f.channel(1).sends[1].from = pl(2);

    // Quitar pl1: el envío que tomaba tras él sigue (mismo id, nivel y `pre`) con la toma clásica; el otro, igual.
    REQUIRE(f.run(PluginRemove{PluginId{1}}).ok());
    REQUIRE(f.channel(1).sends.size() == 2);
    CHECK(f.channel(1).sends[0].id == afterEq);
    CHECK_FALSE(f.channel(1).sends[0].from.has_value());
    CHECK(f.channel(1).sends[0].pre);
    CHECK(f.channel(1).sends[0].gainDb == -9.0f);
    CHECK(f.channel(1).sends[1].from == pl(2));

    // Mover pl2 dentro del canal no cambia la toma; llevarlo a otro canal es como quitarlo de este.
    REQUIRE(f.run(PluginMove{PluginId{2}, ChannelId{1}, 0}).ok());
    CHECK(f.channel(1).sends[1].from == pl(2));
    REQUIRE(f.run(PluginMove{PluginId{2}, ChannelId{2}, 0}).ok());
    CHECK(f.channel(1).sends[1].id == afterComp);
    CHECK_FALSE(f.channel(1).sends[1].from.has_value());

    // Quitar el nodo Sum de una toma (routing.removeNode) también la devuelve a la clásica.
    const auto added = f.run(RoutingAddNode{ChannelId{2}, HostNodeKind::Sum});
    REQUIRE(added.ok());
    const NodeId sum = f.channel(2).nodes.back().id;
    const NodeId fromSum = f.addSend(2, 5);
    f.channel(2).sends.back().from = nd(nodeNumber(sum));
    REQUIRE(f.run(RoutingRemoveNode{ChannelId{2}, sum}).ok());
    CHECK(f.channel(2).sends.back().id == fromSum);
    CHECK_FALSE(f.channel(2).sends.back().from.has_value());
}

TEST_CASE("routing: a join taken by a send is not undone when a branch is removed", "[ws164][protocol][routing]")
{
    // ch1 con dos ramas (pl1 y pl2) que se unen en nd9 y un envío que toma tras la unión. Quitar pl2 deja nd9 con una
    // sola entrada: sin el envío se desharía (WS-202); con él se queda, y la toma sigue apuntando a la unión.
    Fixture f;
    auto& ch1 = f.channel(1);
    ch1.nodes = {{makeNodeId(NodeSpace::Host, 9), HostNodeKind::Sum}};
    ch1.routing = {{{EndpointKind::In, 0}, pl(1), InputPort::Main},
                   {pl(1), nd(9), InputPort::Main},
                   {{EndpointKind::In, 0}, pl(2), InputPort::Main},
                   {pl(2), nd(9), InputPort::Main},
                   {nd(9), {EndpointKind::Pre, 0}, InputPort::Main}};
    f.session.nextId.nd = 10;
    f.addSend(1, 5);
    f.channel(1).sends.back().from = nd(9);

    REQUIRE(f.run(PluginRemove{PluginId{2}}).ok());
    const auto& after = f.channel(1);
    CHECK(after.nodes.size() == 1);
    CHECK(after.sends.back().from == nd(9));
    CHECK(std::count(after.routing.begin(), after.routing.end(), ConnectionModel{pl(1), nd(9), InputPort::Main}) == 1);
    CHECK(std::count(after.routing.begin(), after.routing.end(),
                     ConnectionModel{nd(9), {EndpointKind::Pre, 0}, InputPort::Main}) == 1);
}

TEST_CASE("routing: send add that closes a loop through an out bus is rejected", "[ws164][protocol][routing][cycle]")
{
    // ch1 sale al grupo ch5; una key desde ch5 hacia pl1 (en ch1) cerraría trim(ch1) -> ch5 -> ... -> pl1 -> trim(ch1).
    Fixture f;
    f.channel(1).outBus = ChannelId{5};
    SendAdd key;
    key.channelId = ChannelId{5};
    key.toSidechain = PluginId{1};
    const auto refused = f.run(key);
    REQUIRE(refused.error.has_value());
    CHECK(refused.error->code == ErrorCode::RoutingCycle);
    CHECK(f.channel(5).sends.empty());
    // Sin la salida a bus, la misma key es válida.
    f.channel(1).outBus = ChannelId{};
    CHECK(f.run(key).ok());
}
