// Tests de WS-165: protocolo de routing, fase 2 (ADR-0013 dec. 6 y 7; diseño de WS-156 §2.2 a §2.4). `channel.set
// {outBus, busRole}`, `send.add/set {from}`, `channel.addBus {busRole, outFrom}`: códec (ida y vuelta y errores),
// editor de sesión (validación, errores sin tocar el estado, atomicidad), política de SHOW y un motor real (estado
// publicado, deltas, compatibilidad con clientes antiguos). ASCII en los nombres (ctest/Windows).

#include "Ws025Support.h"
#include "backlinedsp/session/StripBridge.h"
#include "engine/AudioHost.h"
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

    /// Grupo nuevo (bus) por la orden de siempre; devuelve su número.
    std::uint32_t addGroup(const std::string& name = "Grupo")
    {
        ChannelAddBus add;
        add.name = name;
        add.busRole = BusRole::Group;
        const auto created = run(add);
        REQUIRE(created.ok());
        return static_cast<std::uint32_t>(
            std::stoul(json::parse(created.data).at("channelId").get<std::string>().substr(2)));
    }

    SessionModel session = routingSession(); // ch1 (pl1, pl2), ch2, ch3, ch4 y el bus ch5
    EditionLimits limits;
    SessionEditor editor;
};

ErrorCode codeOf(const EditOutcome& outcome)
{
    REQUIRE(outcome.error.has_value());
    return outcome.error->code;
}

constexpr Endpoint pl(std::uint32_t n)
{
    return {EndpointKind::Plugin, n};
}
constexpr Endpoint nd(std::uint32_t n)
{
    return {EndpointKind::Node, n};
}
constexpr Endpoint in()
{
    return {EndpointKind::In, 0};
}

ChannelSet setOutBus(std::uint32_t channel, std::uint32_t bus)
{
    ChannelSet c;
    c.channelId = ChannelId{channel};
    c.outBus = ChannelId{bus}; // 0 = quitar
    return c;
}

SendAdd sendTo(std::uint32_t from, std::uint32_t bus, std::optional<Endpoint> tap = std::nullopt, bool pre = false)
{
    SendAdd c;
    c.channelId = ChannelId{from};
    c.toBus = ChannelId{bus};
    c.pre = pre;
    c.from = tap;
    return c;
}

SendSet setFrom(std::uint32_t channel, std::uint32_t node, std::optional<Endpoint> tap)
{
    SendSet c;
    c.channelId = ChannelId{channel};
    c.nodeId = makeNodeId(NodeSpace::Host, node);
    c.from = tap; // std::nullopt dentro = "from": null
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

/// Serializa y vuelve a leer: el texto tiene que ser identico (ida y vuelta) y el comando el mismo tipo.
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

std::string serialized(const Command& command)
{
    return serialize(ClientMessage{CommandEnvelope{1, command}});
}
} // namespace

// --- codec ---

TEST_CASE("codec: channel set out bus and bus role round trip", "[ws165][codec]")
{
    const auto both = parseAs<ChannelSet>(
        R"({"type":"channel.set","id":1,"data":{"channelId":"ch1","out":[],"outBus":"ch5","busRole":"group"}})");
    REQUIRE(both.outBus.has_value());
    CHECK(*both.outBus == ChannelId{5});
    REQUIRE(both.out.has_value());
    CHECK(both.out->empty());
    REQUIRE(both.busRole.has_value());
    CHECK(*both.busRole == BusRole::Group);
    const auto back = roundTrip(both);
    CHECK(back.outBus == both.outBus);
    CHECK(back.busRole == both.busRole);

    // "outBus": null es «quitar» y no es lo mismo que no venir: vuelve a escribirse como null.
    const auto cleared =
        parseAs<ChannelSet>(R"({"type":"channel.set","id":2,"data":{"channelId":"ch1","outBus":null,"out":[1,2]}})");
    REQUIRE(cleared.outBus.has_value());
    CHECK_FALSE(cleared.outBus->isValid());
    CHECK(serialized(cleared).find(R"("outBus":null)") != std::string::npos);
    CHECK_FALSE(roundTrip(cleared).outBus->isValid());

    // Un cliente antiguo (sin los campos nuevos) no los inventa al escribirlo.
    const auto legacy =
        parseAs<ChannelSet>(R"({"type":"channel.set","id":3,"data":{"channelId":"ch1","gainDb":-3.0,"out":[1]}})");
    CHECK_FALSE(legacy.outBus.has_value());
    CHECK_FALSE(legacy.busRole.has_value());
    const auto text = serialized(legacy);
    CHECK(text.find("outBus") == std::string::npos);
    CHECK(text.find("busRole") == std::string::npos);

    const auto fx = parseAs<ChannelSet>(R"({"type":"channel.set","id":4,"data":{"channelId":"ch5","busRole":"fx"}})");
    CHECK(*fx.busRole == BusRole::Fx);

    CHECK(parseFails(R"({"type":"channel.set","id":5,"data":{"channelId":"ch1","outBus":5}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"channel.set","id":6,"data":{"channelId":"ch1","outBus":"xyz"}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"channel.set","id":7,"data":{"channelId":"ch5","busRole":"pa"}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"channel.set","id":8,"data":{"channelId":"ch5","busRole":1}})") ==
          ErrorCode::ProtocolBadMessage);
}

TEST_CASE("codec: send add and send set from round trip", "[ws165][codec]")
{
    for (const char* text : {"in", "pl3", "nd5", "pre", "trim", "ch1.in"})
    {
        const auto add = parseAs<SendAdd>(std::string(R"({"type":"send.add","id":1,"data":{"channelId":"ch1",)") +
                                          R"("to":{"bus":"ch5"},"from":")" + text + R"("}})");
        REQUIRE(add.from.has_value());
        CHECK(endpointToString(*add.from) == text); // el códec no normaliza: lo hace el editor
        CHECK(roundTrip(add).from == add.from);

        const auto set = parseAs<SendSet>(std::string(R"({"type":"send.set","id":2,"data":{"channelId":"ch1",)") +
                                          R"("nodeId":"nd7","from":")" + text + R"("}})");
        REQUIRE(set.from.has_value());
        REQUIRE(set.from->has_value());
        CHECK(endpointToString(**set.from) == text);
        CHECK(roundTrip(set).from == set.from);
    }

    // send.set {from: null} = volver a la toma clásica; no es lo mismo que no venir.
    const auto classic =
        parseAs<SendSet>(R"({"type":"send.set","id":3,"data":{"channelId":"ch1","nodeId":"nd7","from":null}})");
    REQUIRE(classic.from.has_value());
    CHECK_FALSE(classic.from->has_value());
    CHECK(serialized(classic).find(R"("from":null)") != std::string::npos);
    const auto classicBack = roundTrip(classic);
    REQUIRE(classicBack.from.has_value());
    CHECK_FALSE(classicBack.from->has_value());

    // Sin `from`: el mensaje de siempre y no se escribe.
    const auto legacyAdd =
        parseAs<SendAdd>(R"({"type":"send.add","id":4,"data":{"channelId":"ch1","to":{"bus":"ch5"},"pre":true}})");
    CHECK_FALSE(legacyAdd.from.has_value());
    CHECK(serialized(legacyAdd).find("from") == std::string::npos);
    const auto legacySet =
        parseAs<SendSet>(R"({"type":"send.set","id":5,"data":{"channelId":"ch1","nodeId":"nd7","gainDb":-6.0}})");
    CHECK_FALSE(legacySet.from.has_value());
    CHECK(serialized(legacySet).find("from") == std::string::npos);
    // En send.add, null es lo mismo que no venir.
    CHECK_FALSE(
        parseAs<SendAdd>(R"({"type":"send.add","id":6,"data":{"channelId":"ch1","to":{"bus":"ch5"},"from":null}})")
            .from.has_value());

    for (const char* bad : {R"("xyz")", R"("ch1.out")", "5", R"("")", R"("pl")"})
    {
        CHECK(parseFails(std::string(R"({"type":"send.add","id":7,"data":{"channelId":"ch1","to":{"bus":"ch5"},)") +
                         R"("from":)" + bad + "}}") == ErrorCode::ProtocolBadMessage);
        CHECK(parseFails(std::string(R"({"type":"send.set","id":8,"data":{"channelId":"ch1","nodeId":"nd7",)") +
                         R"("from":)" + bad + "}}") == ErrorCode::ProtocolBadMessage);
    }
}

TEST_CASE("codec: add bus with bus role and out from round trip", "[ws165][codec]")
{
    const auto group = parseAs<ChannelAddBus>(
        R"({"type":"channel.addBus","id":1,"data":{"name":"Bateria","width":2,"out":[],"busRole":"group","outFrom":"ch3"}})");
    REQUIRE(group.busRole.has_value());
    CHECK(*group.busRole == BusRole::Group);
    CHECK(group.outFrom == ChannelId{3});
    const auto back = roundTrip(group);
    CHECK(back.busRole == group.busRole);
    CHECK(back.outFrom == group.outFrom);

    // Un bus de efecto de siempre: sin los campos nuevos no se escriben.
    const auto legacy =
        parseAs<ChannelAddBus>(R"({"type":"channel.addBus","id":2,"data":{"name":"Reverb","width":2,"out":[1,2]}})");
    CHECK_FALSE(legacy.busRole.has_value());
    CHECK_FALSE(legacy.outFrom.isValid());
    const auto text = serialized(legacy);
    CHECK(text.find("busRole") == std::string::npos);
    CHECK(text.find("outFrom") == std::string::npos);

    CHECK(parseFails(R"({"type":"channel.addBus","id":3,"data":{"name":"X","busRole":"pa"}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"channel.addBus","id":4,"data":{"name":"X","outFrom":"voz"}})") ==
          ErrorCode::ProtocolBadMessage);
}

TEST_CASE("codec: bus role text round trip", "[ws165][codec]")
{
    CHECK(std::string(busRoleToString(BusRole::Fx)) == "fx");
    CHECK(std::string(busRoleToString(BusRole::Group)) == "group");
    CHECK(parseBusRole("fx") == BusRole::Fx);
    CHECK(parseBusRole("group") == BusRole::Group);
    CHECK_FALSE(parseBusRole("Group").has_value());
    CHECK_FALSE(parseBusRole("").has_value());
}

// --- channel.set {outBus, busRole} ---

TEST_CASE("routing: channel set out bus sets and clears it together with out", "[ws165][routing]")
{
    Fixture f;
    const auto group = f.addGroup(); // ch6
    REQUIRE(group == 6);

    // outBus y out en una sola orden: se aplican de una vez.
    auto command = setOutBus(1, group);
    command.out = std::vector<int>{};
    REQUIRE(f.run(command).ok());
    CHECK(f.channel(1).outBus == ChannelId{group});
    CHECK(f.channel(1).out.empty());

    // Sólo outBus no toca `out`; quitarla lo deja como estaba.
    REQUIRE(f.run(setOutBus(2, group)).ok());
    CHECK(f.channel(2).out == std::vector<int>{2});
    CHECK(f.channel(2).outBus == ChannelId{group});
    REQUIRE(f.run(setOutBus(2, 0)).ok());
    CHECK_FALSE(f.channel(2).outBus.isValid());
    CHECK(f.channel(2).out == std::vector<int>{2});

    // Quitar y volver a poner `out` en la misma orden.
    ChannelSet back;
    back.channelId = ChannelId{1};
    back.outBus = ChannelId{};
    back.out = std::vector<int>{1, 2};
    REQUIRE(f.run(back).ok());
    CHECK_FALSE(f.channel(1).outBus.isValid());
    CHECK(f.channel(1).out == std::vector<int>{1, 2});

    // Un grupo puede salir a otro grupo (Bombo -> Bateria -> Master).
    const auto master = f.addGroup("Master");
    REQUIRE(f.run(setOutBus(group, master)).ok());
    CHECK(f.channel(group).outBus == ChannelId{master});

    // Una orden sin outBus no la toca (cliente antiguo).
    ChannelSet legacy;
    legacy.channelId = ChannelId{group};
    legacy.gainDb = -3.0f;
    REQUIRE(f.run(legacy).ok());
    CHECK(f.channel(group).outBus == ChannelId{master});
}

TEST_CASE("routing: channel set out bus errors leave the session untouched", "[ws165][routing]")
{
    const auto expectUntouched = [](Fixture& f, const SessionModel& before)
    {
        CHECK(f.session.channels == before.channels);
        CHECK(f.session.nextId.ch == before.nextId.ch);
    };

    SECTION("el bus no existe")
    {
        Fixture f;
        const auto before = f.session;
        CHECK(codeOf(f.run(setOutBus(1, 99))) == ErrorCode::NotFoundChannel);
        expectUntouched(f, before);
    }
    SECTION("el canal no existe")
    {
        Fixture f;
        const auto before = f.session;
        CHECK(codeOf(f.run(setOutBus(99, 5))) == ErrorCode::NotFoundChannel);
        expectUntouched(f, before);
    }
    SECTION("el destino no es un bus")
    {
        Fixture f;
        const auto before = f.session;
        CHECK(codeOf(f.run(setOutBus(1, 2))) == ErrorCode::RoutingBadEndpoint);
        expectUntouched(f, before);
    }
    SECTION("un bus que sale por si mismo es un ciclo")
    {
        Fixture f;
        const auto before = f.session;
        CHECK(codeOf(f.run(setOutBus(5, 5))) == ErrorCode::RoutingCycle);
        expectUntouched(f, before);
    }
    SECTION("A a B y B a A es un ciclo")
    {
        Fixture f;
        const auto a = f.addGroup("A");
        const auto b = f.addGroup("B");
        REQUIRE(f.run(setOutBus(a, b)).ok());
        const auto before = f.session;
        CHECK(codeOf(f.run(setOutBus(b, a))) == ErrorCode::RoutingCycle);
        expectUntouched(f, before);
    }
    SECTION("un error no deja a medias el resto de la orden")
    {
        Fixture f;
        const auto before = f.session;
        auto command = setOutBus(1, 2); // ch2 no es un bus
        command.gainDb = -12.0f;
        command.out = std::vector<int>{7};
        CHECK(codeOf(f.run(command)) == ErrorCode::RoutingBadEndpoint);
        expectUntouched(f, before);
    }
    SECTION("fuera de la edicion")
    {
        Fixture f(EditionLimits{2, EditionLimits::kUnlimited, EditionLimits::kUnlimited}); // sólo ch1 y ch2 activos
        const auto before = f.session;
        CHECK(codeOf(f.run(setOutBus(1, 5))) == ErrorCode::LimitChannels); // el bus ch5 no se procesa
        CHECK(codeOf(f.run(setOutBus(3, 0))) == ErrorCode::LimitChannels); // el canal ch3 tampoco
        expectUntouched(f, before);
    }
}

TEST_CASE("routing: channel set bus role only applies to a bus", "[ws165][routing]")
{
    Fixture f;
    ChannelSet role;
    role.channelId = ChannelId{5};
    role.busRole = BusRole::Group;
    REQUIRE(f.run(role).ok());
    CHECK(f.channel(5).busRole == BusRole::Group);
    role.busRole = BusRole::Fx;
    REQUIRE(f.run(role).ok());
    CHECK(f.channel(5).busRole == BusRole::Fx);

    // En un canal de entrada es un mensaje mal formado y no cambia nada de la orden.
    const auto before = f.session;
    ChannelSet input;
    input.channelId = ChannelId{2};
    input.busRole = BusRole::Group;
    input.gainDb = -9.0f;
    CHECK(codeOf(f.run(input)) == ErrorCode::ProtocolBadMessage);
    CHECK(f.session.channels == before.channels);
}

// --- send.add / send.set {from} ---

TEST_CASE("routing: send add from takes the point and normalizes pre and trim", "[ws165][routing]")
{
    Fixture f;
    REQUIRE(f.run(sendTo(1, 5, pl(1))).ok());
    REQUIRE(f.run(sendTo(1, 5, in(), true)).ok());
    REQUIRE(f.run(RoutingAddNode{ChannelId{1}, HostNodeKind::Sum}).ok());
    const auto sumNumber = nodeNumber(f.channel(1).nodes.back().id);
    REQUIRE(f.run(sendTo(1, 5, nd(sumNumber))).ok());
    REQUIRE(f.run(sendTo(1, 5, Endpoint{EndpointKind::OtherIn, 1})).ok());    // ch1.in propio = in
    REQUIRE(f.run(sendTo(1, 5, Endpoint{EndpointKind::Pre, 0}, false)).ok()); // pre manda sobre pre:false
    REQUIRE(f.run(sendTo(1, 5, Endpoint{EndpointKind::Trim, 0}, true)).ok()); // trim manda sobre pre:true
    REQUIRE(f.run(sendTo(1, 5)).ok());                                        // sin from: la clásica

    const auto& sends = f.channel(1).sends;
    REQUIRE(sends.size() == 7);
    CHECK(sends[0].from == pl(1));
    CHECK_FALSE(sends[0].pre);
    CHECK(sends[1].from == in());
    CHECK(sends[1].pre); // una toma intermedia conserva `pre`: independiente del fader
    CHECK(sends[2].from == nd(sumNumber));
    CHECK(sends[3].from == in());
    CHECK_FALSE(sends[4].from.has_value());
    CHECK(sends[4].pre);
    CHECK_FALSE(sends[5].from.has_value());
    CHECK_FALSE(sends[5].pre);
    CHECK_FALSE(sends[6].from.has_value());
    CHECK_FALSE(sends[6].pre);

    // Quitar el plugin de la toma la devuelve a la clásica sin quitar el envío (regla de WS-164).
    REQUIRE(f.run(PluginRemove{PluginId{1}}).ok());
    CHECK_FALSE(f.channel(1).sends[0].from.has_value());
}

TEST_CASE("routing: send from errors leave the session untouched", "[ws165][routing]")
{
    Fixture f;
    REQUIRE(f.run(RoutingAddNode{ChannelId{2}, HostNodeKind::Sum}).ok());
    const auto otherNode = nodeNumber(f.channel(2).nodes.back().id);
    REQUIRE(f.run(sendTo(2, 5)).ok()); // un envío de ch2: su id también es un nodo Host que no es una suma
    const auto otherSend = nodeNumber(f.channel(2).sends.back().id);
    // Un nodo Send propio de ch1 (sesión editada a mano): tampoco es toma.
    const auto sendNode = makeNodeId(NodeSpace::Host, f.session.nextId.nd++);
    f.channel(1).nodes.push_back({sendNode, HostNodeKind::Send});
    REQUIRE(f.run(sendTo(1, 5)).ok());
    const auto mine = f.channel(1).sends.back().id;
    const auto before = f.session;

    const auto expectError = [&](const Command& command, ErrorCode code)
    {
        CHECK(codeOf(f.run(command)) == code);
        CHECK(f.session.channels == before.channels);
        CHECK(f.session.nextId.nd == before.nextId.nd);
    };

    // send.add
    expectError(sendTo(1, 5, pl(9)), ErrorCode::NotFoundEndpoint);                      // plugin inexistente
    expectError(sendTo(1, 5, nd(999)), ErrorCode::NotFoundEndpoint);                    // nodo inexistente
    expectError(sendTo(2, 5, pl(1)), ErrorCode::RoutingBadEndpoint);                    // plugin de otro canal
    expectError(sendTo(1, 5, nd(otherNode)), ErrorCode::RoutingBadEndpoint);            // nodo de otro canal
    expectError(sendTo(1, 5, nd(otherSend)), ErrorCode::RoutingBadEndpoint);            // envío ajeno: no es una suma
    expectError(sendTo(1, 5, nd(nodeNumber(sendNode))), ErrorCode::RoutingBadEndpoint); // nodo Send propio
    expectError(sendTo(1, 5, nd(nodeNumber(mine))), ErrorCode::RoutingBadEndpoint);     // un envío propio
    expectError(sendTo(1, 5, Endpoint{EndpointKind::OtherIn, 2}), ErrorCode::RoutingBadEndpoint); // chN.in ajeno

    // send.set
    expectError(setFrom(1, nodeNumber(mine), pl(9)), ErrorCode::NotFoundEndpoint);
    expectError(setFrom(1, nodeNumber(mine), nd(nodeNumber(sendNode))),
                ErrorCode::RoutingBadEndpoint); // nodo Send propio
    expectError(setFrom(1, nodeNumber(mine), Endpoint{EndpointKind::OtherIn, 3}), ErrorCode::RoutingBadEndpoint);
    expectError(setFrom(1, 999, pl(1)), ErrorCode::NotFoundNode);                 // el envío no existe
    expectError(setFrom(9, nodeNumber(mine), pl(1)), ErrorCode::NotFoundChannel); // el canal no existe
}

TEST_CASE("routing: send from that closes a loop is rejected", "[ws165][routing]")
{
    Fixture f;
    // Envío de ch1 a la key de pl1 desde la entrada: no hay bucle. Tomarlo tras pl1 sí (pl1 -> envío -> key de pl1).
    SendAdd toKey;
    toKey.channelId = ChannelId{1};
    toKey.toSidechain = PluginId{1};
    toKey.from = in();
    REQUIRE(f.run(toKey).ok());
    const auto node = f.channel(1).sends.back().id;
    const auto before = f.session;

    CHECK(codeOf(f.run(setFrom(1, nodeNumber(node), pl(1)))) == ErrorCode::RoutingCycle);
    CHECK(f.session.channels == before.channels);
    CHECK(codeOf(f.run(setFrom(1, nodeNumber(node), pl(2)))) == ErrorCode::RoutingCycle);
    CHECK(f.session.channels == before.channels);

    toKey.from = pl(2); // send.add con la misma toma
    CHECK(codeOf(f.run(toKey)) == ErrorCode::RoutingCycle);
    CHECK(f.session.channels == before.channels);
    CHECK(f.session.nextId.nd == before.nextId.nd);
}

TEST_CASE("routing: send set from changes the tap and keeps id level and mute", "[ws165][routing]")
{
    Fixture f;
    auto add = sendTo(1, 5);
    add.gainDb = -9.0f;
    add.mute = true;
    REQUIRE(f.run(add).ok());
    const auto id = nodeNumber(f.channel(1).sends.back().id);

    REQUIRE(f.run(setFrom(1, id, pl(1))).ok());
    CHECK(f.channel(1).sends[0].from == pl(1));
    CHECK(f.channel(1).sends[0].gainDb == -9.0f);
    CHECK(f.channel(1).sends[0].mute);
    REQUIRE(f.run(setFrom(1, id, pl(2))).ok());
    CHECK(f.channel(1).sends[0].from == pl(2));
    REQUIRE(f.run(setFrom(1, id, in())).ok());
    CHECK(f.channel(1).sends[0].from == in());

    // from: null vuelve a la clásica y conserva `pre`.
    SendSet pre;
    pre.channelId = ChannelId{1};
    pre.nodeId = makeNodeId(NodeSpace::Host, id);
    pre.pre = true;
    REQUIRE(f.run(pre).ok());
    REQUIRE(f.run(setFrom(1, id, std::nullopt)).ok());
    CHECK_FALSE(f.channel(1).sends[0].from.has_value());
    CHECK(f.channel(1).sends[0].pre);

    // "trim" y "pre" cambian la toma clásica y mandan sobre `pre` de la misma orden.
    REQUIRE(f.run(setFrom(1, id, pl(1))).ok());
    REQUIRE(f.run(setFrom(1, id, Endpoint{EndpointKind::Trim, 0})).ok());
    CHECK_FALSE(f.channel(1).sends[0].from.has_value());
    CHECK_FALSE(f.channel(1).sends[0].pre);
    REQUIRE(f.run(setFrom(1, id, Endpoint{EndpointKind::Pre, 0})).ok());
    CHECK_FALSE(f.channel(1).sends[0].from.has_value());
    CHECK(f.channel(1).sends[0].pre);

    // El id, el nivel y el mute no se han movido en todo el recorrido; `nextId` tampoco.
    CHECK(nodeNumber(f.channel(1).sends[0].id) == id);
    CHECK(f.channel(1).sends[0].gainDb == -9.0f);
    CHECK(f.channel(1).sends[0].mute);

    // Una orden sin `from` no toca la toma (cliente antiguo).
    REQUIRE(f.run(setFrom(1, id, pl(2))).ok());
    SendSet level;
    level.channelId = ChannelId{1};
    level.nodeId = makeNodeId(NodeSpace::Host, id);
    level.gainDb = -3.0f;
    REQUIRE(f.run(level).ok());
    CHECK(f.channel(1).sends[0].from == pl(2));
}

// --- channel.addBus {busRole, outFrom} ---

TEST_CASE("routing: add bus bus role defaults to fx and outFrom implies group", "[ws165][routing]")
{
    Fixture f;
    REQUIRE(f.run(ChannelAddBus{"Reverb", 2, {}}).ok());
    CHECK(f.channel(6).busRole == BusRole::Fx);

    ChannelAddBus group;
    group.name = "Bateria";
    group.busRole = BusRole::Group;
    REQUIRE(f.run(group).ok());
    CHECK(f.channel(7).busRole == BusRole::Group);

    ChannelAddBus fromChannel;
    fromChannel.name = "Voces";
    fromChannel.outFrom = ChannelId{2};
    REQUIRE(f.run(fromChannel).ok()); // sin busRole: "group"
    CHECK(f.channel(8).busRole == BusRole::Group);
}

TEST_CASE("routing: add bus out from moves the output to the new group", "[ws165][routing]")
{
    Fixture f;
    ChannelAddBus add;
    add.name = "Voces";
    add.outFrom = ChannelId{1}; // ch1 sale por [1]
    const auto created = f.run(add);
    REQUIRE(created.ok());
    CHECK(json::parse(created.data).at("channelId") == "ch6");
    CHECK(f.channel(6).kind == ChannelKind::Bus);
    CHECK(f.channel(6).busRole == BusRole::Group);
    CHECK(f.channel(6).out == std::vector<int>{1}); // la salida que tenía ch1
    CHECK_FALSE(f.channel(6).outBus.isValid());
    CHECK(f.channel(1).out.empty());
    CHECK(f.channel(1).outBus == ChannelId{6});
    CHECK(f.channel(2).out == std::vector<int>{2}); // el resto, sin tocar

    // Si el canal ya salía a otro grupo, el grupo nuevo hereda esa salida: ningún destino se pierde.
    const auto master = f.addGroup("Master"); // ch7
    REQUIRE(f.run(setOutBus(2, master)).ok());
    ChannelAddBus second;
    second.name = "Voz 2";
    second.outFrom = ChannelId{2};
    REQUIRE(f.run(second).ok());
    CHECK(f.channel(8).out == std::vector<int>{2});
    CHECK(f.channel(8).outBus == ChannelId{master});
    CHECK(f.channel(2).outBus == ChannelId{8});
    CHECK(f.channel(2).out.empty());

    // Con plugin en la misma orden (camino atómico de WS-161).
    ChannelAddBus withPlugin;
    withPlugin.name = "Con plugin";
    withPlugin.outFrom = ChannelId{3};
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = "0F1E2D3C4B5A69788796A5B4C3D2E1F0";
    withPlugin.plugin = ref;
    const auto loaded = f.run(withPlugin);
    REQUIRE(loaded.ok());
    CHECK(json::parse(loaded.data).contains("pluginId"));
    CHECK(f.channel(3).outBus == ChannelId{9});
}

TEST_CASE("routing: add bus out from is all or nothing", "[ws165][routing]")
{
    const auto expectNothing = [](Fixture& f, const SessionModel& before)
    {
        CHECK(f.session.channels == before.channels);
        CHECK(f.session.plugins.size() == before.plugins.size());
        CHECK(f.session.nextId.ch == before.nextId.ch);
        CHECK(f.session.nextId.pl == before.nextId.pl);
        CHECK(f.session.nextId.nd == before.nextId.nd);
    };
    const auto fromChannel = [](std::uint32_t channel)
    {
        ChannelAddBus add;
        add.name = "Voces";
        add.outFrom = ChannelId{channel};
        return add;
    };

    SECTION("el canal no existe")
    {
        Fixture f;
        const auto before = f.session;
        CHECK(codeOf(f.run(fromChannel(99))) == ErrorCode::NotFoundChannel);
        expectNothing(f, before);
    }
    SECTION("out no vacio")
    {
        Fixture f;
        const auto before = f.session;
        auto add = fromChannel(1);
        add.out = {3, 4};
        CHECK(codeOf(f.run(add)) == ErrorCode::ProtocolBadMessage);
        expectNothing(f, before);
    }
    SECTION("busRole fx con outFrom")
    {
        Fixture f;
        const auto before = f.session;
        auto add = fromChannel(1);
        add.busRole = BusRole::Fx;
        CHECK(codeOf(f.run(add)) == ErrorCode::ProtocolBadMessage);
        expectNothing(f, before);
    }
    SECTION("outFrom junto con sendFrom")
    {
        Fixture f;
        const auto before = f.session;
        auto add = fromChannel(1);
        BusSendFrom send;
        send.channelId = ChannelId{2};
        add.sendFrom = send;
        CHECK(codeOf(f.run(add)) == ErrorCode::ProtocolBadMessage);
        expectNothing(f, before);
    }
    SECTION("sin cupo de canales")
    {
        Fixture f(kReferenceLimits); // 5 canales con el bus del fixture: no cabe otro
        const auto before = f.session;
        CHECK(codeOf(f.run(fromChannel(1))) == ErrorCode::LimitChannels);
        expectNothing(f, before);
    }
    SECTION("sin cupo de plugins")
    {
        Fixture f(EditionLimits{EditionLimits::kUnlimited, 2, EditionLimits::kUnlimited}); // el fixture ya tiene 2
        const auto before = f.session;
        auto add = fromChannel(1);
        PluginRef ref;
        ref.format = PluginFormatId::Vst3;
        ref.uid = "0F1E2D3C4B5A69788796A5B4C3D2E1F0";
        add.plugin = ref;
        CHECK(codeOf(f.run(add)) == ErrorCode::LimitPluginInstances);
        expectNothing(f, before); // ni el grupo ni el cambio de ch1
    }
    SECTION("un fallo no gasta ids")
    {
        Fixture f;
        CHECK(f.run(fromChannel(99)).error.has_value());
        const auto ok = f.run(fromChannel(1));
        REQUIRE(ok.ok());
        CHECK(json::parse(ok.data).at("channelId") == "ch6");
    }
}

// --- SHOW ---

TEST_CASE("show: out bus bus role and send from are locked", "[ws165][show]")
{
    CHECK(isLockedByShowMode(setOutBus(1, 5)));
    CHECK(isLockedByShowMode(setOutBus(1, 0))); // quitar la salida a bus también es routing
    ChannelSet role;
    role.channelId = ChannelId{5};
    role.busRole = BusRole::Group;
    CHECK(isLockedByShowMode(role));
    ChannelSet level;
    level.gainDb = -3.0f;
    level.mute = true;
    level.name = "Voz";
    CHECK_FALSE(isLockedByShowMode(level));

    CHECK(isLockedByShowMode(setFrom(1, 1, pl(1))));
    CHECK(isLockedByShowMode(setFrom(1, 1, std::nullopt))); // "from": null
    SendSet gain;
    gain.gainDb = -6.0f;
    gain.mute = true;
    CHECK_FALSE(isLockedByShowMode(gain));
    CHECK(isLockedByShowMode(sendTo(1, 5, pl(1))));

    ChannelAddBus group;
    group.busRole = BusRole::Group;
    group.outFrom = ChannelId{1};
    CHECK(isLockedByShowMode(group));
    CHECK(isStructuralCommand(setOutBus(1, 5)));
    CHECK(isStructuralCommand(setFrom(1, 1, pl(1))));
    CHECK_FALSE(isStructuralCommand(level));

    TestEngine e(routingSession());
    REQUIRE(e.call(sendTo(1, 5)).ok); // nd1
    REQUIRE(e.call(ShowSet{true}).ok);
    const auto before = e.state().at("channels");
    CHECK(errorCodeOf(e.call(setOutBus(1, 5))) == "show.locked");
    CHECK(errorCodeOf(e.call(setOutBus(1, 0))) == "show.locked");
    CHECK(errorCodeOf(e.call(role)) == "show.locked");
    CHECK(errorCodeOf(e.call(setFrom(1, 1, pl(1)))) == "show.locked");
    CHECK(errorCodeOf(e.call(setFrom(1, 1, std::nullopt))) == "show.locked");
    CHECK(errorCodeOf(e.call(sendTo(1, 5, pl(1)))) == "show.locked");
    ChannelAddBus busWithFrom;
    busWithFrom.name = "Voces";
    busWithFrom.outFrom = ChannelId{2};
    CHECK(errorCodeOf(e.call(busWithFrom)) == "show.locked");
    CHECK(e.state().at("channels") == before);

    // El nivel y el mute (del canal y del envío) siguen funcionando.
    SendSet only;
    only.channelId = ChannelId{1};
    only.nodeId = makeNodeId(NodeSpace::Host, 1);
    only.gainDb = -12.0f;
    CHECK(e.call(only).ok);
    ChannelSet fader;
    fader.channelId = ChannelId{1};
    fader.gainDb = -2.0f;
    CHECK(e.call(fader).ok);

    REQUIRE(e.call(ShowSet{false}).ok);
    CHECK(e.call(setOutBus(1, 5)).ok);
}

// --- motor real: estado publicado ---

TEST_CASE("engine: out bus bus role and send from are published in the state", "[ws165][engine]")
{
    TestEngine e(routingSession());

    // Estado inicial: ninguna salida a bus; ch5 es un bus de efecto de siempre; los canales de entrada no tienen papel.
    auto state = e.state();
    CHECK(state.at("channels").at("ch1").at("outBus").is_null());
    CHECK(state.at("channels").at("ch1").at("busRole").is_null());
    CHECK(state.at("channels").at("ch5").at("busRole") == "fx");

    // Grupo nuevo con papel; el canal sale por él y deja de salir por la PA.
    ChannelAddBus add;
    add.name = "Bateria";
    add.busRole = BusRole::Group;
    const auto created = e.call(add);
    REQUIRE(created.ok);
    const auto group = json::parse(created.data).at("channelId").get<std::string>();
    REQUIRE(group == "ch6");

    std::vector<ServerMessage> seen;
    auto command = setOutBus(1, 6);
    command.out = std::vector<int>{};
    REQUIRE(e.call(command, &seen).ok);
    while (const auto message = e.client.receive(std::chrono::milliseconds(300)))
        seen.push_back(*message);
    bool deltaOutBus = false;
    for (const auto& message : seen)
        if (const auto* delta = std::get_if<Delta>(&message))
            if (const auto* op = findOp(*delta, "/channels/ch1/outBus"))
            {
                deltaOutBus = true;
                CHECK(json::parse(op->value) == "ch6");
            }
    CHECK(deltaOutBus);

    state = e.state();
    CHECK(state.at("channels").at(group).at("busRole") == "group");
    CHECK(state.at("channels").at("ch1").at("outBus") == group);
    CHECK(state.at("channels").at("ch1").at("out").empty());

    // Cambiar el papel y quitar la salida a bus.
    ChannelSet role;
    role.channelId = ChannelId{6};
    role.busRole = BusRole::Fx;
    REQUIRE(e.call(role).ok);
    CHECK(e.state().at("channels").at(group).at("busRole") == "fx");
    auto clear = setOutBus(1, 0);
    clear.out = std::vector<int>{1};
    REQUIRE(e.call(clear).ok);
    state = e.state();
    CHECK(state.at("channels").at("ch1").at("outBus").is_null());
    CHECK(state.at("channels").at("ch1").at("out") == json::array({1}));

    // Envíos: la toma sale SIEMPRE resuelta en el estado.
    REQUIRE(e.call(sendTo(1, 5)).ok);                                         // nd1: clásica post -> "trim"
    REQUIRE(e.call(sendTo(1, 5, std::nullopt, true)).ok);                     // nd2: clásica pre -> "pre"
    REQUIRE(e.call(sendTo(1, 5, pl(1))).ok);                                  // nd3: tras pl1
    REQUIRE(e.call(sendTo(1, 5, in())).ok);                                   // nd4: la entrada
    const auto sum = e.call(RoutingAddNode{ChannelId{1}, HostNodeKind::Sum}); // nd5
    REQUIRE(sum.ok);
    const auto sumId = json::parse(sum.data).at("nodeId").get<std::string>();
    REQUIRE(e.call(sendTo(1, 5, nd(5))).ok); // nd6: tras la suma
    state = e.state();
    const auto& sends = state.at("channels").at("ch1").at("sends");
    REQUIRE(sends.size() == 5);
    CHECK(sends[0].at("from") == "trim");
    CHECK(sends[1].at("from") == "pre");
    CHECK(sends[2].at("from") == "pl1");
    CHECK(sends[3].at("from") == "in");
    CHECK(sends[4].at("from") == "nd5");
    CHECK(sumId == "nd5");

    // Cambiar la toma conserva id y nivel y publica el delta de esa clave.
    seen.clear();
    REQUIRE(e.call(setFrom(1, 1, pl(2)), &seen).ok);
    while (const auto message = e.client.receive(std::chrono::milliseconds(300)))
        seen.push_back(*message);
    bool deltaFrom = false;
    for (const auto& message : seen)
        if (const auto* delta = std::get_if<Delta>(&message))
            if (const auto* op = findOp(*delta, "/channels/ch1/sends/0/from"))
            {
                deltaFrom = true;
                CHECK(json::parse(op->value) == "pl2");
            }
    CHECK(deltaFrom);
    REQUIRE(e.call(setFrom(1, 3, std::nullopt)).ok);                   // nd3: volver a la clásica -> "trim"
    REQUIRE(e.call(setFrom(1, 1, Endpoint{EndpointKind::Pre, 0})).ok); // nd1: "pre"
    state = e.state();
    const auto& after = state.at("channels").at("ch1").at("sends");
    CHECK(after[0].at("from") == "pre");
    CHECK(after[0].at("pre") == true);
    CHECK(after[2].at("from") == "trim");
    CHECK(after[2].at("id") == "nd3");
}

TEST_CASE("engine: a failed out bus or from order changes neither state nor revision", "[ws165][engine]")
{
    TestEngine e(routingSession());
    ChannelAddBus add;
    add.name = "Master";
    add.busRole = BusRole::Group;
    REQUIRE(e.call(add).ok); // ch6
    REQUIRE(e.call(sendTo(1, 5)).ok);
    const auto before = e.state();
    const auto revision = e.client.lastStateFull()->revision;

    CHECK(errorCodeOf(e.call(setOutBus(1, 2))) == "routing.badEndpoint");
    CHECK(errorCodeOf(e.call(setOutBus(1, 99))) == "notFound.channel");
    CHECK(errorCodeOf(e.call(setOutBus(6, 6))) == "routing.cycle");
    CHECK(errorCodeOf(e.call(setFrom(1, 1, pl(9)))) == "notFound.endpoint");
    CHECK(errorCodeOf(e.call(setFrom(1, 1, Endpoint{EndpointKind::OtherIn, 2}))) == "routing.badEndpoint");
    CHECK(errorCodeOf(e.call(sendTo(2, 5, pl(1)))) == "routing.badEndpoint");

    const auto after = e.state();
    CHECK(after.at("channels") == before.at("channels"));
    CHECK(e.client.lastStateFull()->revision == revision);
    CHECK(after.at("session").at("dirty") == before.at("session").at("dirty"));
}

TEST_CASE("engine: add bus out from is atomic and published", "[ws165][engine]")
{
    TestEngine e(routingSession());
    const auto before = e.state();
    const auto revision = e.client.lastStateFull()->revision;

    ChannelAddBus missing;
    missing.name = "Voces";
    missing.outFrom = ChannelId{99};
    const auto failed = e.call(missing);
    CHECK_FALSE(failed.ok);
    CHECK(errorCodeOf(failed) == "notFound.channel");
    CHECK(failed.revision == revision);
    CHECK(e.state().at("channels") == before.at("channels"));

    ChannelAddBus add;
    add.name = "Voces";
    add.outFrom = ChannelId{1};
    const auto created = e.call(add);
    REQUIRE(created.ok);
    CHECK(json::parse(created.data).at("channelId") == "ch6");
    const auto state = e.state();
    CHECK(state.at("channels").at("ch6").at("busRole") == "group");
    CHECK(state.at("channels").at("ch6").at("out") == before.at("channels").at("ch1").at("out"));
    CHECK(state.at("channels").at("ch1").at("out").empty());
    CHECK(state.at("channels").at("ch1").at("outBus") == "ch6");
    CHECK(state.at("channelOrder").back() == "ch6");
}

TEST_CASE("engine: an old client that sends none of the new fields changes nothing", "[ws165][engine]")
{
    TestEngine e(routingSession());
    ChannelSet fader;
    fader.channelId = ChannelId{1};
    fader.gainDb = -6.0f;
    fader.mute = true;
    fader.out = std::vector<int>{3, 4};
    REQUIRE(e.call(fader).ok);
    SendAdd old;
    old.channelId = ChannelId{1};
    old.toBus = ChannelId{5};
    old.pre = true;
    REQUIRE(e.call(old).ok);
    SendSet level;
    level.channelId = ChannelId{1};
    level.nodeId = makeNodeId(NodeSpace::Host, 1);
    level.gainDb = -20.0f;
    REQUIRE(e.call(level).ok);

    const auto state = e.state();
    CHECK(state.at("channels").at("ch1").at("outBus").is_null());
    CHECK(state.at("channels").at("ch1").at("out") == json::array({3, 4}));
    CHECK(state.at("channels").at("ch5").at("busRole") == "fx");
    const auto& send = state.at("channels").at("ch1").at("sends")[0];
    CHECK(send.at("from") == "pre"); // toma clásica pre, resuelta
    CHECK(send.at("pre") == true);   // la clave de siempre sigue ahí
    CHECK(send.at("gainDb") == -20.0);
}

// --- ciclos que mezclan salida a bus y envíos (correcciones tras la QA) ---

TEST_CASE("routing: out bus that closes a loop through a send is rejected", "[ws165][routing]")
{
    Fixture f;
    const auto c = f.addGroup("C");          // ch6
    REQUIRE(f.run(sendTo(5, c, in())).ok()); // el bus ch5 (B) envía a C, tomando su entrada
    const auto before = f.session;
    CHECK(codeOf(f.run(setOutBus(c, 5))) == ErrorCode::RoutingCycle); // C -> B por outBus cierra B -> C -> B
    CHECK(f.session.channels == before.channels);
    CHECK(f.session.nextId.nd == before.nextId.nd);
    // Sin el envío no hay bucle: la misma orden vale.
    REQUIRE(f.run(SendRemove{ChannelId{5}, f.channel(5).sends[0].id}).ok());
    CHECK(f.run(setOutBus(c, 5)).ok());
}

TEST_CASE("routing: send that closes a loop through an existing out bus is rejected", "[ws165][routing]")
{
    Fixture f;
    const auto g = f.addGroup("G");       // ch6
    const auto h = f.addGroup("H");       // ch7
    REQUIRE(f.run(setOutBus(1, g)).ok()); // A (ch1) -> G
    REQUIRE(f.run(setOutBus(g, h)).ok()); // G -> H por outBus
    REQUIRE(f.run(sendTo(h, 5)).ok());    // H envía a ch5
    const auto sendId = nodeNumber(f.channel(h).sends[0].id);
    const auto before = f.session;

    CHECK(codeOf(f.run(sendTo(h, g))) == ErrorCode::RoutingCycle);       // send.add H -> G cierra G -> H -> G
    CHECK(codeOf(f.run(sendTo(h, g, in()))) == ErrorCode::RoutingCycle); // también con toma intermedia
    SendSet retarget;
    retarget.channelId = ChannelId{h};
    retarget.nodeId = makeNodeId(NodeSpace::Host, sendId);
    retarget.toBus = ChannelId{g};
    CHECK(codeOf(f.run(retarget)) == ErrorCode::RoutingCycle); // send.set {to} igual
    CHECK(f.session.channels == before.channels);
    CHECK(f.session.nextId.nd == before.nextId.nd);
}

TEST_CASE("routing: out bus on itself is rejected and changes nothing", "[ws165][routing]")
{
    Fixture f;
    const auto before = f.session;
    CHECK(codeOf(f.run(setOutBus(1, 1))) == ErrorCode::RoutingBadEndpoint); // un canal de entrada no es un bus
    CHECK(codeOf(f.run(setOutBus(5, 5))) == ErrorCode::RoutingCycle);       // un bus sobre sí mismo
    CHECK(f.session.channels == before.channels);

    TestEngine e(routingSession());
    const auto state = e.state().at("channels");
    CHECK(errorCodeOf(e.call(setOutBus(1, 1))) == "routing.badEndpoint");
    CHECK(errorCodeOf(e.call(setOutBus(5, 5))) == "routing.cycle");
    CHECK(e.state().at("channels") == state);
}
