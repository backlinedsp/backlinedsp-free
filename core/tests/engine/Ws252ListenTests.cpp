// WS-252 (parte a1) · Bus de escucha: funciones puras de engine/Listen.h (disponibilidad y motivo, solapes, salidas
// libres, ids y expansión del layout) y el medidor `meters.listen` del codec. Sin audio ni hardware. Nombres de
// TEST_CASE en ASCII (ctest en Windows).

#include "backlinedsp/audio/Meters.h"
#include "backlinedsp/protocol/Codec.h"
#include "engine/Listen.h"
#include "graph/GraphCompiler.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace backlinedsp;
using json = nlohmann::json;

namespace
{
ChannelModel channelOut(std::uint32_t id, std::vector<int> out, ChannelKind kind = ChannelKind::Input)
{
    ChannelModel c;
    c.id = ChannelId{id};
    c.name = "Canal " + std::to_string(id);
    c.kind = kind;
    if (kind == ChannelKind::Input)
        c.in = {static_cast<int>(id)};
    c.out = std::move(out);
    return c;
}

/// ch1 (salida 1-2), ch2 (salida 1-2), ch3 (bus, salida 5), ch4 (sin salida: sólo grupo).
SessionModel session()
{
    SessionModel s;
    s.channels = {channelOut(1, {1, 2}), channelOut(2, {1, 2}), channelOut(3, {5}, ChannelKind::Bus),
                  channelOut(4, {})};
    return s;
}

ListenConfig listenOn(std::vector<int> outputs, ListenPoint point = ListenPoint::Pfl)
{
    ListenConfig config;
    config.outputs = std::move(outputs);
    config.point = point;
    return config;
}

const SendStrip* findSend(const ChannelStrip& strip, NodeId id)
{
    const auto it =
        std::find_if(strip.sends.begin(), strip.sends.end(), [&](const SendStrip& s) { return s.id == id; });
    return it == strip.sends.end() ? nullptr : &*it;
}

bool hasConnection(const GraphDescription& desc, NodeId from, NodeId to)
{
    return std::any_of(desc.connections.begin(), desc.connections.end(),
                       [&](const Connection& c) { return c.from == from && c.to == to; });
}
} // namespace

TEST_CASE("ws252a listen: availability reasons", "[ws252a][listen]")
{
    const SessionModel s = session();
    const std::vector<int> opened = {1, 2, 3, 4, 5, 6};

    // Sin designar.
    CHECK(listenAvailability(ListenConfig{}, s, true, opened).state == ListenState::None);

    // Mal formada: más de dos, < 1, repetida.
    CHECK(listenAvailability(listenOn({3, 4, 6}), s, true, opened).state == ListenState::Invalid);
    CHECK(listenAvailability(listenOn({0}), s, true, opened).state == ListenState::Invalid);
    CHECK(listenAvailability(listenOn({3, 3}), s, true, opened).state == ListenState::Invalid);

    // Solape con la salida de un canal y de un bus (y el motivo nombra a todos, en orden de sesión). Va antes que el
    // dispositivo: se ve aunque no haya audio.
    const auto overlap = listenAvailability(listenOn({2, 5}), s, false, {});
    CHECK(overlap.state == ListenState::Overlap);
    CHECK(overlap.overlapping == std::vector<ChannelId>{ChannelId{1}, ChannelId{2}, ChannelId{3}});

    // Sin dispositivo abierto.
    CHECK(listenAvailability(listenOn({3, 4}), s, false, {}).state == ListenState::NoDevice);

    // Salidas que el dispositivo no abrió.
    const auto missing = listenAvailability(listenOn({4, 7}), s, true, opened);
    CHECK(missing.state == ListenState::MissingChannels);
    CHECK(missing.missing == std::vector<int>{7});

    // Disponible: par y mono.
    CHECK(listenAvailability(listenOn({3, 4}), s, true, opened).state == ListenState::Ok);
    CHECK(listenAvailability(listenOn({6}), s, true, opened).state == ListenState::Ok);

    CHECK(std::string(toString(ListenState::MissingChannels)) == "missingChannels");
    CHECK(std::string(toString(ListenState::Ok)) == "ok");
    CHECK(std::string(toString(SoloRouting::Listen)) == "listen");
    CHECK(std::string(toString(SoloRouting::InPlace)) == "inPlace");
}

TEST_CASE("ws252a listen: overlap and free outputs", "[ws252a][listen]")
{
    const SessionModel s = session();
    CHECK(isValidListenOutputs(std::vector<int>{3, 4}));
    CHECK(isValidListenOutputs(std::vector<int>{3}));
    CHECK_FALSE(isValidListenOutputs(std::vector<int>{}));
    CHECK(listenOverlap(s, std::vector<int>{3, 4}).empty());
    CHECK(listenOverlap(s, std::vector<int>{1}) == std::vector<ChannelId>{ChannelId{1}, ChannelId{2}});
    CHECK(freeListenOutputs(s, 6) == std::vector<int>{3, 4, 6});
    CHECK(freeListenOutputs(s, 2).empty()); // «Sin salidas libres: todas las usa algún canal»
    CHECK(freeListenOutputs(SessionModel{}, 2) == std::vector<int>{1, 2});
}

TEST_CASE("ws252a listen: node ids of the listen bus and its taps", "[ws252a][listen]")
{
    CHECK(kListenChannelId.value == kNodeNumberMask);
    const NodeId tap = listenTapId(ChannelId{3});
    CHECK(nodeSpace(tap) == NodeSpace::Listen);
    CHECK(nodeNumber(tap) == 3u);
    CHECK(graph_detail::formatNodeId(tap) == "ls3");
    CHECK(isListenNodeId(tap));
    CHECK(isListenNodeId(makeNodeId(NodeSpace::ChannelInput, kListenChannelId.value)));
    CHECK(isListenNodeId(makeNodeId(NodeSpace::ChannelPre, kListenChannelId.value)));
    CHECK(isListenNodeId(makeNodeId(NodeSpace::ChannelTrim, kListenChannelId.value)));
    CHECK(isListenNodeId(makeNodeId(NodeSpace::ChannelOutput, kListenChannelId.value)));
    CHECK_FALSE(isListenNodeId(makeNodeId(NodeSpace::ChannelTrim, 3)));
    CHECK_FALSE(isListenNodeId(makeNodeId(NodeSpace::Plugin, kListenChannelId.value)));
    CHECK_FALSE(isListenNodeId(makeNodeId(NodeSpace::Host, kListenChannelId.value)));
}

TEST_CASE("ws252a listen: layout adds the bus and one tap per active soloed channel", "[ws252a][listen]")
{
    RackLayout rack;
    ChannelStrip ch1;
    ch1.id = ChannelId{1};
    ch1.inputs = {1};
    ch1.outputs = {1, 2};
    ChannelStrip ch2 = ch1;
    ch2.id = ChannelId{2};
    ch2.inputs = {2};
    ChannelStrip ch3 = ch1;
    ch3.id = ChannelId{3};
    ch3.active = false; // inactivo: sin toma
    ChannelStrip bus;
    bus.id = ChannelId{4};
    bus.kind = ChannelKind::Bus;
    bus.outputs = {1, 2};
    rack.channels = {ch1, ch2, ch3, bus};

    SECTION("without solos nothing changes (the graph of today)")
    {
        RackLayout copy = rack;
        CHECK(addListenToLayout(copy, listenOn({5, 6}), {}).empty());
        CHECK(copy == rack);
        CHECK(describeRack(copy) == describeRack(rack));
        // Sin escucha designada, tampoco.
        const std::vector<ChannelId> soloed = {ChannelId{1}};
        CHECK(addListenToLayout(copy, ListenConfig{}, soloed).empty());
        CHECK(copy == rack);
        // Sólo canales inactivos o que no existen: nada.
        const std::vector<ChannelId> absent = {ChannelId{3}, ChannelId{9}};
        CHECK(addListenToLayout(copy, listenOn({5, 6}), absent).empty());
        CHECK(copy == rack);
    }
    SECTION("pfl taps from the pre, pair bus at the end")
    {
        const std::vector<ChannelId> soloed = {ChannelId{4}, ChannelId{1}, ChannelId{3}, ChannelId{9}};
        const auto taps = addListenToLayout(rack, listenOn({5, 6}), soloed);
        CHECK(taps == std::vector<ChannelId>{ChannelId{1}, ChannelId{4}}); // en el orden del layout
        REQUIRE(rack.channels.size() == 5);
        const ChannelStrip& listen = rack.channels.back();
        CHECK(listen.id == kListenChannelId);
        CHECK(listen.kind == ChannelKind::Bus);
        CHECK(listen.busWidth == 2);
        CHECK(listen.outputs == std::vector<int>{5, 6});
        CHECK(listen.chain.empty());
        CHECK(listen.sends.empty());
        const SendStrip* tap1 = findSend(rack.channels[0], listenTapId(ChannelId{1}));
        REQUIRE(tap1 != nullptr);
        CHECK(tap1->toBus == kListenChannelId);
        CHECK(tap1->preFader);
        CHECK(findSend(rack.channels[1], listenTapId(ChannelId{2})) == nullptr);
        CHECK(findSend(rack.channels[2], listenTapId(ChannelId{3})) == nullptr);
        CHECK(findSend(rack.channels[3], listenTapId(ChannelId{4})) != nullptr);

        const GraphDescription desc = describeRack(rack);
        const NodeId listenIn = makeNodeId(NodeSpace::ChannelInput, kListenChannelId.value);
        CHECK(hasConnection(desc, makeNodeId(NodeSpace::ChannelPre, 1), listenTapId(ChannelId{1})));
        CHECK(hasConnection(desc, listenTapId(ChannelId{1}), listenIn));
        CHECK(hasConnection(desc, makeNodeId(NodeSpace::ChannelPre, 4), listenTapId(ChannelId{4})));
        CHECK(hasConnection(desc, makeNodeId(NodeSpace::ChannelTrim, kListenChannelId.value),
                            makeNodeId(NodeSpace::ChannelOutput, kListenChannelId.value)));
        // Los nodos de la PA no cambian: los de antes están todos, iguales.
        const GraphDescription before = describeRack(RackLayout{{ch1, ch2, ch3, bus}});
        for (const auto& node : before.nodes)
            CHECK(std::find(desc.nodes.begin(), desc.nodes.end(), node) != desc.nodes.end());
    }
    SECTION("afl taps from the trim, mono bus")
    {
        const std::vector<ChannelId> soloed = {ChannelId{2}};
        const auto taps = addListenToLayout(rack, listenOn({6}, ListenPoint::Afl), soloed);
        REQUIRE(taps == std::vector<ChannelId>{ChannelId{2}});
        CHECK(rack.channels.back().busWidth == 1);
        const SendStrip* tap = findSend(rack.channels[1], listenTapId(ChannelId{2}));
        REQUIRE(tap != nullptr);
        CHECK_FALSE(tap->preFader);
        const GraphDescription desc = describeRack(rack);
        CHECK(hasConnection(desc, makeNodeId(NodeSpace::ChannelTrim, 2), listenTapId(ChannelId{2})));
    }
}

TEST_CASE("ws252a codec: the listen level meter travels as meters.listen", "[ws252a][codec][meters]")
{
    MetersFrame frame;
    frame.seq = 7;
    frame.readings.push_back({{MeterPoint::ChannelPost, 1, 0}, 0.5f, 0.25f});
    frame.readings.push_back({{MeterPoint::ChannelPost, kListenChannelId.value, 0}, 0.125f, 0.0625f});
    frame.readings.push_back({{MeterPoint::ChannelPost, kListenChannelId.value, 1}, 0.25f, 0.125f});
    frame.readings.push_back({{MeterPoint::ChannelInput, kListenChannelId.value, 0}, 0.5f, 0.5f}); // no viaja
    const std::string text = serialize(ServerMessage{frame});
    const json data = json::parse(text).at("data");
    REQUIRE(data.contains("listen"));
    CHECK(data.at("listen") == json::array({json::array({0.125, 0.0625}), json::array({0.25, 0.125})}));
    CHECK(data.at("channels").contains("ch1"));
    CHECK_FALSE(data.at("channels").contains(toString(kListenChannelId)));
    CHECK_FALSE(data.contains("channelsIn"));

    ErrorInfo error;
    const auto parsed = parseServerMessage(text, error);
    REQUIRE(parsed.has_value());
    const auto* back = std::get_if<MetersFrame>(&*parsed);
    REQUIRE(back != nullptr);
    std::vector<MeterReading> listen;
    for (const auto& r : back->readings)
        if (r.key.point == MeterPoint::ChannelPost && r.key.owner == kListenChannelId.value)
            listen.push_back(r);
    REQUIRE(listen.size() == 2);
    CHECK(listen[0].peak == 0.125f);
    CHECK(listen[1].rms == 0.125f);

    // Sin escucha, el cuadro es el de antes: sin la clave.
    MetersFrame classic;
    classic.seq = 1;
    classic.readings.push_back({{MeterPoint::ChannelPost, 1, 0}, 0.5f, 0.25f});
    CHECK_FALSE(json::parse(serialize(ServerMessage{classic})).at("data").contains("listen"));
}
