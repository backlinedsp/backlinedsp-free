// WS-011 (a): describeRack() y proyección Rack <-> Cadena (ADR-0006 §2, §6 y anexo E). Tests T01-T03, T25 y T26 del
// anexo H, más el comportamiento de describeRack con canales inactivos y plugins faltantes a nivel de descripción.

#include "GraphTestUtils.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace backlinedsp;
using namespace backlinedsp::test;

namespace
{
std::vector<NodeDesc> nodesOfChannel(const GraphDescription& desc, std::uint32_t channel)
{
    std::vector<NodeDesc> result;
    for (const auto& node : desc.nodes)
        if (node.channel.value == channel)
            result.push_back(node);
    return result;
}

std::vector<Connection> connectionsInto(const GraphDescription& desc, std::uint32_t channel)
{
    std::vector<Connection> result;
    for (const auto& c : desc.connections)
        for (const auto& node : desc.nodes)
            if (node.id == c.to && node.channel.value == channel)
                result.push_back(c);
    return result;
}

const NodeDesc* findNode(const GraphDescription& desc, NodeId id)
{
    for (const auto& node : desc.nodes)
        if (node.id == id)
            return &node;
    return nullptr;
}

bool hasConnection(const GraphDescription& desc, Connection connection)
{
    return std::find(desc.connections.begin(), desc.connections.end(), connection) != desc.connections.end();
}
} // namespace

TEST_CASE("T01 describeRack: linear channel expands to input, chain, pre, trim, output", "[graph][rack][T01]")
{
    const RackLayout rack{{linearChannel(1, {1}, {1}, {1, 2})}};
    const GraphDescription desc = describeRack(rack);

    REQUIRE(desc.nodes.size() == 6);
    const std::vector<NodeId> expectedIds{
        makeNodeId(NodeSpace::ChannelInput, 1), makeNodeId(NodeSpace::Plugin, 1),
        makeNodeId(NodeSpace::Plugin, 2),       makeNodeId(NodeSpace::ChannelPre, 1),
        makeNodeId(NodeSpace::ChannelTrim, 1),  makeNodeId(NodeSpace::ChannelOutput, 1)};
    for (std::size_t i = 0; i < expectedIds.size(); ++i)
    {
        CHECK(desc.nodes[i].id == expectedIds[i]);
        CHECK(desc.nodes[i].numChannels == 1);
        CHECK(desc.nodes[i].channel == ChannelId{1});
    }
    CHECK(desc.nodes[0].kind == NodeKind::PhysicalInput);
    CHECK(desc.nodes[0].physicalChannels == std::vector<int>{1});
    CHECK(desc.nodes[1].kind == NodeKind::Plugin);
    CHECK(desc.nodes[1].owner == 1);
    CHECK(desc.nodes[3].kind == NodeKind::Sum);
    CHECK(desc.nodes[4].kind == NodeKind::ChannelTrim);
    CHECK(desc.nodes[4].owner == 1);
    CHECK(desc.nodes[5].kind == NodeKind::PhysicalOutput);
    CHECK(desc.nodes[5].physicalChannels == std::vector<int>{1});

    const std::vector<Connection> expected{{expectedIds[0], expectedIds[1], InputPort::Main},
                                           {expectedIds[1], expectedIds[2], InputPort::Main},
                                           {expectedIds[2], expectedIds[3], InputPort::Main},
                                           {expectedIds[3], expectedIds[4], InputPort::Main},
                                           {expectedIds[4], expectedIds[5], InputPort::Main}};
    CHECK(desc.connections == expected);
}

TEST_CASE("T02 describeRack: ids are stable and local to the edited channel", "[graph][rack][T02]")
{
    RackLayout rack{{linearChannel(1, {1}, {1, 2}, {1, 2}), linearChannel(2, {2}, {1, 2}, {4})}};
    rack.channels[0].sends.push_back(sendToBus(7, 3));
    rack.channels.push_back(busChannel(3, 2, {1, 2}, {5}));

    const GraphDescription first = describeRack(rack);
    CHECK(describeRack(rack) == first);

    rack.channels[1].chain.push_back(PluginId{3});
    const GraphDescription edited = describeRack(rack);
    CHECK_FALSE(edited == first);
    CHECK(nodesOfChannel(edited, 1) == nodesOfChannel(first, 1));
    CHECK(connectionsInto(edited, 1) == connectionsInto(first, 1));
    CHECK(nodesOfChannel(edited, 3) == nodesOfChannel(first, 3));
    CHECK(connectionsInto(edited, 3) == connectionsInto(first, 3)); // el bus que recibe el envío de ch1 tampoco cambia
    CHECK(findNode(edited, plNode(3)) != nullptr);
}

TEST_CASE("T03 describeRack: free and linear forms describe the same graph", "[graph][rack][T03]")
{
    ChannelStrip voice = linearChannel(1, {1}, {1, 2}, {1, 2, 3});
    voice.sends = {sendToBus(10, 4), sendToBus(11, 5, true)};
    const ChannelStrip empty = linearChannel(2, {2, 3}, {1, 2}, {});
    const ChannelStrip bus = busChannel(4, 2, {1, 2}, {7});
    const ChannelStrip monitorBus = busChannel(5, 1, {3}, {});

    for (const ChannelStrip& strip : {voice, empty, bus, monitorBus})
    {
        RackLayout linear{{voice, empty, bus, monitorBus}};
        RackLayout freeLayout = linear;
        for (auto& s : freeLayout.channels)
            if (s.id == strip.id)
                s = toFreeForm(s);
        CHECK_FALSE(freeLayout == linear);
        CHECK(describeRack(freeLayout) == describeRack(linear));
    }

    // Un SendStrip a un bus genera un Send Host desde el trim (post) o el pre (pre-fader) hasta la entrada del bus.
    const GraphDescription desc = describeRack({{voice, empty, bus, monitorBus}});
    const NodeDesc* post = findNode(desc, ndNode(10));
    const NodeDesc* pre = findNode(desc, ndNode(11));
    REQUIRE(post != nullptr);
    REQUIRE(pre != nullptr);
    CHECK(post->kind == NodeKind::Send);
    CHECK(post->channel == ChannelId{1});
    CHECK(post->numChannels == 1);
    CHECK(hasConnection(desc, {trimNode(1), ndNode(10), InputPort::Main}));
    CHECK(hasConnection(desc, {ndNode(10), inNode(4), InputPort::Main}));
    CHECK(hasConnection(desc, {preNode(1), ndNode(11), InputPort::Main}));
    CHECK(hasConnection(desc, {ndNode(11), inNode(5), InputPort::Main}));
    CHECK_FALSE(hasConnection(desc, {trimNode(1), ndNode(11), InputPort::Main}));
    // La entrada de un bus es un Sum del ancho del bus.
    const NodeDesc* busIn = findNode(desc, inNode(4));
    REQUIRE(busIn != nullptr);
    CHECK(busIn->kind == NodeKind::Sum);
    CHECK(busIn->numChannels == 2);
}

TEST_CASE("T25 projection: classifyChannel follows rules L1 to L4", "[graph][rack][T25]")
{
    // Los 7 ejemplos del anexo E. EQ = pl1, Comp = pl2.
    ChannelStrip linearWithSend = linearChannel(2, {2}, {1, 2}, {1, 2});
    linearWithSend.sends.push_back(sendToBus(1, 4));

    ChannelStrip parallel = linearChannel(2, {2}, {1, 2}, {1, 2});
    parallel.routing = {{inNode(2), plNode(1), InputPort::Main},
                        {plNode(1), preNode(2), InputPort::Main},
                        {inNode(2), plNode(2), InputPort::Main},
                        {plNode(2), preNode(2), InputPort::Main}};

    ChannelStrip keyByRouting = linearChannel(3, {3}, {1, 2}, {2});
    keyByRouting.routing = {{inNode(3), plNode(2), InputPort::Main},
                            {plNode(2), preNode(3), InputPort::Main},
                            {inNode(1), plNode(2), InputPort::Sidechain}};

    ChannelStrip keySource = linearChannel(1, {1}, {1, 2}, {});
    keySource.sends.push_back(sendToKey(6, 2));
    const ChannelStrip keyTarget = linearChannel(3, {3}, {1, 2}, {2});

    ChannelStrip hostNodes = linearChannel(2, {2}, {1, 2}, {1});
    hostNodes.nodes.push_back({ndNode(5), NodeKind::Sum, 0, {}, 1, ChannelId{2}});
    hostNodes.routing = {{inNode(2), plNode(1), InputPort::Main},
                         {plNode(1), ndNode(5), InputPort::Main},
                         {ndNode(5), preNode(2), InputPort::Main}};

    ChannelStrip orphanEq = linearChannel(2, {2}, {1, 2}, {1, 2});
    orphanEq.routing = {{inNode(2), plNode(2), InputPort::Main}, {plNode(2), preNode(2), InputPort::Main}};

    ChannelStrip afterDeletingBranch = linearChannel(2, {2}, {1, 2}, {2, 1}); // chain en otro orden que el routing
    afterDeletingBranch.routing = {{inNode(2), plNode(1), InputPort::Main},
                                   {plNode(1), plNode(2), InputPort::Main},
                                   {plNode(2), preNode(2), InputPort::Main}};

    CHECK(classifyChannel(linearWithSend) == ChannelShape::Linear);
    CHECK(classifyChannel(parallel) == ChannelShape::Parallel);
    CHECK(classifyChannel(keyByRouting) == ChannelShape::SidechainRouting);
    CHECK(classifyChannel(keySource) == ChannelShape::Linear);
    CHECK(classifyChannel(keyTarget) == ChannelShape::Linear);
    CHECK(classifyChannel(hostNodes) == ChannelShape::HostNodes);
    CHECK(classifyChannel(orphanEq) == ChannelShape::NotAChain);
    CHECK(classifyChannel(afterDeletingBranch) == ChannelShape::Linear);

    // Orden de las reglas: L1 gana a L2 y L2 a L3.
    ChannelStrip hostAndKey = hostNodes;
    hostAndKey.routing.push_back({inNode(1), plNode(1), InputPort::Sidechain});
    CHECK(classifyChannel(hostAndKey) == ChannelShape::HostNodes);
    ChannelStrip keyAndParallel = parallel;
    keyAndParallel.routing.push_back({inNode(1), plNode(2), InputPort::Sidechain});
    CHECK(classifyChannel(keyAndParallel) == ChannelShape::SidechainRouting);
    // Entrada Main desde otro canal: no es una cadena.
    ChannelStrip crossInput = linearChannel(2, {2}, {1, 2}, {1});
    crossInput.routing = {{inNode(1), plNode(1), InputPort::Main}, {plNode(1), preNode(2), InputPort::Main}};
    CHECK(classifyChannel(crossInput) == ChannelShape::NotAChain);

    // classifyChannel(toLinearForm(s)) == classifyChannel(s) para todos.
    for (const ChannelStrip& s : {linearWithSend, parallel, keyByRouting, keySource, keyTarget, hostNodes, orphanEq,
                                  afterDeletingBranch, crossInput})
        CHECK(classifyChannel(toLinearForm(s)) == classifyChannel(s));
}

TEST_CASE("T26 projection: linear and free forms round trip", "[graph][rack][T26]")
{
    ChannelStrip withSends = linearChannel(1, {1, 2}, {1, 2}, {3, 1, 2});
    withSends.sends = {sendToBus(4, 9), sendToKey(5, 7)};
    withSends.gainDb = -3.0f;
    for (const ChannelStrip& s : {withSends, linearChannel(2, {3}, {3}, {}), busChannel(9, 2, {1, 2}, {8})})
    {
        const ChannelStrip freeForm = toFreeForm(s);
        CHECK_FALSE(freeForm.routing.empty());
        CHECK(classifyChannel(freeForm) == ChannelShape::Linear);
        CHECK(toLinearForm(freeForm) == s);
        CHECK(toFreeForm(freeForm) == freeForm); // un canal ya libre se devuelve igual
    }

    // Un routing lineal queda con routing y nodes vacíos y chain en el orden del routing.
    ChannelStrip reordered = linearChannel(2, {2}, {1, 2}, {2, 1});
    reordered.routing = {{inNode(2), plNode(1), InputPort::Main},
                         {plNode(1), plNode(2), InputPort::Main},
                         {plNode(2), preNode(2), InputPort::Main}};
    const ChannelStrip linear = toLinearForm(reordered);
    CHECK(linear.routing.empty());
    CHECK(linear.nodes.empty());
    CHECK(linear.chain == std::vector<PluginId>{PluginId{1}, PluginId{2}});

    // Un canal no lineal se devuelve igual.
    ChannelStrip parallel = reordered;
    parallel.routing.push_back({inNode(2), plNode(2), InputPort::Main});
    CHECK(toLinearForm(parallel) == parallel);
}

TEST_CASE("describeRack: inactive channels and missing plugins (description level)", "[graph][rack]")
{
    // ch5 inactivo con envío a ch4 y key a pl2: no se describe nada de ch5 y desaparecen su envío y su key.
    ChannelStrip ch1 = linearChannel(1, {1}, {1, 2}, {1});
    ch1.sends.push_back(sendToBus(20, 6)); // a un bus inactivo: se omite
    const ChannelStrip ch2 = linearChannel(2, {2}, {1, 2}, {2});
    ChannelStrip ch5 = linearChannel(5, {5}, {1, 2}, {9});
    ch5.active = false;
    ch5.sends = {sendToBus(21, 4), sendToKey(22, 2)};
    ChannelStrip bus6 = busChannel(6, 2, {1, 2}, {});
    bus6.active = false;
    const RackLayout rack{{ch1, ch2, busChannel(4, 2, {1, 2}, {}), ch5, bus6}};
    const GraphDescription desc = describeRack(rack);
    CHECK(nodesOfChannel(desc, 5).empty());
    CHECK(nodesOfChannel(desc, 6).empty());
    CHECK(findNode(desc, ndNode(20)) == nullptr);
    CHECK(findNode(desc, ndNode(21)) == nullptr);
    CHECK(findNode(desc, ndNode(22)) == nullptr);
    CHECK(findNode(desc, plNode(9)) == nullptr);
    for (const auto& c : desc.connections)
    {
        CHECK(findNode(desc, c.from) != nullptr);
        CHECK(findNode(desc, c.to) != nullptr);
    }

    // Canal libre con un plugin en routing que no está en ningún chain: Sum de paso con su NodeId; la key hacia él se
    // omite y una key desde un canal inactivo también.
    ChannelStrip freeCh = linearChannel(3, {3}, {1, 2}, {1});
    freeCh.chain = {PluginId{30}};
    freeCh.routing = {{inNode(3), plNode(31), InputPort::Main},
                      {plNode(31), plNode(30), InputPort::Main},
                      {plNode(30), preNode(3), InputPort::Main},
                      {inNode(1), plNode(31), InputPort::Sidechain},
                      {inNode(5), plNode(30), InputPort::Sidechain}};
    const GraphDescription freeDesc = describeRack({{ch1, freeCh, ch5}});
    const NodeDesc* pass = findNode(freeDesc, plNode(31));
    REQUIRE(pass != nullptr);
    CHECK(pass->kind == NodeKind::Sum);
    CHECK(pass->channel == ChannelId{3});
    CHECK(hasConnection(freeDesc, {inNode(3), plNode(31), InputPort::Main}));
    CHECK(hasConnection(freeDesc, {plNode(31), plNode(30), InputPort::Main}));
    CHECK_FALSE(hasConnection(freeDesc, {inNode(1), plNode(31), InputPort::Sidechain}));
    CHECK_FALSE(hasConnection(freeDesc, {inNode(5), plNode(30), InputPort::Sidechain}));

    // Canal de entrada sin entradas asignadas: entrada Sum estéreo (silencio) y salida PhysicalOutput sin canales.
    const GraphDescription silent = describeRack({{linearChannel(7, {}, {}, {})}});
    REQUIRE(silent.nodes.size() == 4);
    CHECK(silent.nodes[0].kind == NodeKind::Sum);
    CHECK(silent.nodes[0].numChannels == 2);
    CHECK(silent.nodes[3].kind == NodeKind::PhysicalOutput);
    CHECK(silent.nodes[3].physicalChannels.empty());
}
