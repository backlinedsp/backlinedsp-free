// Tests de WS-202: `plugin.load {place}` (rama en paralelo o plugin detras en una orden), union creada por el motor,
// plugin nuevo sin `place` en un canal con ramas y quitar una rama sin camino seco. Codec, editor de sesion, funciones
// puras y un motor real. ASCII en los nombres (ctest/Windows).

#include "Ws025Support.h"
#include "backlinedsp/session/PluginPlacement.h"
#include "backlinedsp/session/StripBridge.h"
#include "engine/SessionEditor.h"
#include "engine/ShowMode.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using json = nlohmann::json;

namespace
{
constexpr InputPort kMain = InputPort::Main;
const Endpoint kIn{EndpointKind::In, 0};
const Endpoint kPre{EndpointKind::Pre, 0};

Endpoint pl(std::uint32_t n)
{
    return {EndpointKind::Plugin, n};
}

Endpoint nd(std::uint32_t n)
{
    return {EndpointKind::Node, n};
}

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

    /// plugin.load en ch1 con `place`; devuelve el resultado.
    EditOutcome load(const PluginPlace& place, std::uint32_t channelId = 1)
    {
        PluginLoad command;
        command.channelId = ChannelId{channelId};
        command.ref = newRef();
        command.place = place;
        return run(command);
    }

    EditOutcome loadPlain(std::uint32_t channelId = 1, std::optional<int> slot = std::nullopt)
    {
        PluginLoad command;
        command.channelId = ChannelId{channelId};
        command.slot = slot;
        command.ref = newRef();
        return run(command);
    }

    static PluginRef newRef()
    {
        PluginRef ref;
        ref.format = PluginFormatId::Vst3;
        ref.uid = "0F1E2D3C4B5A69788796A5B4C3D2E1F0";
        ref.name = "Nuevo";
        return ref;
    }

    SessionModel session = routingSession(); // ch1 = in -> pl1 -> pl2 -> pre (lineal)
    EditionLimits limits;
    SessionEditor editor;
};

PluginPlace after(Endpoint anchor)
{
    return {PluginPlace::Kind::After, anchor};
}

PluginPlace parallelWith(std::uint32_t plugin)
{
    return {PluginPlace::Kind::ParallelWith, pl(plugin)};
}

bool has(const ChannelModel& channel, Endpoint from, Endpoint to, InputPort port = kMain)
{
    return std::find(channel.routing.begin(), channel.routing.end(), ConnectionModel{from, to, port}) !=
           channel.routing.end();
}

std::string codeOf(const EditOutcome& outcome)
{
    REQUIRE(outcome.error.has_value());
    return std::string(toString(outcome.error->code));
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

const char* kRef = R"("ref":{"format":"VST3","uid":"0F1E2D3C4B5A69788796A5B4C3D2E1F0"})";

std::string loadJson(const std::string& extra)
{
    return std::string(R"({"type":"plugin.load","id":170,"data":{"channelId":"ch1",)") + kRef + extra + "}}";
}

/// ch1 tras `parallelWith pl1`: in -> pl1 -> nd1 -> pl2 -> pre e in -> pl3 -> nd1 (pl3 es la rama nueva).
void parallelOnFirst(Fixture& f)
{
    const auto result = f.load(parallelWith(1));
    REQUIRE(result.ok());
}
} // namespace

// --- codec ---

TEST_CASE("codec: plugin load with place round trip", "[ws202][codec]")
{
    const auto parallel = parseAs<PluginLoad>(loadJson(R"(,"place":{"parallelWith":"pl3"})"));
    REQUIRE(parallel.place.has_value());
    CHECK(parallel.place->kind == PluginPlace::Kind::ParallelWith);
    CHECK(parallel.place->anchor == pl(3));
    CHECK_FALSE(parallel.slot.has_value());

    const auto serial = parseAs<PluginLoad>(loadJson(R"(,"place":{"after":"nd4"})"));
    REQUIRE(serial.place.has_value());
    CHECK(serial.place->kind == PluginPlace::Kind::After);
    CHECK(serial.place->anchor == nd(4));
    CHECK(parseAs<PluginLoad>(loadJson(R"(,"place":{"after":"in"})")).place->anchor == kIn);

    for (const auto& command : {parallel, serial})
    {
        const auto text = serialize(ClientMessage{CommandEnvelope{170, command}});
        ErrorInfo error;
        const auto parsed = parseClientMessage(text, error);
        INFO(text);
        REQUIRE(parsed.has_value());
        CHECK(serialize(*parsed) == text);
        const auto back = std::get<PluginLoad>(std::get<CommandEnvelope>(*parsed).command);
        CHECK(back.place == command.place);
    }

    // Sin `place` se escribe como siempre.
    const auto plain = parseAs<PluginLoad>(loadJson(R"(,"slot":1)"));
    CHECK_FALSE(plain.place.has_value());
    const auto text = serialize(ClientMessage{CommandEnvelope{1, plain}});
    CHECK(text.find("place") == std::string::npos);
}

TEST_CASE("codec: plugin load place and slot is bad message", "[ws202][codec]")
{
    CHECK(parseFails(loadJson(R"(,"slot":0,"place":{"after":"in"})")) == ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(loadJson(R"(,"place":{})")) == ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(loadJson(R"(,"place":{"after":"in","parallelWith":"pl1"})")) == ErrorCode::ProtocolBadMessage);
    // `parallelWith: "in"` se lee bien; es el editor quien lo rechaza (routing.badEndpoint, ver place: bad anchor...).
    CHECK(parseAs<PluginLoad>(loadJson(R"(,"place":{"parallelWith":"in"})")).place->anchor == kIn);
    CHECK(parseFails(loadJson(R"(,"place":{"after":"basura"})")) == ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(loadJson(R"(,"place":"in")")) == ErrorCode::ProtocolBadMessage);

    // El editor tambien lo rechaza si el comando llega construido a mano.
    Fixture f;
    const auto before = f.session.channels;
    PluginLoad command;
    command.channelId = ChannelId{1};
    command.slot = 0;
    command.ref = Fixture::newRef();
    command.place = after(kIn);
    CHECK(codeOf(f.run(command)) == "protocol.badMessage");
    CHECK(f.session.channels == before);
}

// --- parallelWith ---

TEST_CASE("place: parallel with middle plugin creates join", "[ws202][place]")
{
    Fixture f;
    const auto result = f.load(parallelWith(1));
    REQUIRE(result.ok());
    const auto data = json::parse(result.data);
    CHECK(data.at("nodeId") == "pl3");
    CHECK(data.at("joinId") == "nd1");

    const auto& ch = f.channel(1);
    CHECK(f.session.nextId.nd == 2);
    REQUIRE(ch.nodes.size() == 1);
    CHECK(ch.nodes[0].kind == HostNodeKind::Sum);
    CHECK(ch.routing.size() == 6);
    CHECK(has(ch, kIn, pl(1)));
    CHECK(has(ch, pl(1), nd(1)));
    CHECK(has(ch, kIn, pl(3)));
    CHECK(has(ch, pl(3), nd(1)));
    CHECK(has(ch, nd(1), pl(2)));
    CHECK(has(ch, pl(2), kPre));
    CHECK_FALSE(has(ch, pl(1), pl(2))); // la union sustituye a la conexion directa
    CHECK(ch.chain.size() == 3);
}

TEST_CASE("place: parallel with last plugin joins at pre", "[ws202][place]")
{
    Fixture f;
    const auto result = f.load(parallelWith(2));
    REQUIRE(result.ok());
    const auto data = json::parse(result.data);
    CHECK(data.at("joinId") == "pre");
    const auto& ch = f.channel(1);
    CHECK(ch.nodes.empty());
    CHECK(f.session.nextId.nd == 1); // no se gasta ningun nodo
    CHECK(has(ch, pl(1), pl(2)));
    CHECK(has(ch, pl(2), kPre));
    CHECK(has(ch, pl(1), pl(3))); // las fuentes de pl2 (pl1) alimentan tambien a la rama nueva
    CHECK(has(ch, pl(3), kPre));
}

TEST_CASE("place: parallel with plugin already in join reuses it", "[ws202][place]")
{
    Fixture f;
    parallelOnFirst(f);
    const auto again = f.load(parallelWith(1)); // pl1 ya sale a nd1: la rama nueva entra ahi
    REQUIRE(again.ok());
    const auto data = json::parse(again.data);
    CHECK(data.at("nodeId") == "pl4");
    CHECK(data.at("joinId") == "nd1");
    const auto& ch = f.channel(1);
    CHECK(ch.nodes.size() == 1);
    CHECK(f.session.nextId.nd == 2);
    CHECK(has(ch, kIn, pl(4)));
    CHECK(has(ch, pl(4), nd(1)));
}

TEST_CASE("place: parallel copies main sources not key", "[ws202][place]")
{
    Fixture f;
    // La key de pl2 viene de la entrada de ch2.
    REQUIRE(f.run(RoutingConnect{ChannelId{1}, {EndpointKind::OtherIn, 2}, pl(2), InputPort::Sidechain}).ok());
    REQUIRE(f.load(parallelWith(2)).ok());
    const auto& ch = f.channel(1);
    CHECK(has(ch, {EndpointKind::OtherIn, 2}, pl(2), InputPort::Sidechain));
    CHECK_FALSE(has(ch, {EndpointKind::OtherIn, 2}, pl(3), InputPort::Sidechain));
    CHECK(std::none_of(ch.routing.begin(), ch.routing.end(),
                       [](const ConnectionModel& c) { return c.to == pl(3) && c.port == InputPort::Sidechain; }));
    CHECK(has(ch, pl(1), pl(3)));

    // Varias fuentes principales se copian todas: in -> pl2 ademas de pl1 -> pl2.
    Fixture g;
    REQUIRE(g.run(RoutingConnect{ChannelId{1}, kIn, pl(2), kMain}).ok());
    REQUIRE(g.load(parallelWith(2)).ok());
    CHECK(has(g.channel(1), kIn, pl(3)));
    CHECK(has(g.channel(1), pl(1), pl(3)));
}

// --- after ---

TEST_CASE("place: after in plugin and node", "[ws202][place]")
{
    Fixture f;
    parallelOnFirst(f); // in -> pl1 / pl3 -> nd1 -> pl2 -> pre

    SECTION("after a plugin")
    {
        REQUIRE(f.load(after(pl(3))).ok()); // pl4: pl3 -> pl4 -> nd1
        const auto& ch = f.channel(1);
        CHECK(has(ch, pl(3), pl(4)));
        CHECK(has(ch, pl(4), nd(1)));
        CHECK_FALSE(has(ch, pl(3), nd(1)));
        CHECK(has(ch, kIn, pl(3)));
    }
    SECTION("after a node")
    {
        REQUIRE(f.load(after(nd(1))).ok()); // pl4: nd1 -> pl4 -> pl2
        const auto& ch = f.channel(1);
        CHECK(has(ch, nd(1), pl(4)));
        CHECK(has(ch, pl(4), pl(2)));
        CHECK_FALSE(has(ch, nd(1), pl(2)));
    }
    SECTION("after the input takes all the main destinations of the input")
    {
        REQUIRE(f.load(after(kIn)).ok()); // pl4: in -> pl4 -> {pl1, pl3}
        const auto& ch = f.channel(1);
        CHECK(has(ch, kIn, pl(4)));
        CHECK(has(ch, pl(4), pl(1)));
        CHECK(has(ch, pl(4), pl(3)));
        CHECK_FALSE(has(ch, kIn, pl(1)));
        CHECK_FALSE(has(ch, kIn, pl(3)));
    }
    SECTION("a key cable of the anchor stays where it was")
    {
        REQUIRE(f.run(RoutingConnect{ChannelId{1}, pl(3), pl(2), InputPort::Sidechain}).ok());
        REQUIRE(f.load(after(pl(3))).ok());
        CHECK(has(f.channel(1), pl(3), pl(2), InputPort::Sidechain));
    }
}

TEST_CASE("place: after in linear channel keeps it linear", "[ws202][place]")
{
    Fixture f;
    REQUIRE(f.load(after(kIn)).ok());
    CHECK(f.channel(1).routing.empty());
    REQUIRE(f.channel(1).chain.size() == 3);
    CHECK(f.channel(1).chain[0] == PluginId{3});

    REQUIRE(f.load(after(pl(1))).ok()); // pl4 entre pl1 y pl2
    CHECK(f.channel(1).routing.empty());
    const std::vector<PluginId> expected{PluginId{3}, PluginId{1}, PluginId{4}, PluginId{2}};
    CHECK(f.channel(1).chain == expected);

    // Un nodo no existe en un canal lineal.
    CHECK(codeOf(f.load(after(nd(1)))) == "notFound.node");
    CHECK(f.channel(1).chain.size() == 4);
}

// --- sin place ---

TEST_CASE("place: default in branched channel goes before fader", "[ws202][place]")
{
    Fixture f;
    REQUIRE(f.load(parallelWith(2)).ok()); // pl1 -> pl2 -> pre y pl1 -> pl3 -> pre
    const auto result = f.loadPlain();     // pl4
    REQUIRE(result.ok());
    const auto& ch = f.channel(1);
    CHECK(json::parse(result.data).at("nodeId") == "pl4");
    CHECK_FALSE(json::parse(result.data).contains("joinId"));
    CHECK(has(ch, pl(2), pl(4)));
    CHECK(has(ch, pl(3), pl(4)));
    CHECK(has(ch, pl(4), kPre));
    CHECK_FALSE(has(ch, pl(2), kPre));
    CHECK_FALSE(has(ch, pl(3), kPre));

    // Con `slot` en un canal con ramas: ocupa el hueco de la cadena y tambien queda conectado.
    REQUIRE(f.loadPlain(1, 0).ok()); // pl5
    CHECK(f.channel(1).chain[0] == PluginId{5});
    CHECK(has(f.channel(1), pl(4), pl(5)));
    CHECK(has(f.channel(1), pl(5), kPre));
}

TEST_CASE("place: plugin copy into branched channel is connected", "[ws202][place]")
{
    Fixture f;
    REQUIRE(f.load(parallelWith(2)).ok());
    const auto copy = f.run(PluginCopy{PluginId{1}, ChannelId{1}, std::nullopt}); // pl4
    REQUIRE(copy.ok());
    const auto& ch = f.channel(1);
    CHECK(has(ch, pl(2), pl(4)));
    CHECK(has(ch, pl(3), pl(4)));
    CHECK(has(ch, pl(4), kPre));
    CHECK(ch.chain.size() == 4);

    // En un canal lineal sigue siendo lo de siempre.
    Fixture g;
    REQUIRE(g.run(PluginCopy{PluginId{1}, ChannelId{1}, 0}).ok());
    CHECK(g.channel(1).routing.empty());
    CHECK(g.channel(1).chain.size() == 3);
}

// --- errores ---

TEST_CASE("place: bad anchor leaves session unchanged", "[ws202][place]")
{
    Fixture f;
    REQUIRE(f.run(PluginLoad{ChannelId{2}, std::nullopt, Fixture::newRef(), std::nullopt}).ok()); // pl3 en ch2
    const auto channels = f.session.channels;
    const auto plugins = f.session.plugins.size();
    const auto ids = f.session.nextId;
    const auto expectNothing = [&]
    {
        CHECK(f.session.channels == channels);
        CHECK(f.session.plugins.size() == plugins);
        CHECK(f.session.nextId.pl == ids.pl);
        CHECK(f.session.nextId.nd == ids.nd);
    };

    CHECK(codeOf(f.load(parallelWith(99))) == "notFound.node");
    expectNothing();
    CHECK(codeOf(f.load(parallelWith(3))) == "routing.badEndpoint"); // de otro canal
    expectNothing();
    CHECK(codeOf(f.load(after(pl(3)))) == "routing.badEndpoint");
    CHECK(codeOf(f.load(after(kPre))) == "routing.badEndpoint");
    CHECK(codeOf(f.load(after({EndpointKind::Trim, 0}))) == "routing.badEndpoint");
    CHECK(codeOf(f.load(after({EndpointKind::OtherIn, 2}))) == "routing.badEndpoint");
    CHECK(codeOf(f.load(after(nd(9)))) == "notFound.node");
    CHECK(codeOf(f.load({PluginPlace::Kind::ParallelWith, kIn})) == "routing.badEndpoint");
    CHECK(codeOf(f.load(parallelWith(1), 77)) == "notFound.channel");
    expectNothing();

    // Un plugin sin destino principal no admite rama en paralelo (y la sesion no cambia).
    REQUIRE(f.run(RoutingConnect{ChannelId{1}, kIn, pl(2), kMain}).ok()); // pasa a forma libre
    REQUIRE(f.run(RoutingDisconnect{ChannelId{1}, pl(2), kPre, kMain}).ok());
    const auto freeChannels = f.session.channels;
    CHECK(codeOf(f.load(parallelWith(2))) == "routing.badEndpoint");
    CHECK(f.session.channels == freeChannels);
    CHECK(f.session.nextId.pl == ids.pl);

    // Sin cupo de plugins: tampoco cambia nada.
    Fixture limited(EditionLimits{EditionLimits::kUnlimited, 2, EditionLimits::kUnlimited});
    const auto before = limited.session.channels;
    CHECK(codeOf(limited.load(parallelWith(1))) == "limit.pluginInstances");
    CHECK(limited.session.channels == before);
    CHECK(limited.session.nextId.nd == 1);
}

// --- quitar ---

TEST_CASE("unlink: removing branch leaves no dry path", "[ws202][unlink]")
{
    Fixture f;
    parallelOnFirst(f); // in -> pl1 / pl3 -> nd1 -> pl2 -> pre
    REQUIRE(f.run(PluginRemove{PluginId{3}}).ok());
    const auto& ch = f.channel(1);
    // Nada une la entrada con la union: la rama que queda es pl1 y la union (con una sola entrada) se deshizo.
    CHECK(std::none_of(ch.routing.begin(), ch.routing.end(),
                       [](const ConnectionModel& c) { return c.from == kIn && c.to == nd(1); }));
    CHECK(ch.nodes.empty());
    CHECK(has(ch, kIn, pl(1)));
    CHECK(has(ch, pl(1), pl(2)));
    CHECK(has(ch, pl(2), kPre));
    CHECK(ch.routing.size() == 3);

    // Rama que acaba en `pre`: no se suma la fuente seca al pre.
    Fixture g;
    REQUIRE(g.load(parallelWith(2)).ok()); // pl1 -> pl2 -> pre y pl1 -> pl3 -> pre
    REQUIRE(g.run(PluginRemove{PluginId{3}}).ok());
    CHECK_FALSE(has(g.channel(1), pl(1), kPre));
    CHECK(has(g.channel(1), pl(2), kPre));
    CHECK(has(g.channel(1), pl(1), pl(2)));
}

TEST_CASE("unlink: join with one input collapses", "[ws202][unlink]")
{
    Fixture f;
    parallelOnFirst(f);
    REQUIRE(f.run(PluginRemove{PluginId{1}}).ok()); // queda la rama de pl3
    auto& ch = f.channel(1);
    CHECK(ch.nodes.empty());
    CHECK(has(ch, kIn, pl(3)));
    CHECK(has(ch, pl(3), pl(2)));
    CHECK(has(ch, pl(2), kPre));
    CHECK(ch.routing.size() == 3);

    // Si de la union sale un cable de key, se conserva.
    Fixture g;
    parallelOnFirst(g);
    REQUIRE(g.run(RoutingConnect{ChannelId{1}, nd(1), pl(2), InputPort::Sidechain}).ok());
    REQUIRE(g.run(PluginRemove{PluginId{3}}).ok());
    CHECK(g.channel(1).nodes.size() == 1);
    CHECK(has(g.channel(1), pl(1), nd(1)));
    CHECK(has(g.channel(1), nd(1), pl(2), InputPort::Sidechain));
}

TEST_CASE("unlink: serial removal still bridges", "[ws202][unlink]")
{
    // Canal libre sencillo: in -> pl1 -> pl2 -> pre. Quitar pl1 une in con pl2.
    ChannelModel ch;
    ch.id = ChannelId{1};
    ch.chain = {PluginId{1}, PluginId{2}};
    ch.routing = {{kIn, pl(1), kMain}, {pl(1), pl(2), kMain}, {pl(2), kPre, kMain}};
    unlinkPlugin(ch, PluginId{1});
    CHECK(ch.routing.size() == 2);
    CHECK(has(ch, kIn, pl(2)));
    CHECK(has(ch, pl(2), kPre));

    // La cola de una rama en serie no deja la otra rama sola: in -> a -> b -> nd1, in -> c -> nd1.
    ChannelModel branched;
    branched.id = ChannelId{1};
    branched.nodes = {{makeNodeId(NodeSpace::Host, 1), HostNodeKind::Sum}};
    branched.routing = {{kIn, pl(1), kMain}, {pl(1), pl(2), kMain}, {pl(2), nd(1), kMain},
                        {kIn, pl(3), kMain}, {pl(3), nd(1), kMain}, {nd(1), kPre, kMain}};
    unlinkPlugin(branched, PluginId{2}); // el destino es una union con mas entradas, pero pl1 sólo alimentaba a pl2
    CHECK(has(branched, pl(1), nd(1)));
    CHECK(has(branched, pl(3), nd(1)));
    CHECK(branched.nodes.size() == 1);

    // Un canal lineal no tiene routing que tocar.
    ChannelModel linear;
    linear.chain = {PluginId{1}};
    unlinkPlugin(linear, PluginId{1});
    CHECK(linear.routing.empty());
}

// --- SHOW y motor real ---

TEST_CASE("place: show mode locks plugin load with place", "[ws202][show]")
{
    PluginLoad command;
    command.place = after(kIn);
    CHECK(isLockedByShowMode(command));
}

TEST_CASE("engine: failed place changes nothing", "[ws202][engine]")
{
    TestEngine e(routingSession());
    const auto before = e.state();
    const auto revision = e.client.lastStateFull()->revision;

    PluginLoad bad;
    bad.channelId = ChannelId{1};
    bad.ref = Fixture::newRef();
    bad.place = parallelWith(99);
    const auto failed = e.call(bad);
    CHECK_FALSE(failed.ok);
    CHECK(errorCodeOf(failed) == "notFound.node");
    CHECK(failed.revision == revision);
    const auto after1 = e.state();
    CHECK(e.client.lastStateFull()->revision == revision);
    CHECK(after1.at("channels") == before.at("channels"));
    CHECK(after1.at("plugins") == before.at("plugins"));

    // La orden buena recibe los mismos ids que habria recibido sin el fallo.
    bad.place = parallelWith(1);
    const auto ok = e.call(bad);
    REQUIRE(ok.ok);
    const auto data = json::parse(ok.data);
    CHECK(data.at("nodeId") == "pl3");
    CHECK(data.at("joinId") == "nd1");
    const auto state = e.state();
    CHECK(state.at("channels").at("ch1").at("chain").size() == 3);
}

// --- correcciones tras QA ---

TEST_CASE("place: place and slot is bad message in the editor", "[ws202][place]")
{
    Fixture f;
    const auto before = f.session;
    PluginLoad command;
    command.channelId = ChannelId{1};
    command.slot = 1;
    command.ref = Fixture::newRef();
    command.place = parallelWith(1);
    CHECK(codeOf(f.run(command)) == "protocol.badMessage");
    CHECK(f.session.channels == before.channels);
    CHECK(f.session.plugins.size() == before.plugins.size());
    CHECK(f.session.nextId.pl == before.nextId.pl);
}

TEST_CASE("unlink: other input into the join is not derived from the source so it bridges", "[ws202][unlink]")
{
    // in -> pl1 -> pre y ch2.in -> pre: sin puente el canal quedaria mudo.
    ChannelModel ch;
    ch.id = ChannelId{1};
    ch.chain = {PluginId{1}};
    const Endpoint ch2In{EndpointKind::OtherIn, 2};
    ch.routing = {{kIn, pl(1), kMain}, {pl(1), kPre, kMain}, {ch2In, kPre, kMain}};
    unlinkPlugin(ch, PluginId{1});
    CHECK(has(ch, kIn, kPre));
    CHECK(has(ch, ch2In, kPre));
    CHECK(ch.routing.size() == 2);
}

TEST_CASE("unlink: key branch intentionally dry keeps both bridges", "[ws202][unlink]")
{
    // in -> pl1, pl1 -> pl2, pl1 -> nd1, pl2 -> nd1, nd1 -> pre. pl2 deriva de `in` sólo a traves de pl1.
    ChannelModel ch;
    ch.id = ChannelId{1};
    ch.chain = {PluginId{1}, PluginId{2}};
    ch.nodes = {{makeNodeId(NodeSpace::Host, 1), HostNodeKind::Sum}};
    ch.routing = {
        {kIn, pl(1), kMain}, {pl(1), pl(2), kMain}, {pl(1), nd(1), kMain}, {pl(2), nd(1), kMain}, {nd(1), kPre, kMain}};
    unlinkPlugin(ch, PluginId{1});
    CHECK(has(ch, kIn, pl(2)));
    CHECK(has(ch, kIn, nd(1)));
    CHECK(has(ch, pl(2), nd(1)));
    CHECK(has(ch, nd(1), kPre));
    CHECK(ch.routing.size() == 4);
}

TEST_CASE("unlink: sibling branches share the source so the removed branch does not bridge", "[ws202][unlink]")
{
    ChannelModel ch;
    ch.id = ChannelId{1};
    ch.nodes = {{makeNodeId(NodeSpace::Host, 1), HostNodeKind::Sum}};
    ch.routing = {
        {kIn, pl(1), kMain}, {pl(1), nd(1), kMain}, {kIn, pl(2), kMain}, {pl(2), nd(1), kMain}, {nd(1), kPre, kMain}};
    unlinkPlugin(ch, PluginId{1});
    CHECK(ch.nodes.empty()); // la union con una sola entrada se deshizo
    CHECK(has(ch, kIn, pl(2)));
    CHECK(has(ch, pl(2), kPre));
    CHECK(ch.routing.size() == 2);
}

TEST_CASE("unlink: join left without inputs disappears", "[ws202][unlink]")
{
    ChannelModel ch;
    ch.id = ChannelId{1};
    ch.nodes = {{makeNodeId(NodeSpace::Host, 1), HostNodeKind::Sum}};
    ch.routing = {{kIn, pl(2), kMain}, {pl(2), kPre, kMain}, {pl(1), nd(1), kMain}, {nd(1), kPre, kMain}};
    unlinkPlugin(ch, PluginId{1}); // pl1 no tenia fuente: nd1 se queda sin nada
    CHECK(ch.nodes.empty());
    CHECK(ch.routing.size() == 2);
    CHECK(has(ch, pl(2), kPre));
}

TEST_CASE("place: loose ends still get connected to pre", "[ws202][place]")
{
    Fixture f;
    REQUIRE(f.run(RoutingConnect{ChannelId{1}, kIn, pl(2), kMain}).ok());
    REQUIRE(f.run(RoutingDisconnect{ChannelId{1}, pl(2), kPre, kMain}).ok()); // pre sin entradas; pl2 sin destino

    SECTION("default with pre without inputs")
    {
        REQUIRE(f.loadPlain().ok()); // pl3
        CHECK(has(f.channel(1), pl(3), kPre));
    }
    SECTION("after a plugin without main output")
    {
        REQUIRE(f.load(after(pl(2))).ok()); // pl3
        CHECK(has(f.channel(1), pl(2), pl(3)));
        CHECK(has(f.channel(1), pl(3), kPre));
    }
}
