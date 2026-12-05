// Tests de WS-025 (b): huecos del protocolo detectados por la UI. channel.solo, audio.resetXruns,
// snapshot.setColour/setKeyTrigger, plugin.copy, valores de snapshots y sidechainChannels/metadatos de parametro en
// el estado, plugin.load que normaliza un canal libre y la lista negra. Editor sin red y motor real con cliente.
// ASCII en los nombres (ctest/Windows).

#include "Ws025Support.h"
#include "backlinedsp/session/StripBridge.h"
#include "engine/SessionEditor.h"
#include "engine/ShowMode.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <set>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using json = nlohmann::json;

namespace
{
struct Editor
{
    explicit Editor(EditionLimits l = {}) : limits(l), editor(session, limits)
    {
    }

    EditOutcome run(const Command& command)
    {
        return editor.apply(command);
    }

    ChannelModel& channel(std::uint32_t id)
    {
        const auto it = std::find_if(session.channels.begin(), session.channels.end(),
                                     [&](const ChannelModel& c) { return c.id.value == id; });
        REQUIRE(it != session.channels.end());
        return *it;
    }

    PluginModel& plugin(std::uint32_t id)
    {
        const auto it = std::find_if(session.plugins.begin(), session.plugins.end(),
                                     [&](const PluginModel& p) { return p.id.value == id; });
        REQUIRE(it != session.plugins.end());
        return *it;
    }

    Snapshot& snapshot(std::uint32_t id)
    {
        const auto it = std::find_if(session.snapshots.begin(), session.snapshots.end(),
                                     [&](const Snapshot& s) { return s.id.value == id; });
        REQUIRE(it != session.snapshots.end());
        return *it;
    }

    SessionModel session = routingSession();
    EditionLimits limits;
    SessionEditor editor;
};

std::string editError(const EditOutcome& outcome)
{
    return outcome.error ? std::string(toString(outcome.error->code)) : std::string{};
}

template <typename T> T parseAs(const std::string& text)
{
    ErrorInfo error;
    const auto parsed = parseClientMessage(text, error);
    INFO(text);
    REQUIRE(parsed.has_value());
    const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
    REQUIRE(envelope != nullptr);
    const auto* command = std::get_if<T>(&envelope->command);
    REQUIRE(command != nullptr);
    return *command;
}

ErrorCode parseFails(const std::string& text)
{
    ErrorInfo error;
    const auto parsed = parseClientMessage(text, error);
    INFO(text);
    REQUIRE_FALSE(parsed.has_value());
    return error.code;
}

/// Sesion con el ancho del bus de sidechain de cada plugin fijado, para probar que el estado lo publica.
SessionModel sessionWithSidechain()
{
    auto session = routingSession();
    session.plugins[0].sidechainChannels = 0;
    session.plugins[1].sidechainChannels = 2;
    return session;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------
// Codec
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("ws025b codec: the five new commands read their fields", "[protocol][codec][ws025b]")
{
    const auto solo = parseAs<ChannelSolo>(R"({"type":"channel.solo","id":1,"data":{"channelId":"ch2","solo":true}})");
    CHECK(solo.channelId == ChannelId{2});
    CHECK(solo.solo);

    parseAs<AudioResetXruns>(R"({"type":"audio.resetXruns","id":2,"data":{}})");

    const auto colour = parseAs<SnapshotSetColour>(
        R"({"type":"snapshot.setColour","id":3,"data":{"snapshotId":"sn1","argb":4283782485}})");
    CHECK(colour.snapshotId == SnapshotId{1});
    CHECK(colour.argb == 0xFF555555u);

    const auto key = parseAs<SnapshotSetKeyTrigger>(
        R"({"type":"snapshot.setKeyTrigger","id":4,"data":{"snapshotId":"sn2","key":"ctrl+1"}})");
    CHECK(key.key == "ctrl+1");
    CHECK(parseAs<SnapshotSetKeyTrigger>(R"({"type":"snapshot.setKeyTrigger","id":5,"data":{"snapshotId":"sn2"}})")
              .key.empty());

    const auto copy =
        parseAs<PluginCopy>(R"({"type":"plugin.copy","id":6,"data":{"nodeId":"pl2","channelId":"ch3","slot":1}})");
    CHECK(copy.nodeId == PluginId{2});
    CHECK(copy.channelId == ChannelId{3});
    CHECK(copy.slot == 1);
    CHECK_FALSE(parseAs<PluginCopy>(R"({"type":"plugin.copy","id":7,"data":{"nodeId":"pl2","channelId":"ch3"}})")
                    .slot.has_value());
}

TEST_CASE("ws025b codec: bad fields of the new commands give protocol.badMessage", "[protocol][codec][ws025b]")
{
    CHECK(parseFails(R"({"type":"channel.solo","id":1,"data":{"channelId":"ch2"}})") == ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"channel.solo","id":1,"data":{"channelId":"ch2","solo":1}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"snapshot.setColour","id":1,"data":{"snapshotId":"sn1","argb":-1}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"snapshot.setColour","id":1,"data":{"snapshotId":"sn1","argb":4294967296}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"snapshot.setColour","id":1,"data":{"snapshotId":"sn1","argb":"red"}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"plugin.copy","id":1,"data":{"nodeId":"pl2"}})") == ErrorCode::ProtocolBadMessage);
}

TEST_CASE("ws025b codec: the new commands survive a serialize and parse round trip", "[protocol][codec][ws025b]")
{
    const std::vector<Command> commands{ChannelSolo{ChannelId{3}, true},
                                        AudioResetXruns{},
                                        SnapshotSetColour{SnapshotId{2}, 0xFFE5534Bu},
                                        SnapshotSetKeyTrigger{SnapshotId{2}, "F4"},
                                        PluginCopy{PluginId{1}, ChannelId{2}, 0},
                                        PluginCopy{PluginId{1}, ChannelId{2}, std::nullopt}};
    for (const auto& command : commands)
    {
        const auto text = serialize(ClientMessage{CommandEnvelope{7, command}});
        INFO(text);
        ErrorInfo error;
        const auto parsed = parseClientMessage(text, error);
        REQUIRE(parsed.has_value());
        const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
        REQUIRE(envelope != nullptr);
        CHECK(commandType(envelope->command) == commandType(command));
        CHECK(serialize(ClientMessage{*envelope}) == text);
    }
}

TEST_CASE("ws025b codec: notFound.blacklist keeps its stable name", "[protocol][codec][ws025b]")
{
    CHECK(toString(ErrorCode::NotFoundBlacklist) == "notFound.blacklist");
    CHECK(parseErrorCode("notFound.blacklist") == ErrorCode::NotFoundBlacklist);
}

// ---------------------------------------------------------------------------------------------------------------
// Editor de sesion
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("ws025b editor: snapshot.setColour stores #RRGGBB and zero clears it", "[protocol][ws025b]")
{
    Editor e;
    REQUIRE(e.run(SnapshotSetColour{SnapshotId{1}, 0xFFE5534Bu}).ok());
    CHECK(e.snapshot(1).color == "#E5534B");
    REQUIRE(e.run(SnapshotSetColour{SnapshotId{1}, 0x00112233u}).ok()); // el alfa se ignora
    CHECK(e.snapshot(1).color == "#112233");
    REQUIRE(e.run(SnapshotSetColour{SnapshotId{1}, 0u}).ok());
    CHECK(e.snapshot(1).color.empty());
    CHECK(editError(e.run(SnapshotSetColour{SnapshotId{9}, 0xFFE5534Bu})) == "notFound.snapshot");
}

TEST_CASE("ws025b editor: snapshot.setKeyTrigger stores, clears and rejects control characters", "[protocol][ws025b]")
{
    Editor e;
    REQUIRE(e.run(SnapshotSetKeyTrigger{SnapshotId{1}, "ctrl+1"}).ok());
    CHECK(e.snapshot(1).keyTrigger == "ctrl+1");
    REQUIRE(e.run(SnapshotSetKeyTrigger{SnapshotId{1}, ""}).ok());
    CHECK(e.snapshot(1).keyTrigger.empty());

    REQUIRE(e.run(SnapshotSetKeyTrigger{SnapshotId{1}, "F2"}).ok());
    CHECK(editError(e.run(SnapshotSetKeyTrigger{SnapshotId{1}, std::string("F1\n2")})) == "protocol.badMessage");
    CHECK(editError(e.run(SnapshotSetKeyTrigger{SnapshotId{1}, std::string(33, 'x')})) == "protocol.badMessage");
    CHECK(e.snapshot(1).keyTrigger == "F2"); // lo rechazado no toca nada
    CHECK(editError(e.run(SnapshotSetKeyTrigger{SnapshotId{9}, "F1"})) == "notFound.snapshot");
}

TEST_CASE("ws025b editor: plugin.copy clones reference, state, parameters and bypass", "[protocol][ws025b]")
{
    Editor e;
    REQUIRE(e.run(PluginBypass{PluginId{2}, true}).ok());
    REQUIRE(e.run(ParamSet{PluginId{2}, ParamId{1001}, 0.25f}).ok());
    const auto source = e.plugin(2); // copia: el vector de plugins crece

    const auto outcome = e.run(PluginCopy{PluginId{2}, ChannelId{2}, std::nullopt});
    REQUIRE(outcome.ok());
    const auto newId = json::parse(outcome.data).at("nodeId").get<std::string>();
    const auto parsedId = parsePluginId(newId);
    REQUIRE(parsedId.has_value());
    CHECK(parsedId->value != 2);

    const auto& copy = e.plugin(parsedId->value);
    CHECK(copy.ref.uid == source.ref.uid);
    CHECK(copy.label == source.label);
    CHECK(copy.bypass);
    REQUIRE(copy.state.has_value());
    CHECK(copy.state->data == source.state->data);
    REQUIRE(copy.params.size() == source.params.size());
    CHECK(copy.params[0].value == 0.25f);
    CHECK(e.channel(2).chain == std::vector<PluginId>{*parsedId});
    CHECK(e.channel(1).chain.size() == 2); // el original sigue donde estaba
    CHECK(e.session.nextId.pl == parsedId->value + 1);
}

TEST_CASE("ws025b editor: plugin.copy honours slot, limits and unknown ids", "[protocol][ws025b]")
{
    Editor e;
    const auto at0 = e.run(PluginCopy{PluginId{1}, ChannelId{1}, 0});
    REQUIRE(at0.ok());
    const auto first = *parsePluginId(json::parse(at0.data).at("nodeId").get<std::string>());
    CHECK(e.channel(1).chain.front() == first);
    CHECK(e.channel(1).chain.size() == 3);

    CHECK(editError(e.run(PluginCopy{PluginId{1}, ChannelId{1}, 9})) == "protocol.badMessage");
    CHECK(editError(e.run(PluginCopy{PluginId{1}, ChannelId{1}, -1})) == "protocol.badMessage");
    CHECK(editError(e.run(PluginCopy{PluginId{99}, ChannelId{1}, 0})) == "notFound.node");
    CHECK(editError(e.run(PluginCopy{PluginId{1}, ChannelId{99}, 0})) == "notFound.channel");
    CHECK(e.session.plugins.size() == 3);

    Editor limited(EditionLimits{EditionLimits::kUnlimited, 2, EditionLimits::kUnlimited});
    CHECK(editError(limited.run(PluginCopy{PluginId{1}, ChannelId{2}, 0})) == "limit.pluginInstances");
    CHECK(limited.session.plugins.size() == 2);
}

TEST_CASE("ws025b editor: plugin.load and plugin.copy turn a free chain back to linear, a branched graph stays a graph "
          "and the new plugin is connected",
          "[protocol][ws025b]")
{
    Editor e;
    // ch1 = in -> pl1 -> pl2 en forma libre: sigue siendo una cadena (classifyChannel = Linear).
    const Endpoint kIn{EndpointKind::In, 0};
    const Endpoint kPl2{EndpointKind::Plugin, 2};
    // Anadir y quitar un nodo propio pasa el canal a forma libre sin cambiar la cadena.
    const auto node = e.run(RoutingAddNode{ChannelId{1}, HostNodeKind::Sum});
    REQUIRE(node.ok());
    REQUIRE(
        e.run(RoutingRemoveNode{ChannelId{1}, *parseHostNodeId(json::parse(node.data).at("nodeId").get<std::string>())})
            .ok());
    REQUIRE_FALSE(e.channel(1).routing.empty());
    REQUIRE(classifyChannel(toStripDescription(e.channel(1), e.session)) == ChannelShape::Linear);

    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = "0F1E2D3C4B5A69788796A5B4C3D2E1F0";
    ref.name = "Nuevo";
    REQUIRE(e.run(PluginLoad{ChannelId{1}, 1, ref}).ok());
    CHECK(e.channel(1).routing.empty()); // otra vez lineal: el plugin nuevo esta conectado por la cadena
    CHECK(e.channel(1).chain.size() == 3);
    CHECK(e.channel(1).chain[0] == PluginId{1});
    CHECK(e.channel(1).chain[2] == PluginId{2});

    // Un grafo de verdad (rama en paralelo) sigue siendo un grafo: la linea del canal no se vuelve a aplanar. WS-202:
    // el plugin nuevo ya no queda suelto (antes de este cambio el routing no se tocaba y el plugin quedaba sin
    // conectar); entra antes del fader, es decir, lo que llegaba al pre pasa ahora por el.
    REQUIRE(e.run(RoutingConnect{ChannelId{1}, kIn, kPl2, InputPort::Main}).ok());
    REQUIRE(classifyChannel(toStripDescription(e.channel(1), e.session)) == ChannelShape::Parallel);
    const auto routingBefore = e.channel(1).routing;
    REQUIRE(e.run(PluginCopy{PluginId{1}, ChannelId{1}, std::nullopt}).ok());
    CHECK(e.channel(1).routing != routingBefore);
    const ConnectionModel intoCopy{
        kPl2, {EndpointKind::Plugin, 4}, InputPort::Main}; // pl3 fue el plugin.load, pl4 la copia
    CHECK(std::find(e.channel(1).routing.begin(), e.channel(1).routing.end(), intoCopy) != e.channel(1).routing.end());
    CHECK(classifyChannel(toStripDescription(e.channel(1), e.session)) == ChannelShape::Parallel);
    CHECK(e.channel(1).chain.size() == 4);
}

TEST_CASE("ws025b editor: snapshots capture send levels and recall restores them", "[protocol][ws025b]")
{
    Editor e;
    SendAdd add;
    add.channelId = ChannelId{1};
    add.toBus = ChannelId{5};
    const auto added = e.run(add);
    REQUIRE(added.ok());
    const auto node = *parseHostNodeId(json::parse(added.data).at("nodeId").get<std::string>());

    SendSet set;
    set.channelId = ChannelId{1};
    set.nodeId = node;
    set.gainDb = -9.0f;
    REQUIRE(e.run(set).ok());
    const auto saved = e.run(SnapshotSave{"Con envio"});
    REQUIRE(saved.ok());
    const auto snapshotId = *parseSnapshotId(json::parse(saved.data).at("snapshotId").get<std::string>());
    REQUIRE(e.snapshot(snapshotId.value).sends.size() == 1);
    CHECK(e.snapshot(snapshotId.value).sends[0].gainDb == -9.0f);

    set.gainDb = -20.0f;
    set.mute = true;
    REQUIRE(e.run(set).ok());
    REQUIRE(e.run(SnapshotRecall{snapshotId}).ok());
    CHECK(e.channel(1).sends[0].gainDb == -9.0f);
    CHECK_FALSE(e.channel(1).sends[0].mute);

    // Actualizar vuelve a capturar y quitar el envio lo borra de los snapshots.
    set.gainDb = -3.0f;
    REQUIRE(e.run(set).ok());
    REQUIRE(e.run(SnapshotUpdate{snapshotId}).ok());
    CHECK(e.snapshot(snapshotId.value).sends[0].gainDb == -3.0f);
    REQUIRE(e.run(SendRemove{ChannelId{1}, node}).ok());
    CHECK(e.snapshot(snapshotId.value).sends.empty());
}

TEST_CASE("ws025b show mode: plugin.copy is locked, the other new commands are not", "[protocol][ws025b]")
{
    CHECK(isLockedByShowMode(PluginCopy{PluginId{1}, ChannelId{1}, 0}));
    CHECK_FALSE(isLockedByShowMode(ChannelSolo{ChannelId{1}, true}));
    CHECK_FALSE(isLockedByShowMode(AudioResetXruns{}));
    CHECK_FALSE(isLockedByShowMode(SnapshotSetColour{SnapshotId{1}, 0xFFE5534Bu}));
    CHECK(isLockedByShowMode(SnapshotSetKeyTrigger{SnapshotId{1}, "F1"})); // WS-127: antes seguía operativa
}

// ---------------------------------------------------------------------------------------------------------------
// Motor real
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("ws025b engine: channel.solo is published as state and a delta, and is not part of the session",
          "[protocol][engine][ws025b]")
{
    TestEngine e(routingSession());
    CHECK(json::parse(e.client.lastStateFull()->state).at("channels").at("ch2").at("solo") == false);

    std::vector<ServerMessage> seen;
    const auto on = e.call(ChannelSolo{ChannelId{2}, true}, &seen);
    REQUIRE(on.ok);
    const Delta* soloDelta = nullptr;
    for (const auto& message : seen)
        if (const auto* delta = std::get_if<Delta>(&message))
            if (findOp(*delta, "/channels/ch2/solo"))
                soloDelta = delta;
    REQUIRE(soloDelta != nullptr);
    CHECK(json::parse(findOp(*soloDelta, "/channels/ch2/solo")->value) == true);
    CHECK(soloDelta->cause->requestId == on.requestId);

    auto state = e.state();
    CHECK(state.at("channels").at("ch2").at("solo") == true);
    CHECK(state.at("channels").at("ch1").at("solo") == false);
    CHECK(state.at("session").at("dirty") == false); // el solo es estado de ejecucion

    // Varios a la vez, idempotente, y quitar uno deja el otro.
    REQUIRE(e.call(ChannelSolo{ChannelId{1}, true}).ok);
    REQUIRE(e.call(ChannelSolo{ChannelId{1}, true}).ok);
    REQUIRE(e.call(ChannelSolo{ChannelId{2}, false}).ok);
    state = e.state();
    CHECK(state.at("channels").at("ch1").at("solo") == true);
    CHECK(state.at("channels").at("ch2").at("solo") == false);

    CHECK(errorCodeOf(e.call(ChannelSolo{ChannelId{99}, true})) == "notFound.channel");
}

TEST_CASE("ws025b engine: solo works in SHOW mode and a removed channel leaves the solo list",
          "[protocol][engine][ws025b]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(ChannelSolo{ChannelId{3}, true}).ok);
    REQUIRE(e.call(ShowSet{true}).ok);
    CHECK(e.call(ChannelSolo{ChannelId{2}, true}).ok);               // continuo: permitido en SHOW
    CHECK(e.call(SnapshotSetColour{SnapshotId{1}, 0xFFE5534Bu}).ok); // idem
    CHECK(errorCodeOf(e.call(SnapshotSetKeyTrigger{SnapshotId{1}, "F3"})) == "show.locked"); // WS-127
    CHECK(e.call(AudioResetXruns{}).ok);                                                     // idem
    CHECK(errorCodeOf(e.call(PluginCopy{PluginId{1}, ChannelId{2}, 0})) == "show.locked");
    REQUIRE(e.call(ShowSet{false}).ok);

    REQUIRE(e.call(ChannelRemove{ChannelId{3}}).ok);
    const auto state = e.state();
    CHECK_FALSE(state.at("channels").contains("ch3"));
    // Si se vuelve a crear un canal no hereda el solo del borrado (los ids no se reutilizan, pero la lista se poda).
    REQUIRE(e.call(ChannelAdd{"Nuevo", {}, {}}).ok);
    // WS-256: el documento va en una variable. `for (... : e.state().at("channels").items())` recorría el json temporal
    // ya destruido (C++20 sólo alarga la vida del proxy de items(), no la del json): el cuerpo no se ejecutaba nunca y,
    // si otro hilo reutilizaba esa memoria antes de begin(), el test caía con SIGSEGV.
    const auto after = e.state();
    REQUIRE(after.at("channels").size() == 5); // ch1, ch2, ch4, el bus ch5 y el nuevo
    for (const auto& item : after.at("channels").items())
        if (item.key() != "ch2")
            CHECK(item.value().at("solo") == false);
}

TEST_CASE("ws025b engine: audio.resetXruns answers ok without an audio engine and says so",
          "[protocol][engine][ws025b]")
{
    TestEngine e(routingSession());
    const auto result = e.call(AudioResetXruns{});
    REQUIRE(result.ok);
    CHECK(json::parse(result.data).at("applied") == false);
}

TEST_CASE("ws025b engine: state.full carries the values of every snapshot", "[protocol][engine][ws025b]")
{
    TestEngine e(routingSession());
    const auto initial = json::parse(e.client.lastStateFull()->state);
    const auto& sn1 = initial.at("snapshots").at("sn1");
    CHECK(sn1.at("channels").at("ch1").at("gainDb") == 1.5);
    CHECK(sn1.at("channels").at("ch4").at("mute") == true);
    CHECK(sn1.at("plugins").at("pl2").at("bypass") == true);
    CHECK(sn1.at("plugins").at("pl2").at("params").at("1001") == 0.62);
    CHECK(sn1.at("sends").is_object());
    CHECK(sn1.at("sends").empty());

    // Un envio, un cambio de nivel y un snapshot nuevo: el estado lo refleja y la diferencia es visible.
    SendAdd add;
    add.channelId = ChannelId{1};
    add.toBus = ChannelId{5};
    REQUIRE(e.call(add).ok);
    SendSet set;
    set.channelId = ChannelId{1};
    set.nodeId = makeNodeId(NodeSpace::Host, 1);
    set.gainDb = -12.0f;
    REQUIRE(e.call(set).ok);
    REQUIRE(
        e.call(ChannelSet{ChannelId{2}, -6.0f, std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt})
            .ok);
    const auto saved = e.call(SnapshotSave{"Nuevo"});
    REQUIRE(saved.ok);
    const auto id = json::parse(saved.data).at("snapshotId").get<std::string>();

    const auto state = e.state();
    const auto& fresh = state.at("snapshots").at(id);
    CHECK(fresh.at("channels").at("ch2").at("gainDb") == -6.0);
    CHECK(fresh.at("sends").at("nd1").at("gainDb") == -12.0);
    CHECK(fresh.at("sends").at("nd1").at("mute") == false);
    CHECK(fresh.at("plugins").at("pl1").at("params").size() == 2);
    CHECK(state.at("snapshots").at("sn1").at("channels").at("ch2").at("gainDb") == 0.0); // el viejo no cambia
}

TEST_CASE("ws025b engine: plugins publish sidechainChannels and parameters always carry their metadata",
          "[protocol][engine][ws025b]")
{
    TestEngine e(sessionWithSidechain());
    const auto state = json::parse(e.client.lastStateFull()->state);
    CHECK(state.at("plugins").at("pl1").at("sidechainChannels") == 0);
    CHECK(state.at("plugins").at("pl2").at("sidechainChannels") == 2);

    for (const auto& plugin : state.at("plugins"))
        for (const auto& param : plugin.at("params"))
        {
            CHECK(param.at("unit").is_string());
            CHECK(param.at("default").is_number());
            CHECK(param.at("steps").is_number_integer());
            REQUIRE(param.at("flags").is_array());
            CHECK(param.at("flags") == json::array({"automatable"}));
        }

    // El motor sin informacion publica null, no un 0 que significaria "sin bus".
    TestEngine unknown(routingSession());
    CHECK(json::parse(unknown.client.lastStateFull()->state).at("plugins").at("pl1").at("sidechainChannels").is_null());
}

TEST_CASE("ws025b engine: plugin.copy shows up in the state with the same parameter values",
          "[protocol][engine][ws025b]")
{
    TestEngine e(routingSession());
    const auto copied = e.call(PluginCopy{PluginId{2}, ChannelId{2}, 0});
    REQUIRE(copied.ok);
    const auto id = json::parse(copied.data).at("nodeId").get<std::string>();
    const auto state = e.state();
    CHECK(state.at("channels").at("ch2").at("chain") == json::array({id}));
    CHECK(state.at("plugins").at(id).at("bypass") == state.at("plugins").at("pl2").at("bypass"));
    CHECK(state.at("plugins").at(id).at("params") == state.at("plugins").at("pl2").at("params"));
    CHECK(state.at("limits").at("pluginInstances").at("used") == 3);
    CHECK(state.at("session").at("dirty") == true);
}

TEST_CASE("ws025b engine: a legacy blacklist with capitalised reasons is published as crashed and timedOut",
          "[protocol][engine][ws025b]")
{
    TestEngine e(routingSession(), {},
                 [](const std::filesystem::path& dataDir)
                 {
                     std::filesystem::create_directories(dataDir / "plugins");
                     std::ofstream out(dataDir / "plugins" / "blacklist.json", std::ios::binary);
                     out << R"({"version":1,"entries":[)"
                         << R"({"path":"C:/Plugins/malo.vst3","reason":"Crashed","when":"2026-10-28T10:00:00Z"},)"
                         << R"({"path":"C:/Plugins/lento.vst3","reason":"TimedOut","when":"2026-10-28T10:05:00Z"}]})";
                 });
    const auto files = json::parse(e.call(ScannerBlacklist{}).data).at("files");
    REQUIRE(files.size() == 2);
    std::set<std::string> reasons;
    for (const auto& file : files)
        reasons.insert(file.at("reason").get<std::string>());
    CHECK(reasons == std::set<std::string>{"crashed", "timedOut"});
}

TEST_CASE("ws025b engine: scanner.unblacklist of an unlisted file is an explicit error", "[protocol][engine][ws025b]")
{
    TestEngine e(routingSession());
    const auto result = e.call(ScannerUnblacklist{"C:/Plugins/nunca-estuvo.vst3"});
    CHECK_FALSE(result.ok);
    CHECK(errorCodeOf(result) == "notFound.blacklist");
}

TEST_CASE("ws025b engine: loading a session over the edition limits sends a license notice",
          "[protocol][engine][ws025b]")
{
    TestEngine e(routingSession(), [](EngineOptions& options) { options.limits = EditionLimits{2, 1, 1}; });
    const auto file = e.dataDir.path / "otra.wstage";
    REQUIRE(saveSessionFile(file, routingSession(), false).ok);

    std::vector<ServerMessage> seen;
    REQUIRE(e.call(SessionLoad{file.generic_string()}, &seen).ok);
    const Notice* license = nullptr;
    for (const auto& message : seen)
        if (const auto* notice = std::get_if<Notice>(&message); notice && notice->code == "license.overLimit")
            license = notice;
    REQUIRE(license != nullptr);
    CHECK(license->level == NoticeLevel::Warning);
    CHECK(license->message.find("BacklineDSP Test") != std::string::npos);

    // Una sesion que cabe no avisa.
    TestEngine roomy(routingSession());
    seen.clear();
    REQUIRE(roomy.call(SessionLoad{file.generic_string()}, &seen).ok);
    for (const auto& message : seen)
        if (const auto* notice = std::get_if<Notice>(&message))
            CHECK(notice->code != "license.overLimit");
}
