// Tests de WS-161: protocolo de routing, fase 1 (reverb compartida sin tocar el modelo de sesion). `send.add` con nivel
// y mute iniciales, `send.set` con destino nuevo y `channel.addBus` con plugin y envio en una orden atomica: codec,
// editor de sesion, politica de SHOW y un motor real. ASCII en los nombres (ctest/Windows).

#include "Ws025Support.h"
#include "engine/SessionEditor.h"
#include "engine/ShowMode.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <limits>

using namespace backlinedsp;
using namespace backlinedsp::testing;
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

    SessionModel session = routingSession();
    EditionLimits limits;
    SessionEditor editor;
};

ErrorCode codeOf(const EditOutcome& outcome)
{
    REQUIRE(outcome.error.has_value());
    return outcome.error->code;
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

SendSet retarget(std::uint32_t channel, std::uint32_t node, std::uint32_t bus, std::uint32_t key = 0)
{
    SendSet c;
    c.channelId = ChannelId{channel};
    c.nodeId = makeNodeId(NodeSpace::Host, node);
    c.toBus = ChannelId{bus};
    c.toSidechain = PluginId{key};
    return c;
}

PluginRef reverbRef()
{
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = "0F1E2D3C4B5A69788796A5B4C3D2E1F0";
    ref.name = "Reverb plate";
    return ref;
}

ChannelAddBus busWithReverb(std::uint32_t from)
{
    ChannelAddBus c;
    c.name = "Reverb";
    c.width = 2;
    c.out = {1, 2};
    c.plugin = reverbRef();
    BusSendFrom send;
    send.channelId = ChannelId{from};
    send.gainDb = -60.0f;
    c.sendFrom = send;
    return c;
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

/// Serializa y vuelve a leer: el texto tiene que ser identico (ida y vuelta) y el comando el mismo.
template <typename T> T roundTrip(const T& command)
{
    const auto text = serialize(ClientMessage{CommandEnvelope{1, command}});
    ErrorInfo error;
    const auto parsed = parseClientMessage(text, error);
    INFO(text);
    REQUIRE(parsed.has_value());
    CHECK(serialize(*parsed) == text);
    const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
    REQUIRE(envelope != nullptr);
    const auto* back = std::get_if<T>(&envelope->command);
    REQUIRE(back != nullptr);
    return *back;
}
} // namespace

// --- codec ---

TEST_CASE("codec: send add with initial gain round trip", "[ws161][codec][routing]")
{
    const auto parsed = parseAs<SendAdd>(
        R"({"type":"send.add","id":1,"data":{"channelId":"ch1","to":{"bus":"ch5"},"pre":false,"gainDb":-60.0,"mute":true}})");
    CHECK(parsed.toBus == ChannelId{5});
    REQUIRE(parsed.gainDb.has_value());
    CHECK(*parsed.gainDb == -60.0f);
    REQUIRE(parsed.mute.has_value());
    CHECK(*parsed.mute);

    // Sin los campos nuevos el mensaje de siempre sigue valiendo y no los inventa al escribirlo.
    const auto legacy =
        parseAs<SendAdd>(R"({"type":"send.add","id":2,"data":{"channelId":"ch1","to":{"bus":"ch5"},"pre":true}})");
    CHECK_FALSE(legacy.gainDb.has_value());
    CHECK_FALSE(legacy.mute.has_value());
    const auto text = serialize(ClientMessage{CommandEnvelope{2, legacy}});
    CHECK(text.find("gainDb") == std::string::npos);
    CHECK(text.find("mute") == std::string::npos);

    const auto back = roundTrip(parsed);
    CHECK(back.gainDb == parsed.gainDb);
    CHECK(back.mute == parsed.mute);

    CHECK(parseFails(R"({"type":"send.add","id":3,"data":{"channelId":"ch1","to":{"bus":"ch5"},"gainDb":"alto"}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"send.add","id":4,"data":{"channelId":"ch1","to":{"bus":"ch5"},"mute":1}})") ==
          ErrorCode::ProtocolBadMessage);
}

TEST_CASE("codec: send set with target round trip", "[ws161][codec][routing]")
{
    const auto toBus =
        parseAs<SendSet>(R"({"type":"send.set","id":1,"data":{"channelId":"ch1","nodeId":"nd7","to":{"bus":"ch6"}}})");
    CHECK(toBus.toBus == ChannelId{6});
    CHECK_FALSE(toBus.toSidechain.isValid());
    CHECK(toBus.hasTarget());
    CHECK_FALSE(toBus.gainDb.has_value());
    CHECK(roundTrip(toBus).toBus == ChannelId{6});

    const auto toKey = parseAs<SendSet>(
        R"({"type":"send.set","id":2,"data":{"channelId":"ch1","nodeId":"nd7","to":{"sidechain":"pl2"},"gainDb":-9}})");
    CHECK(toKey.toSidechain == PluginId{2});
    CHECK_FALSE(toKey.toBus.isValid());
    CHECK(roundTrip(toKey).toSidechain == PluginId{2});

    // El mensaje de siempre no trae destino.
    const auto level =
        parseAs<SendSet>(R"({"type":"send.set","id":3,"data":{"channelId":"ch1","nodeId":"nd7","gainDb":-6}})");
    CHECK_FALSE(level.hasTarget());
    CHECK(serialize(ClientMessage{CommandEnvelope{3, level}}).find("\"to\"") == std::string::npos);

    CHECK(
        parseFails(
            R"({"type":"send.set","id":4,"data":{"channelId":"ch1","nodeId":"nd7","to":{"bus":"ch5","sidechain":"pl1"}}})") ==
        ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"send.set","id":5,"data":{"channelId":"ch1","nodeId":"nd7","to":{}}})") ==
          ErrorCode::ProtocolBadMessage);
}

TEST_CASE("codec: add bus with plugin and send round trip", "[ws161][codec][routing]")
{
    const auto parsed =
        parseAs<ChannelAddBus>(R"({"type":"channel.addBus","id":1,"data":{"name":"Reverb","width":2,"out":[1,2],)"
                               R"("plugin":{"format":"VST3","uid":"0F1E2D3C4B5A69788796A5B4C3D2E1F0"},)"
                               R"("sendFrom":{"channelId":"ch1","pre":false,"gainDb":-60.0}}})");
    CHECK(parsed.name == "Reverb");
    CHECK(parsed.out == std::vector<int>{1, 2});
    REQUIRE(parsed.plugin.has_value());
    CHECK(parsed.plugin->uid == "0F1E2D3C4B5A69788796A5B4C3D2E1F0");
    REQUIRE(parsed.sendFrom.has_value());
    CHECK(parsed.sendFrom->channelId == ChannelId{1});
    CHECK_FALSE(parsed.sendFrom->pre);
    REQUIRE(parsed.sendFrom->gainDb.has_value());
    CHECK(*parsed.sendFrom->gainDb == -60.0f);
    CHECK_FALSE(parsed.sendFrom->mute.has_value());

    const auto back = roundTrip(parsed);
    CHECK(back.plugin->uid == parsed.plugin->uid);
    CHECK(back.sendFrom->gainDb == parsed.sendFrom->gainDb);

    // Sin plugin ni envio: la orden de siempre.
    const auto plain = parseAs<ChannelAddBus>(R"({"type":"channel.addBus","id":2,"data":{"name":"FX","width":1}})");
    CHECK_FALSE(plain.plugin.has_value());
    CHECK_FALSE(plain.sendFrom.has_value());
    const auto text = serialize(ClientMessage{CommandEnvelope{2, plain}});
    CHECK(text.find("plugin") == std::string::npos);
    CHECK(text.find("sendFrom") == std::string::npos);

    CHECK(parseFails(R"({"type":"channel.addBus","id":3,"data":{"name":"R","plugin":{"format":"XXX","uid":"a"}}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"channel.addBus","id":4,"data":{"name":"R","sendFrom":{"pre":true}}})") ==
          ErrorCode::ProtocolBadMessage);
}

// --- editor de sesion ---

TEST_CASE("routing: send add with initial gain and mute is born with them", "[ws161][routing]")
{
    Fixture f;
    auto command = sendTo(1, 5);
    command.gainDb = -60.0f;
    command.mute = true;
    REQUIRE(f.run(command).ok());
    REQUIRE(f.channel(1).sends.size() == 1);
    CHECK(f.channel(1).sends[0].gainDb == -60.0f);
    CHECK(f.channel(1).sends[0].mute);

    // Sin nivel inicial nace a 0 dB y abierto, como siempre.
    REQUIRE(f.run(sendTo(2, 5)).ok());
    CHECK(f.channel(2).sends[0].gainDb == 0.0f);
    CHECK_FALSE(f.channel(2).sends[0].mute);

    // Un nivel que no es finito no crea nada ni gasta ids.
    const auto nextNode = f.session.nextId.nd;
    command.gainDb = std::numeric_limits<float>::quiet_NaN();
    CHECK(codeOf(f.run(command)) == ErrorCode::ProtocolBadMessage);
    command.gainDb = std::numeric_limits<float>::infinity();
    CHECK(codeOf(f.run(command)) == ErrorCode::ProtocolBadMessage);
    CHECK(f.channel(1).sends.size() == 1);
    CHECK(f.session.nextId.nd == nextNode);
}

TEST_CASE("routing: send set target keeps id gain and cue values", "[ws161][routing]")
{
    Fixture f;
    REQUIRE(f.run(ChannelAddBus{"Delay", 2, {}}).ok()); // ch6
    auto add = sendTo(1, 5, 0, true);
    add.gainDb = -12.0f;
    add.mute = true;
    REQUIRE(f.run(add).ok()); // nd1
    const auto id = makeNodeId(NodeSpace::Host, 1);
    f.session.snapshots[0].sends.push_back({id, -15.0f, false});
    const auto nextNode = f.session.nextId.nd;

    const auto moved = f.run(retarget(1, 1, 6));
    REQUIRE(moved.ok());
    REQUIRE(f.channel(1).sends.size() == 1);
    const auto& send = f.channel(1).sends[0];
    CHECK(send.id == id);
    CHECK(send.toBus == ChannelId{6});
    CHECK_FALSE(send.toSidechain.isValid());
    CHECK(send.gainDb == -12.0f);
    CHECK(send.mute);
    CHECK(send.pre);
    // Los valores del envio en el cue siguen colgando del mismo nodo, y el envio sigue existiendo con ese id.
    REQUIRE(f.session.snapshots[0].sends.size() >= 1);
    CHECK(f.session.snapshots[0].sends.back().node == id);
    CHECK(f.session.snapshots[0].sends.back().gainDb == -15.0f);
    CHECK(f.session.nextId.nd == nextNode); // cambiar el destino no gasta ids

    // Mismo destino: sin efecto.
    REQUIRE(f.run(retarget(1, 1, 6)).ok());
    CHECK(f.channel(1).sends[0].toBus == ChannelId{6});

    // Un envio de otro canal pasa a la key de pl1 (que vive en ch1) y cambia de nivel en la misma orden.
    REQUIRE(f.run(sendTo(2, 5)).ok()); // nd2
    auto toKey = retarget(2, 2, 0, 1);
    toKey.gainDb = -20.0f;
    REQUIRE(f.run(toKey).ok());
    const auto& other = f.channel(2).sends[0];
    CHECK(other.id == makeNodeId(NodeSpace::Host, 2));
    CHECK_FALSE(other.toBus.isValid());
    CHECK(other.toSidechain == PluginId{1});
    CHECK(other.gainDb == -20.0f);
}

TEST_CASE("routing: send set target rejects cycle and non bus", "[ws161][routing]")
{
    Fixture f;
    REQUIRE(f.run(ChannelAddBus{"B", 2, {}}).ok()); // ch6
    REQUIRE(f.run(ChannelAddBus{"C", 2, {}}).ok()); // ch7
    REQUIRE(f.run(sendTo(5, 6)).ok());              // nd1: A -> B
    REQUIRE(f.run(sendTo(6, 7)).ok());              // nd2: B -> C
    REQUIRE(f.run(sendTo(1, 5)).ok());              // nd3: ch1 -> A
    REQUIRE(f.run(sendTo(2, 5)).ok());              // nd4: ch2 -> A
    const auto before5 = f.channel(5);
    const auto before6 = f.channel(6);
    const auto before1 = f.channel(1);
    const auto before2 = f.channel(2);
    const auto nextNode = f.session.nextId.nd;

    CHECK(codeOf(f.run(retarget(6, 2, 5))) == ErrorCode::RoutingCycle);       // B -> A cierra A -> B -> A
    CHECK(codeOf(f.run(retarget(5, 1, 5))) == ErrorCode::RoutingCycle);       // A -> A
    CHECK(codeOf(f.run(retarget(1, 3, 3))) == ErrorCode::RoutingBadEndpoint); // ch3 no es un bus
    CHECK(codeOf(f.run(retarget(1, 3, 99))) == ErrorCode::NotFoundChannel);
    CHECK(codeOf(f.run(retarget(1, 3, 0, 99))) == ErrorCode::NotFoundNode); // key de un plugin que no existe
    CHECK(codeOf(f.run(retarget(1, 9, 6))) == ErrorCode::NotFoundNode);     // el envio no existe
    CHECK(codeOf(f.run(retarget(99, 3, 6))) == ErrorCode::NotFoundChannel); // el canal no existe

    auto both = retarget(1, 3, 6, 1);
    CHECK(codeOf(f.run(both)) == ErrorCode::ProtocolBadMessage); // dos destinos

    f.session.plugins[1].sidechainChannels = 0; // pl2 se preparo sin bus de sidechain
    CHECK(codeOf(f.run(retarget(2, 4, 0, 2))) == ErrorCode::RoutingNoSidechain);

    // La key de un plugin del propio canal con el envio antes del fader cierra un bucle.
    f.session.plugins[1].sidechainChannels = 2;
    auto loop = retarget(1, 3, 0, 2);
    loop.pre = true;
    CHECK(codeOf(f.run(loop)) == ErrorCode::RoutingCycle);

    // Todo o nada: un cambio de destino rechazado no aplica el nivel que viajaba con el.
    auto mixed = retarget(6, 2, 5);
    mixed.gainDb = -3.0f;
    CHECK(codeOf(f.run(mixed)) == ErrorCode::RoutingCycle);

    CHECK(f.channel(5) == before5);
    CHECK(f.channel(6) == before6);
    CHECK(f.channel(1) == before1);
    CHECK(f.channel(2) == before2);
    CHECK(f.session.nextId.nd == nextNode);
}

TEST_CASE("routing: send set target rejects a cycle of three buses", "[ws161][routing]")
{
    Fixture f;
    REQUIRE(f.run(ChannelAddBus{"B", 2, {}}).ok()); // ch6
    REQUIRE(f.run(ChannelAddBus{"C", 2, {}}).ok()); // ch7
    REQUIRE(f.run(ChannelAddBus{"D", 2, {}}).ok()); // ch8
    REQUIRE(f.run(sendTo(5, 6)).ok());              // nd1: A -> B
    REQUIRE(f.run(sendTo(6, 7)).ok());              // nd2: B -> C
    REQUIRE(f.run(sendTo(7, 8)).ok());              // nd3: C -> D
    const auto before = f.channel(7);
    CHECK(codeOf(f.run(retarget(7, 3, 5))) == ErrorCode::RoutingCycle); // C -> A cierra A -> B -> C -> A
    CHECK(f.channel(7) == before);
    REQUIRE(f.run(retarget(7, 3, 8)).ok()); // su destino actual (sin bucle) sigue siendo valido
}

TEST_CASE("routing: send set target reports missing key plugin, edition limit and all or nothing", "[ws161][routing]")
{
    SECTION("a key plugin that is in no chain is notFound.endpoint")
    {
        Fixture f;
        REQUIRE(f.run(sendTo(2, 5)).ok()); // nd1
        PluginModel orphan;
        orphan.id = PluginId{9};
        f.session.plugins.push_back(orphan); // existe en el modelo pero no esta en ninguna cadena
        const auto before = f.channel(2);
        CHECK(codeOf(f.run(retarget(2, 1, 0, 9))) == ErrorCode::NotFoundEndpoint);
        CHECK(f.channel(2) == before);
    }
    SECTION("a channel outside the edition is limit.channels")
    {
        Fixture f(kReferenceLimits); // el bus ch5 es el quinto canal: fuera de Free
        f.channel(5).sends.push_back({makeNodeId(NodeSpace::Host, 1), ChannelId{5}, PluginId{}, false, 0.0f, false});
        f.session.nextId.nd = 2;
        const auto before = f.channel(5);
        CHECK(codeOf(f.run(retarget(5, 1, 5))) == ErrorCode::LimitChannels);
        CHECK(f.channel(5) == before);
    }
    SECTION("a non finite gain together with a new target changes nothing")
    {
        Fixture f;
        REQUIRE(f.run(ChannelAddBus{"B", 2, {}}).ok()); // ch6
        REQUIRE(f.run(sendTo(1, 5)).ok());              // nd1
        const auto before = f.channel(1);
        auto command = retarget(1, 1, 6);
        command.gainDb = std::numeric_limits<float>::quiet_NaN();
        CHECK(codeOf(f.run(command)) == ErrorCode::ProtocolBadMessage);
        CHECK(f.channel(1) == before);
        command.gainDb = -6.0f;
        REQUIRE(f.run(command).ok());
        CHECK(f.channel(1).sends[0].toBus == ChannelId{6});
        CHECK(f.channel(1).sends[0].gainDb == -6.0f);
    }
}

TEST_CASE("routing: add bus with plugin and send creates all of it and answers the ids", "[ws161][routing]")
{
    Fixture f;
    const auto plugins = f.session.plugins.size();
    const auto result = f.run(busWithReverb(1));
    REQUIRE(result.ok());
    const auto data = json::parse(result.data);
    CHECK(data.at("channelId") == "ch6");
    CHECK(data.at("pluginId") == "pl3");
    CHECK(data.at("nodeId") == "nd1");

    const auto& bus = f.channel(6);
    CHECK(bus.kind == ChannelKind::Bus);
    CHECK(bus.name == "Reverb");
    CHECK(bus.out == std::vector<int>{1, 2});
    REQUIRE(bus.chain.size() == 1);
    CHECK(bus.chain[0] == PluginId{3});
    CHECK(f.session.plugins.size() == plugins + 1);
    CHECK(f.session.plugins.back().ref.uid == "0F1E2D3C4B5A69788796A5B4C3D2E1F0");
    REQUIRE(f.channel(1).sends.size() == 1);
    CHECK(f.channel(1).sends[0].toBus == ChannelId{6});
    CHECK(f.channel(1).sends[0].gainDb == -60.0f);
    CHECK_FALSE(f.channel(1).sends[0].mute);

    // Sólo el bus, sólo con plugin, sólo con envio: responden sólo lo que se pidio.
    auto onlyPlugin = busWithReverb(1);
    onlyPlugin.sendFrom.reset();
    const auto p = json::parse(f.run(onlyPlugin).data);
    CHECK(p.contains("pluginId"));
    CHECK_FALSE(p.contains("nodeId"));
    auto onlySend = busWithReverb(2);
    onlySend.plugin.reset();
    const auto s = json::parse(f.run(onlySend).data);
    CHECK_FALSE(s.contains("pluginId"));
    CHECK(s.at("nodeId") == "nd2");
}

TEST_CASE("routing: add bus with plugin is all or nothing", "[ws161][routing]")
{
    const auto expectNothing = [](Fixture& f, const SessionModel& before)
    {
        CHECK(f.session.channels == before.channels);
        CHECK(f.session.plugins.size() == before.plugins.size());
        CHECK(f.session.nextId.ch == before.nextId.ch);
        CHECK(f.session.nextId.pl == before.nextId.pl);
        CHECK(f.session.nextId.nd == before.nextId.nd);
    };

    SECTION("el canal que envia no existe")
    {
        Fixture f;
        const auto before = f.session;
        CHECK(codeOf(f.run(busWithReverb(99))) == ErrorCode::NotFoundChannel);
        expectNothing(f, before);
    }
    SECTION("nivel inicial no finito")
    {
        Fixture f;
        const auto before = f.session;
        auto command = busWithReverb(1);
        command.sendFrom->gainDb = std::numeric_limits<float>::infinity();
        CHECK(codeOf(f.run(command)) == ErrorCode::ProtocolBadMessage);
        expectNothing(f, before);
    }
    SECTION("sin cupo de plugins")
    {
        Fixture f(EditionLimits{EditionLimits::kUnlimited, 2, EditionLimits::kUnlimited}); // el fixture ya tiene 2
        const auto before = f.session;
        CHECK(codeOf(f.run(busWithReverb(1))) == ErrorCode::LimitPluginInstances);
        expectNothing(f, before);
    }
    SECTION("sin cupo de canales")
    {
        Fixture f(kReferenceLimits); // 5 canales con el bus del fixture: Free no admite otro
        const auto before = f.session;
        CHECK(codeOf(f.run(busWithReverb(1))) == ErrorCode::LimitChannels);
        expectNothing(f, before);
    }
    SECTION("un fallo no gasta ids: la orden siguiente recibe los mismos")
    {
        Fixture f;
        CHECK(f.run(busWithReverb(99)).error.has_value());
        const auto ok = f.run(busWithReverb(1));
        REQUIRE(ok.ok());
        const auto data = json::parse(ok.data);
        CHECK(data.at("channelId") == "ch6");
        CHECK(data.at("pluginId") == "pl3");
        CHECK(data.at("nodeId") == "nd1");
    }
}

// --- SHOW ---

TEST_CASE("show: send set target is locked and gain is not", "[ws161][show]")
{
    SendSet level;
    level.gainDb = -6.0f;
    level.mute = true;
    CHECK_FALSE(isLockedByShowMode(level));

    SendSet target;
    target.toBus = ChannelId{6};
    CHECK(isLockedByShowMode(target));
    SendSet key;
    key.toSidechain = PluginId{2};
    CHECK(isLockedByShowMode(key));
    target.gainDb = -6.0f; // con nivel y destino a la vez, manda el destino
    CHECK(isLockedByShowMode(target));

    CHECK(isLockedByShowMode(busWithReverb(1)));
    CHECK(isLockedByShowMode(ChannelAddBus{"x", 2, {}}));
    SendAdd add;
    add.gainDb = -60.0f;
    CHECK(isLockedByShowMode(add));

    TestEngine e(routingSession());
    REQUIRE(e.call(sendTo(1, 5)).ok);                  // nd1
    REQUIRE(e.call(ChannelAddBus{"Delay", 2, {}}).ok); // ch6
    REQUIRE(e.call(ShowSet{true}).ok);
    const auto before = e.state().at("channels");
    CHECK(errorCodeOf(e.call(retarget(1, 1, 6))) == "show.locked");
    CHECK(errorCodeOf(e.call(busWithReverb(1))) == "show.locked");
    CHECK(e.state().at("channels") == before);

    SendSet only;
    only.channelId = ChannelId{1};
    only.nodeId = makeNodeId(NodeSpace::Host, 1);
    only.gainDb = -12.0f;
    only.mute = true;
    CHECK(e.call(only).ok);
    const auto state = e.state();
    CHECK(state.at("channels").at("ch1").at("sends")[0].at("gainDb") == -12.0);
    CHECK(state.at("channels").at("ch1").at("sends")[0].at("to") == "ch5");

    REQUIRE(e.call(ShowSet{false}).ok);
    CHECK(e.call(retarget(1, 1, 6)).ok);
    CHECK(e.state().at("channels").at("ch1").at("sends")[0].at("to") == "ch6");
}

// --- motor real ---

TEST_CASE("engine: reverb bus with plugin and send in one order, and the retarget keeps the level",
          "[ws161][engine][routing]")
{
    TestEngine e(routingSession());
    const auto before = e.state();
    const auto revisionBefore = e.client.lastStateFull()->revision;

    // Falla (el canal que envia no existe): ni sesion ni revision cambian.
    const auto failed = e.call(busWithReverb(99));
    CHECK_FALSE(failed.ok);
    CHECK(errorCodeOf(failed) == "notFound.channel");
    CHECK(failed.revision == revisionBefore);
    const auto afterFail = e.state();
    CHECK(e.client.lastStateFull()->revision == revisionBefore);
    CHECK(afterFail.at("channels") == before.at("channels"));
    CHECK(afterFail.at("plugins") == before.at("plugins"));
    CHECK(afterFail.at("session").at("dirty") == before.at("session").at("dirty"));

    // Bus + plugin + envio desde ch1 y desde ch2, y despues el segundo envio se cambia a otro bus.
    const auto created = e.call(busWithReverb(1));
    REQUIRE(created.ok);
    const auto data = json::parse(created.data);
    REQUIRE(data.contains("channelId"));
    REQUIRE(data.contains("pluginId"));
    REQUIRE(data.contains("nodeId"));
    const auto bus = data.at("channelId").get<std::string>();

    CHECK(bus == "ch6");
    CHECK(data.at("pluginId") == "pl3");
    CHECK(data.at("nodeId") == "nd1");

    auto second = sendTo(2, 6);
    second.gainDb = -15.0f;
    const auto sent = e.call(second);
    REQUIRE(sent.ok);
    CHECK(json::parse(sent.data).at("nodeId") == "nd2");

    const auto delay = e.call(ChannelAddBus{"Delay", 2, {}});
    REQUIRE(delay.ok);
    const std::string delayId = json::parse(delay.data).at("channelId").get<std::string>();
    CHECK(delayId == "ch7");

    REQUIRE(e.call(retarget(2, 2, 7)).ok);

    const auto state = e.state();
    const auto& reverb = state.at("channels").at(bus);
    CHECK(reverb.at("kind") == "bus");
    CHECK(reverb.at("name") == "Reverb");
    CHECK(reverb.at("chain").size() == 1);
    CHECK(state.at("channels").at("ch1").at("sends")[0].at("to") == bus);
    CHECK(state.at("channels").at("ch1").at("sends")[0].at("gainDb") == -60.0);
    const auto& moved = state.at("channels").at("ch2").at("sends")[0];
    CHECK(moved.at("to") == delayId);
    CHECK(moved.at("gainDb") == -15.0); // el nivel se conserva al cambiar el destino
    CHECK(state.at("channels").at("ch2").at("sends").size() == 1);
}
