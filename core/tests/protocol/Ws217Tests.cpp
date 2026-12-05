// Tests de WS-217 sobre el editor de sesión: `routing.removeNode` puentea la unión con una entrada (D2) y rechaza la
// que tiene dos o más, y `channel.add` valida `in` como `channel.set` (D3). Sin motor ni red. Nombres de TEST_CASE en
// ASCII.

#include "Ws025Support.h"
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

    SessionModel session = routingSession(); // ch1 (pl1, pl2), ch2, ch3, ch4 y el bus ch5
    EditionLimits limits;
    SessionEditor editor;
};

constexpr Endpoint kIn{EndpointKind::In, 0};
constexpr Endpoint kPre{EndpointKind::Pre, 0};
constexpr Endpoint pl(std::uint32_t n)
{
    return {EndpointKind::Plugin, n};
}
constexpr Endpoint nd(std::uint32_t n)
{
    return {EndpointKind::Node, n};
}

bool has(const ChannelModel& c, Endpoint from, Endpoint to, InputPort port = InputPort::Main)
{
    return std::find(c.routing.begin(), c.routing.end(), ConnectionModel{from, to, port}) != c.routing.end();
}

/// ch1: in -> pl1 -> nd9 -> pl2 -> pre, con la unión nd9 de una sola entrada.
void serialWithJoin(Fixture& f)
{
    auto& ch1 = f.channel(1);
    ch1.nodes = {{makeNodeId(NodeSpace::Host, 9), HostNodeKind::Sum}};
    ch1.routing = {{kIn, pl(1), InputPort::Main},
                   {pl(1), nd(9), InputPort::Main},
                   {nd(9), pl(2), InputPort::Main},
                   {pl(2), kPre, InputPort::Main}};
    f.session.nextId.nd = 10;
}
} // namespace

TEST_CASE("ws217 removeNode: a join with one input is bridged", "[ws217][protocol][routing]")
{
    Fixture f;
    serialWithJoin(f);
    REQUIRE(f.run(RoutingRemoveNode{ChannelId{1}, makeNodeId(NodeSpace::Host, 9)}).ok());
    const auto& c = f.channel(1);
    CHECK(c.nodes.empty());
    CHECK(has(c, pl(1), pl(2))); // la entrada de la unión pasa a su destino
    CHECK(has(c, kIn, pl(1)));
    CHECK(has(c, pl(2), kPre));
    for (const auto& k : c.routing)
    {
        CHECK(k.from != nd(9));
        CHECK(k.to != nd(9));
    }
}

TEST_CASE("ws217 removeNode: the bridge keeps the key port of the join output", "[ws217][protocol][routing]")
{
    Fixture f;
    serialWithJoin(f);
    f.channel(1).routing.push_back({nd(9), pl(2), InputPort::Sidechain});
    REQUIRE(f.run(RoutingRemoveNode{ChannelId{1}, makeNodeId(NodeSpace::Host, 9)}).ok());
    const auto& c = f.channel(1);
    CHECK(has(c, pl(1), pl(2)));
    CHECK(has(c, pl(1), pl(2), InputPort::Sidechain));
}

TEST_CASE("ws217 removeNode: a join with no inputs is removed with its cables", "[ws217][protocol][routing]")
{
    Fixture f;
    serialWithJoin(f);
    auto& routing = f.channel(1).routing;
    std::erase_if(routing, [](const ConnectionModel& k) { return k.to == nd(9); });
    REQUIRE(f.run(RoutingRemoveNode{ChannelId{1}, makeNodeId(NodeSpace::Host, 9)}).ok());
    CHECK(f.channel(1).nodes.empty());
    CHECK_FALSE(has(f.channel(1), pl(1), pl(2)));
}

TEST_CASE("ws217 removeNode: a join with two inputs is refused and nothing changes", "[ws217][protocol][routing]")
{
    Fixture f;
    serialWithJoin(f);
    f.channel(1).routing.push_back({kIn, nd(9), InputPort::Main});
    const auto before = f.channel(1);
    const auto outcome = f.run(RoutingRemoveNode{ChannelId{1}, makeNodeId(NodeSpace::Host, 9)});
    REQUIRE_FALSE(outcome.ok());
    CHECK(outcome.error->code == ErrorCode::RoutingBadEndpoint);
    CHECK(f.channel(1) == before);
}

TEST_CASE("ws217 channel.add refuses more than two inputs like channel.set", "[ws217][protocol]")
{
    Fixture f;
    const auto channels = f.session.channels.size();
    const auto next = f.session.nextId.ch;

    const auto added = f.run(ChannelAdd{"Pad", {1, 2, 3}, {1}});
    REQUIRE_FALSE(added.ok());
    CHECK(added.error->code == ErrorCode::ProtocolBadMessage);
    CHECK(f.session.channels.size() == channels);
    CHECK(f.session.nextId.ch == next);

    // Es el mismo error que da channel.set.
    ChannelSet set;
    set.channelId = ChannelId{1};
    set.in = std::vector<int>{1, 2, 3};
    const auto setOutcome = f.run(set);
    REQUIRE_FALSE(setOutcome.ok());
    CHECK(setOutcome.error->code == added.error->code);
    CHECK(setOutcome.error->message == added.error->message);

    // Repetidas o menores que 1 también, y 1 o 2 entradas siguen valiendo.
    CHECK_FALSE(f.run(ChannelAdd{"Pad", {2, 2}, {1}}).ok());
    CHECK_FALSE(f.run(ChannelAdd{"Pad", {0}, {1}}).ok());
    CHECK(f.run(ChannelAdd{"Pad", {1, 2}, {1}}).ok());
    CHECK(f.run(ChannelAdd{"Pad", {3}, {1}}).ok());
}
