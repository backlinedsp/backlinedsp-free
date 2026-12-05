// Tests de WS-025 con un motor real y un cliente por WebSocket: el routing se publica como deltas con `shape`, y el
// modo SHOW bloquea lo que cambia el grafo. Sin audio ni dispositivos. ASCII en los nombres (ctest/Windows).

#include "Ws025Support.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::testing;

namespace
{
Command connectCmd(std::uint32_t channel, Endpoint from, Endpoint to, InputPort port = InputPort::Main)
{
    return RoutingConnect{ChannelId{channel}, from, to, port};
}

constexpr Endpoint kIn{EndpointKind::In, 0};
constexpr Endpoint kPl2{EndpointKind::Plugin, 2};
} // namespace

TEST_CASE("ws025 engine: state.full carries shape and routing.connect publishes it as a delta",
          "[protocol][routing][engine]")
{
    TestEngine e(routingSession());
    const auto initial = json::parse(e.client.lastStateFull()->state);
    CHECK(initial.at("channels").at("ch1").at("shape") == "linear");
    CHECK(initial.at("channels").at("ch5").at("kind") == "bus");
    CHECK(initial.at("engine").at("showLocked") == false);

    std::vector<ServerMessage> seen;
    const auto result = e.call(connectCmd(1, kIn, kPl2), &seen);
    REQUIRE(result.ok);

    const Delta* routingDelta = nullptr;
    for (const auto& message : seen)
        if (const auto* delta = std::get_if<Delta>(&message))
            if (findOp(*delta, "/channels/ch1/shape"))
                routingDelta = delta;
    REQUIRE(routingDelta != nullptr);
    REQUIRE(routingDelta->cause.has_value());
    CHECK(routingDelta->cause->clientId == e.client.clientId());
    CHECK(routingDelta->cause->requestId == result.requestId);
    CHECK(json::parse(findOp(*routingDelta, "/channels/ch1/shape")->value) == "parallel");

    const auto state = e.state();
    CHECK(state.at("channels").at("ch1").at("shape") == "parallel");
    CHECK(state.at("channels").at("ch1").at("routing").size() == 4);
    CHECK(state.at("session").at("dirty") == true);
}

TEST_CASE("ws025 engine: errors of routing commands arrive typed in the result", "[protocol][routing][engine]")
{
    TestEngine e(routingSession());
    const auto cycle = e.call(connectCmd(1, kPl2, Endpoint{EndpointKind::Plugin, 1}));
    CHECK_FALSE(cycle.ok);
    CHECK(errorCodeOf(cycle) == "routing.cycle");

    const auto notLinear = e.call(connectCmd(1, kIn, kPl2));
    REQUIRE(notLinear.ok);
    CHECK(errorCodeOf(e.call(RoutingToLinear{ChannelId{1}})) == "routing.notLinear");
    CHECK(errorCodeOf(e.call(connectCmd(1, kIn, Endpoint{EndpointKind::Plugin, 99}))) == "notFound.endpoint");
    CHECK(e.state().at("channels").at("ch1").at("shape") == "parallel");
}

TEST_CASE("ws025 engine: sends, buses and nodes are part of the state", "[protocol][routing][engine]")
{
    TestEngine e(routingSession());
    const auto bus = e.call(ChannelAddBus{"Bus FX", 2, {7, 8}});
    REQUIRE(bus.ok);
    CHECK(json::parse(bus.data).at("channelId") == "ch6");

    SendAdd toBus;
    toBus.channelId = ChannelId{1};
    toBus.toBus = ChannelId{6};
    const auto send = e.call(toBus);
    REQUIRE(send.ok);
    CHECK(json::parse(send.data).at("nodeId") == "nd1");

    SendAdd toKey;
    toKey.channelId = ChannelId{2};
    toKey.toSidechain = PluginId{2};
    toKey.pre = true;
    REQUIRE(e.call(toKey).ok);

    const auto node = e.call(RoutingAddNode{ChannelId{3}, HostNodeKind::Sum});
    REQUIRE(node.ok);
    CHECK(json::parse(node.data).at("nodeId") == "nd3");

    const auto state = e.state();
    const auto& ch1 = state.at("channels").at("ch1");
    REQUIRE(ch1.at("sends").size() == 1);
    CHECK(ch1.at("sends")[0].at("to") == "ch6");
    CHECK(ch1.at("shape") == "linear"); // un envio no quita la forma lineal
    CHECK(state.at("channels").at("ch2").at("sends")[0].at("to") == "pl2:sidechain");
    CHECK(state.at("channels").at("ch6").at("kind") == "bus");
    CHECK(state.at("channels").at("ch3").at("shape") == "hostNodes");
    CHECK(state.at("channels").at("ch3").at("nodes").size() == 1);
    CHECK(state.at("limits").at("channels").at("used").get<int>() == 6);
}

TEST_CASE("ws025 engine: show mode locks routing and plugins but not levels", "[protocol][show][engine]")
{
    TestEngine e(routingSession());
    SendAdd toBus;
    toBus.channelId = ChannelId{1};
    toBus.toBus = ChannelId{5};
    REQUIRE(e.call(toBus).ok);

    REQUIRE(e.call(ShowSet{true}).ok);
    CHECK(e.state().at("engine").at("showLocked") == true);

    const auto before = e.state().at("channels").at("ch1");
    CHECK(errorCodeOf(e.call(connectCmd(1, kIn, kPl2))) == "show.locked");
    CHECK(errorCodeOf(e.call(SendAdd{ChannelId{1}, ChannelId{5}, PluginId{}, false})) == "show.locked");
    CHECK(errorCodeOf(e.call(RoutingToLinear{ChannelId{1}})) == "show.locked");
    CHECK(errorCodeOf(e.call(ChannelAddBus{"x", 2, {}})) == "show.locked");
    CHECK(errorCodeOf(e.call(PluginRemove{PluginId{1}})) == "show.locked");
    CHECK(errorCodeOf(e.call(SnapshotDelete{SnapshotId{1}})) == "show.locked");
    CHECK(errorCodeOf(e.call(SnapshotUpdate{SnapshotId{1}})) == "show.locked");
    ChannelSet patch;
    patch.channelId = ChannelId{1};
    patch.in = std::vector<int>{4};
    CHECK(errorCodeOf(e.call(patch)) == "show.locked");
    CHECK(e.state().at("channels").at("ch1") == before);

    // Controles continuos: siguen operativos.
    SendSet level;
    level.channelId = ChannelId{1};
    level.nodeId = makeNodeId(NodeSpace::Host, 1);
    level.gainDb = -12.0f;
    level.mute = true;
    CHECK(e.call(level).ok);
    level.pre = true;
    CHECK(errorCodeOf(e.call(level)) == "show.locked");
    ChannelSet gain;
    gain.channelId = ChannelId{1};
    gain.gainDb = -3.0f;
    CHECK(e.call(gain).ok);
    CHECK(e.call(ParamSet{PluginId{2}, ParamId{1001}, 0.4f}).ok);
    CHECK(e.call(PluginBypass{PluginId{1}, true}).ok);
    CHECK(e.call(SnapshotRecall{SnapshotId{1}}).ok);

    auto state = e.state();
    CHECK(state.at("channels").at("ch1").at("sends")[0].at("gainDb") == -12.0);
    CHECK(state.at("channels").at("ch1").at("sends")[0].at("mute") == true);

    REQUIRE(e.call(ShowSet{false}).ok);
    CHECK(e.state().at("engine").at("showLocked") == false);
    CHECK(e.call(connectCmd(1, kIn, kPl2)).ok);
}
