// Tests de WS-202 en el grafo: anadir una rama en paralelo a un canal (lo que hace `plugin.load {place}`) funde sólo lo
// que cambia: el otro canal queda bit a bit igual y la transicion es una sola. Sin dispositivo. ASCII en los nombres.

#include "GraphHost.h"
#include "backlinedsp/session/PluginPlacement.h"
#include "backlinedsp/session/StripBridge.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::test;

namespace
{
ChannelModel modelChannel(std::uint32_t id, int physical, std::vector<std::uint32_t> chain)
{
    ChannelModel c;
    c.id = ChannelId{id};
    c.in = {physical};
    c.out = {physical};
    for (const auto plugin : chain)
        c.chain.push_back(PluginId{plugin});
    return c;
}

PluginModel modelPlugin(std::uint32_t id)
{
    PluginModel p;
    p.id = PluginId{id};
    return p;
}

RackLayout layoutOf(const SessionModel& session)
{
    RackLayout rack;
    for (const auto& channel : session.channels)
        rack.channels.push_back(toStripDescription(channel, session));
    return rack;
}
} // namespace

TEST_CASE("place: adding a branch only fades what changes", "[ws202][graph][T14]")
{
    SessionModel session;
    session.channels = {modelChannel(1, 1, {1}), modelChannel(2, 2, {2})};
    session.plugins = {modelPlugin(1), modelPlugin(2), modelPlugin(3)};
    session.nextId = {3, 4, 1, 1};

    GraphHost reference(64, 2, 2);
    GraphHost changed(64, 2, 2);
    for (GraphHost* host : {&reference, &changed})
    {
        host->addPlugin(1, 1, lat(0));
        host->addPlugin(2, 1, lat(0));
        host->addPlugin(3, 1, lat(0));
        REQUIRE(host->commitRack(layoutOf(session)).ok());
        host->start();
    }
    const InputFn input = [](int channel, std::int64_t sample)
    { return channel == 1 ? sine(997.0, 0.5f)(1, sample) : sine(440.0, 0.3f)(2, sample); };
    reference.render(10, input);
    changed.render(10, input);

    // Lo que hace el motor: pl3 en paralelo con pl1 en ch1; la union la crea placePlugin().
    ChannelModel& ch1 = session.channels[0];
    ch1.chain.push_back(PluginId{3});
    const auto placed =
        placePlugin(session, ch1, PluginId{3}, {PluginPlace::Kind::ParallelWith, {EndpointKind::Plugin, 1}});
    REQUIRE(placed.ok());
    REQUIRE(placed.join.has_value());
    REQUIRE(changed.commitRack(layoutOf(session)).ok());
    reference.render(30, input);
    changed.render(30, input);

    CHECK(changed.graph.transitionBlocks() == 1);
    CHECK(changed.out(2) == reference.out(2)); // el canal que no cambio, muestra a muestra
    CHECK(changed.out(1) != reference.out(1)); // ch1 si: ahora suma dos ramas iguales (el doble)
}
