// Tests de WS-025 sobre el editor de sesion: routing libre (conexiones, nodos, envios, buses, forma lineal), purga al
// borrar y bindings del mapa de control. Sin motor ni red: SessionEditor aplica los comandos al modelo. ASCII en los
// nombres (ctest/Windows).

#include "Ws025Support.h"
#include "backlinedsp/session/StripBridge.h"
#include "engine/SessionEditor.h"
#include "engine/ShowMode.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <limits>

using namespace backlinedsp;
using backlinedsp::testing::routingSession;
using json = nlohmann::json;

namespace
{
struct Fixture
{
    explicit Fixture(EditionLimits l = {}) : limits(l), editor(session, limits)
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

    ChannelShape shapeOf(std::uint32_t id)
    {
        return classifyChannel(toStripDescription(channel(id), session));
    }

    SessionModel session = routingSession();
    EditionLimits limits;
    SessionEditor editor;
};

constexpr Endpoint kIn{EndpointKind::In, 0};
constexpr Endpoint kPre{EndpointKind::Pre, 0};
constexpr Endpoint kTrim{EndpointKind::Trim, 0};

constexpr Endpoint pl(std::uint32_t n)
{
    return {EndpointKind::Plugin, n};
}
constexpr Endpoint nd(std::uint32_t n)
{
    return {EndpointKind::Node, n};
}
constexpr Endpoint otherIn(std::uint32_t n)
{
    return {EndpointKind::OtherIn, n};
}

ErrorCode codeOf(const EditOutcome& outcome)
{
    REQUIRE(outcome.error.has_value());
    return outcome.error->code;
}

std::string dataField(const EditOutcome& outcome, const char* key)
{
    return json::parse(outcome.data).at(key).get<std::string>();
}

SendAdd sendTo(std::uint32_t from, std::uint32_t bus, std::uint32_t key = 0, bool pre = false)
{
    SendAdd c;
    c.channelId = ChannelId{from};
    c.toBus = ChannelId{bus};
    c.toSidechain = PluginId{key};
    c.pre = pre;
    return c;
}
} // namespace

TEST_CASE("ws025 channel.addBus creates a bus and respects width and limits", "[protocol][routing]")
{
    Fixture f;
    const auto added = f.run(ChannelAddBus{"Bus FX", 1, {7, 8}});
    REQUIRE(added.ok());
    CHECK(dataField(added, "channelId") == "ch6");
    const auto& bus = f.channel(6);
    CHECK(bus.kind == ChannelKind::Bus);
    CHECK(bus.busWidth == 1);
    CHECK(bus.in.empty());
    CHECK(bus.out == std::vector<int>{7, 8});
    CHECK(bus.name == "Bus FX");
    CHECK(f.session.nextId.ch == 7);

    CHECK(codeOf(f.run(ChannelAddBus{"x", 3, {}})) == ErrorCode::ProtocolBadMessage);
    CHECK(codeOf(f.run(ChannelAddBus{"x", 2, {0}})) == ErrorCode::ProtocolBadMessage);

    Fixture limited(kReferenceLimits); // el fixture ya tiene 4 canales activos de 4
    const auto refused = limited.run(ChannelAddBus{"Bus", 2, {}});
    CHECK(codeOf(refused) == ErrorCode::LimitChannels);
    CHECK(limited.session.channels.size() == 5);
}

TEST_CASE("ws025 send.add to a bus keeps the channel linear and numbers host nodes", "[protocol][routing]")
{
    Fixture f;
    const auto added = f.run(sendTo(1, 5));
    REQUIRE(added.ok());
    CHECK(dataField(added, "nodeId") == "nd1");
    REQUIRE(f.channel(1).sends.size() == 1);
    CHECK(f.channel(1).sends[0].toBus == ChannelId{5});
    CHECK(f.channel(1).sends[0].pre == false);
    CHECK(f.channel(1).routing.empty());
    CHECK(f.shapeOf(1) == ChannelShape::Linear);

    const auto second = f.run(sendTo(2, 5, 0, true));
    REQUIRE(second.ok());
    CHECK(dataField(second, "nodeId") == "nd2");
    CHECK(f.channel(2).sends[0].pre == true);
    CHECK(f.session.nextId.nd == 3);
}

TEST_CASE("ws025 send.add to a sidechain key and its invalid targets", "[protocol][routing]")
{
    Fixture f;
    const auto key = f.run(sendTo(2, 0, 2)); // ch2 -> key de pl2 (que vive en ch1)
    REQUIRE(key.ok());
    CHECK(f.channel(2).sends[0].toSidechain == PluginId{2});
    CHECK(f.shapeOf(2) == ChannelShape::Linear);

    f.session.plugins[1].sidechainChannels = 0; // pl2 se preparo sin bus de sidechain
    CHECK(codeOf(f.run(sendTo(3, 0, 2))) == ErrorCode::RoutingNoSidechain);

    CHECK(codeOf(f.run(sendTo(1, 3))) == ErrorCode::RoutingBadEndpoint); // ch3 no es un bus
    CHECK(codeOf(f.run(sendTo(1, 99))) == ErrorCode::NotFoundChannel);
    CHECK(codeOf(f.run(sendTo(1, 0, 99))) == ErrorCode::NotFoundNode);
    CHECK(codeOf(f.run(sendTo(99, 5))) == ErrorCode::NotFoundChannel);
    CHECK(codeOf(f.run(sendTo(1, 5, 1))) == ErrorCode::ProtocolBadMessage); // dos destinos
    CHECK(f.session.nextId.nd == 2);                                        // los fallos no gastan ids
}

TEST_CASE("ws025 send.add rejects cycles between buses and key feedback", "[protocol][routing]")
{
    Fixture f;
    REQUIRE(f.run(ChannelAddBus{"Bus B", 2, {}}).ok());            // ch6
    CHECK(codeOf(f.run(sendTo(5, 5))) == ErrorCode::RoutingCycle); // un bus a si mismo
    REQUIRE(f.run(sendTo(5, 6)).ok());
    CHECK(codeOf(f.run(sendTo(6, 5))) == ErrorCode::RoutingCycle); // bus A -> bus B -> bus A
    CHECK(f.channel(6).sends.empty());

    // La key de un plugin alimentada desde el pre de su propio canal cierra un bucle.
    CHECK(codeOf(f.run(sendTo(1, 0, 2, true))) == ErrorCode::RoutingCycle);
    CHECK(f.channel(1).sends.empty());
    CHECK(f.session.nextId.nd == 2); // solo el envio 5 -> 6 consumio un id
}

TEST_CASE("ws025 send.set changes level mute and pre, and send.remove deletes it", "[protocol][routing]")
{
    Fixture f;
    const auto id = makeNodeId(NodeSpace::Host, 1);
    REQUIRE(f.run(sendTo(1, 5)).ok());

    SendSet set;
    set.channelId = ChannelId{1};
    set.nodeId = id;
    set.gainDb = -9.0f;
    set.mute = true;
    set.pre = true;
    REQUIRE(f.run(set).ok());
    const auto& send = f.channel(1).sends[0];
    CHECK(send.gainDb == -9.0f);
    CHECK(send.mute);
    CHECK(send.pre);

    set.gainDb = std::numeric_limits<float>::infinity();
    CHECK(codeOf(f.run(set)) == ErrorCode::ProtocolBadMessage);
    set.gainDb.reset();
    set.nodeId = makeNodeId(NodeSpace::Host, 9);
    CHECK(codeOf(f.run(set)) == ErrorCode::NotFoundNode);

    CHECK(codeOf(f.run(SendRemove{ChannelId{1}, makeNodeId(NodeSpace::Host, 9)})) == ErrorCode::NotFoundNode);
    REQUIRE(f.run(SendRemove{ChannelId{1}, id}).ok());
    CHECK(f.channel(1).sends.empty());
}

TEST_CASE("ws025 routing.connect makes a parallel branch and the shape follows", "[protocol][routing]")
{
    Fixture f;
    REQUIRE(f.channel(1).routing.empty());
    REQUIRE(f.shapeOf(1) == ChannelShape::Linear);

    REQUIRE(f.run(RoutingConnect{ChannelId{1}, kIn, pl(2), InputPort::Main}).ok());
    // El canal paso a forma libre: in->pl1->pl2->pre mas la rama in->pl2.
    CHECK(f.channel(1).routing.size() == 4);
    CHECK(f.shapeOf(1) == ChannelShape::Parallel);
    CHECK(f.channel(1).chain == std::vector<PluginId>{PluginId{1}, PluginId{2}});
}

TEST_CASE("ws025 routing.connect on an existing link changes nothing", "[protocol][routing]")
{
    Fixture f;
    const auto before = f.channel(1);
    REQUIRE(f.run(RoutingConnect{ChannelId{1}, kIn, pl(1), InputPort::Main}).ok()); // ya implicita en la cadena
    CHECK(f.channel(1) == before);
    CHECK(f.channel(1).routing.empty());
}

TEST_CASE("ws025 routing.connect rejects cycles and leaves the model intact", "[protocol][routing]")
{
    Fixture f;
    const auto before = f.channel(1);
    CHECK(codeOf(f.run(RoutingConnect{ChannelId{1}, pl(2), pl(1), InputPort::Main})) == ErrorCode::RoutingCycle);
    CHECK(codeOf(f.run(RoutingConnect{ChannelId{1}, pl(1), pl(1), InputPort::Main})) == ErrorCode::RoutingCycle);
    CHECK(f.channel(1) == before);
}

TEST_CASE("ws025 routing.connect validates endpoints direction and sidechain", "[protocol][routing]")
{
    Fixture f;
    const auto connect = [&](std::uint32_t ch, Endpoint from, Endpoint to, InputPort port = InputPort::Main)
    { return f.run(RoutingConnect{ChannelId{ch}, from, to, port}); };

    CHECK(codeOf(connect(99, kIn, pl(1))) == ErrorCode::NotFoundChannel);
    CHECK(codeOf(connect(1, kIn, pl(99))) == ErrorCode::NotFoundEndpoint);
    CHECK(codeOf(connect(1, nd(9), pl(1))) == ErrorCode::NotFoundEndpoint);
    CHECK(codeOf(connect(1, otherIn(99), pl(1))) == ErrorCode::NotFoundEndpoint);
    CHECK(codeOf(connect(1, kPre, pl(1))) == ErrorCode::RoutingBadEndpoint);
    CHECK(codeOf(connect(1, kTrim, kPre)) == ErrorCode::RoutingBadEndpoint);
    CHECK(codeOf(connect(1, pl(1), kIn)) == ErrorCode::RoutingBadEndpoint);
    CHECK(codeOf(connect(1, pl(1), otherIn(2))) == ErrorCode::RoutingBadEndpoint);
    CHECK(codeOf(connect(2, kIn, pl(2))) == ErrorCode::RoutingBadEndpoint); // pl2 es de ch1
    CHECK(codeOf(connect(1, otherIn(2), kPre, InputPort::Sidechain)) == ErrorCode::RoutingBadEndpoint);

    f.session.plugins[1].sidechainChannels = 0;
    CHECK(codeOf(connect(1, otherIn(2), pl(2), InputPort::Sidechain)) == ErrorCode::RoutingNoSidechain);
    CHECK(f.channel(1).routing.empty()); // nada de lo anterior toco el canal

    f.session.plugins[1].sidechainChannels = 2;
    REQUIRE(connect(1, otherIn(2), pl(2), InputPort::Sidechain).ok());
    CHECK(f.shapeOf(1) == ChannelShape::SidechainRouting);
    // "ch1.in" del propio canal es su entrada: se normaliza a "in".
    REQUIRE(connect(1, otherIn(1), pl(2)).ok());
    CHECK(std::count_if(f.channel(1).routing.begin(), f.channel(1).routing.end(),
                        [](const ConnectionModel& c) { return c.from == kIn && c.to == pl(2); }) == 1);
}

TEST_CASE("ws025 routing.disconnect removes a branch, reports missing cables and keeps the last one",
          "[protocol][routing]")
{
    Fixture f;
    REQUIRE(f.run(RoutingConnect{ChannelId{1}, kIn, pl(2), InputPort::Main}).ok());
    REQUIRE(f.shapeOf(1) == ChannelShape::Parallel);
    REQUIRE(f.run(RoutingDisconnect{ChannelId{1}, kIn, pl(2), InputPort::Main}).ok());
    CHECK(f.channel(1).routing.size() == 3);
    CHECK(f.shapeOf(1) == ChannelShape::Linear); // cadena explicita: in->pl1->pl2->pre

    CHECK(codeOf(f.run(RoutingDisconnect{ChannelId{1}, kIn, pl(2), InputPort::Main})) == ErrorCode::NotFoundConnection);
    CHECK(codeOf(f.run(RoutingDisconnect{ChannelId{99}, kIn, pl(2), InputPort::Main})) == ErrorCode::NotFoundChannel);

    // ch2 no tiene plugins: su unica conexion es in->pre y quitarla dejaria un routing vacio (= lineal).
    CHECK(codeOf(f.run(RoutingDisconnect{ChannelId{2}, kIn, kPre, InputPort::Main})) == ErrorCode::RoutingBadEndpoint);
    CHECK(f.channel(2).routing.empty());
}

TEST_CASE("ws025 routing nodes: add, connect through them, remove", "[protocol][routing]")
{
    Fixture f;
    const auto added = f.run(RoutingAddNode{ChannelId{1}, HostNodeKind::Sum});
    REQUIRE(added.ok());
    CHECK(dataField(added, "nodeId") == "nd1");
    REQUIRE(f.channel(1).nodes.size() == 1);
    CHECK(f.channel(1).nodes[0].kind == HostNodeKind::Sum);
    CHECK_FALSE(f.channel(1).routing.empty()); // el canal paso a forma libre
    CHECK(f.shapeOf(1) == ChannelShape::HostNodes);

    REQUIRE(f.run(RoutingConnect{ChannelId{1}, pl(2), nd(1), InputPort::Main}).ok());
    REQUIRE(f.run(RoutingConnect{ChannelId{1}, nd(1), kPre, InputPort::Main}).ok());
    const auto connections = f.channel(1).routing.size();

    CHECK(codeOf(f.run(RoutingRemoveNode{ChannelId{1}, makeNodeId(NodeSpace::Host, 7)})) == ErrorCode::NotFoundNode);
    REQUIRE(f.run(RoutingRemoveNode{ChannelId{1}, makeNodeId(NodeSpace::Host, 1)}).ok());
    CHECK(f.channel(1).nodes.empty());
    CHECK(f.channel(1).routing.size() == connections - 2);
    for (const auto& c : f.channel(1).routing)
    {
        CHECK(c.from != nd(1));
        CHECK(c.to != nd(1));
    }
}

TEST_CASE("ws025 routing.toLinear returns a chain to the linear form and refuses the rest", "[protocol][routing]")
{
    Fixture f;
    const auto original = f.channel(1);
    REQUIRE(f.run(RoutingToLinear{ChannelId{1}}).ok()); // ya era lineal
    CHECK(f.channel(1) == original);

    REQUIRE(f.run(RoutingConnect{ChannelId{1}, kIn, pl(2), InputPort::Main}).ok());
    CHECK(codeOf(f.run(RoutingToLinear{ChannelId{1}})) == ErrorCode::RoutingNotLinear);
    CHECK(f.shapeOf(1) == ChannelShape::Parallel); // el rechazo no cambia nada

    REQUIRE(f.run(RoutingDisconnect{ChannelId{1}, kIn, pl(2), InputPort::Main}).ok());
    REQUIRE(f.run(RoutingToLinear{ChannelId{1}}).ok());
    CHECK(f.channel(1) == original); // misma cadena, routing y nodos vacios
    CHECK(codeOf(f.run(RoutingToLinear{ChannelId{99}})) == ErrorCode::NotFoundChannel);
}

TEST_CASE("ws025 removing a plugin reconnects its neighbours and drops sends to its key", "[protocol][routing]")
{
    Fixture f;
    // Cadena explicita (forma libre) in->pl1->pl2->pre.
    REQUIRE(f.run(RoutingConnect{ChannelId{1}, kIn, pl(2), InputPort::Main}).ok());
    REQUIRE(f.run(RoutingDisconnect{ChannelId{1}, kIn, pl(2), InputPort::Main}).ok());
    REQUIRE(f.run(sendTo(2, 0, 1)).ok()); // ch2 -> key de pl1
    REQUIRE(f.channel(2).sends.size() == 1);

    REQUIRE(f.run(PluginRemove{PluginId{1}}).ok());
    CHECK(f.channel(2).sends.empty());
    const auto& routing = f.channel(1).routing;
    CHECK(routing.size() == 2);
    CHECK(std::count(routing.begin(), routing.end(), ConnectionModel{kIn, pl(2), InputPort::Main}) == 1);
    CHECK(std::count(routing.begin(), routing.end(), ConnectionModel{pl(2), kPre, InputPort::Main}) == 1);
    CHECK(f.shapeOf(1) == ChannelShape::Linear);
}

TEST_CASE("ws025 removing a bus drops the sends and taps that name it", "[protocol][routing]")
{
    Fixture f;
    REQUIRE(f.run(sendTo(2, 5)).ok());
    REQUIRE(f.run(RoutingConnect{ChannelId{1}, otherIn(5), pl(2), InputPort::Sidechain}).ok());
    REQUIRE(f.channel(2).sends.size() == 1);
    // Si ch1 tambien enviara al bus, la toma de su entrada hacia pl2 cerraria un bucle.
    CHECK(codeOf(f.run(sendTo(1, 5))) == ErrorCode::RoutingCycle);

    REQUIRE(f.run(ChannelRemove{ChannelId{5}}).ok());
    CHECK(f.channel(2).sends.empty());
    for (const auto& c : f.channel(1).routing)
        CHECK(c.from != otherIn(5));
}

TEST_CASE("ws025 moving a plugin to another channel cuts its cables in the old one", "[protocol][routing]")
{
    Fixture f;
    REQUIRE(f.run(RoutingConnect{ChannelId{1}, kIn, pl(2), InputPort::Main}).ok());
    REQUIRE(f.run(PluginMove{PluginId{2}, ChannelId{2}, 0}).ok());
    for (const auto& c : f.channel(1).routing)
    {
        CHECK(c.from != pl(2));
        CHECK(c.to != pl(2));
    }
    CHECK(f.channel(2).chain == std::vector<PluginId>{PluginId{2}});
}

TEST_CASE("ws025 control bindings: add, update, remove with typed errors", "[protocol][control]")
{
    Fixture f;
    ControlAction recall;
    recall.snapshot = SnapshotId{1};

    const auto added = f.run(ControlBindingAdd{*parseMidiSource("pc:1:5"), recall, "Cancion 1"});
    REQUIRE(added.ok());
    CHECK(dataField(added, "bindingId") == "bd1");
    REQUIRE(f.session.control.bindings.size() == 1);
    CHECK(f.session.control.nextBindingId == 2);
    CHECK(f.session.control.bindings[0].label == "Cancion 1");

    ControlAction missing;
    missing.snapshot = SnapshotId{9};
    CHECK(codeOf(f.run(ControlBindingAdd{*parseMidiSource("pc:1:6"), missing, ""})) == ErrorCode::NotFoundSnapshot);
    ControlAction badParam;
    badParam.kind = ControlActionKind::SetParam;
    badParam.param = {PluginId{2}, ParamId{4242}};
    CHECK(codeOf(f.run(ControlBindingAdd{*parseMidiSource("cc:*:7"), badParam, ""})) == ErrorCode::NotFoundParam);
    ControlAction badBypass;
    badBypass.kind = ControlActionKind::SetBypass;
    badBypass.plugin = PluginId{9};
    CHECK(codeOf(f.run(ControlBindingAdd{*parseMidiSource("note:1:36"), badBypass, ""})) == ErrorCode::NotFoundNode);
    ControlAction badMute;
    badMute.kind = ControlActionKind::SetMute;
    badMute.channel = ChannelId{9};
    CHECK(codeOf(f.run(ControlBindingAdd{*parseMidiSource("note:1:36"), badMute, ""})) == ErrorCode::NotFoundChannel);
    CHECK(codeOf(f.run(ControlBindingAdd{MidiSource{MidiSourceKind::ProgramChange, 17, 0, std::nullopt}, recall,
                                         ""})) == ErrorCode::ControlInvalidSource);
    CHECK(codeOf(f.run(ControlBindingAdd{MidiSource{MidiSourceKind::Note, 1, 36, 5}, recall, ""})) ==
          ErrorCode::ControlInvalidSource);
    CHECK(f.session.control.bindings.size() == 1); // los rechazos no gastan ids
    CHECK(f.session.control.nextBindingId == 2);

    ControlBindingUpdate update;
    update.bindingId = 1;
    update.source = *parseMidiSource("pc:2:9");
    update.label = "Balada";
    REQUIRE(f.run(update).ok());
    CHECK(toString(f.session.control.bindings[0].source) == "pc:2:9");
    CHECK(f.session.control.bindings[0].label == "Balada");
    CHECK(f.session.control.bindings[0].action == recall);
    update.bindingId = 9;
    CHECK(codeOf(f.run(update)) == ErrorCode::ControlNotFoundBinding);

    CHECK(codeOf(f.run(ControlBindingRemove{9})) == ErrorCode::ControlNotFoundBinding);
    REQUIRE(f.run(ControlBindingRemove{1}).ok());
    CHECK(f.session.control.bindings.empty());
    CHECK(codeOf(f.run(ControlBindingRemove{1})) == ErrorCode::ControlNotFoundBinding);
}

TEST_CASE("ws025 show mode policy blocks routing, plugins and devices but not levels", "[protocol][show]")
{
    const auto locked = [](const Command& c) { return isLockedByShowMode(c); };
    CHECK(locked(RoutingConnect{}));
    CHECK(locked(RoutingDisconnect{}));
    CHECK(locked(RoutingAddNode{}));
    CHECK(locked(RoutingRemoveNode{}));
    CHECK(locked(SendAdd{}));
    CHECK(locked(SendRemove{}));
    CHECK(locked(RoutingToLinear{}));
    CHECK(locked(ChannelAddBus{}));
    CHECK(locked(ChannelAdd{}));
    CHECK(locked(ChannelRemove{}));
    CHECK(locked(PluginLoad{}));
    CHECK(locked(PluginRemove{}));
    CHECK(locked(PluginMove{}));
    CHECK(locked(PluginReplace{}));
    CHECK(locked(AudioSetDevice{}));
    CHECK(locked(SnapshotUpdate{}));
    CHECK(locked(SnapshotDelete{}));

    ChannelSet patch;
    patch.in = std::vector<int>{1};
    CHECK(locked(patch));
    ChannelSet level;
    level.gainDb = -3.0f;
    level.mute = true;
    level.name = "x";
    CHECK_FALSE(locked(level));

    SendSet gain;
    gain.gainDb = -3.0f;
    gain.mute = true;
    CHECK_FALSE(locked(gain));
    gain.pre = true;
    CHECK(locked(gain));

    CHECK_FALSE(locked(ParamSet{}));
    CHECK_FALSE(locked(PluginBypass{}));
    CHECK_FALSE(locked(SnapshotRecall{}));
    CHECK_FALSE(locked(SnapshotSave{}));
    CHECK_FALSE(locked(SnapshotRename{}));
    CHECK_FALSE(locked(ShowSet{}));
    CHECK(locked(ControlLearnStart{})); // WS-062: el control externo se congela en SHOW
    CHECK_FALSE(locked(ControlLearnCancel{}));
    CHECK_FALSE(locked(ScannerUnblacklist{}));
}
