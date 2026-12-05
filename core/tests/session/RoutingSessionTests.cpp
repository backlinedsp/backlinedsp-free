// Tests de WS-024: claves de routing libre en la sesion (ADR-0006 anexo E), color y tecla de snapshot, niveles de
// envio, validacion al cargar, puente con graph/ y proyeccion en state.full. Nombres de test en ASCII (ctest/Windows).

#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/session/StripBridge.h"
#include "engine/StateDocument.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;
using namespace backlinedsp;

namespace
{
using json = nlohmann::json;

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

std::string annexText()
{
    return readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / ".." / "session" / "fixtures" /
                   "annex-e-routing.backline");
}

std::string baseText()
{
    return readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline");
}

SessionParseResult parseJson(const json& value)
{
    return parseSession(value.dump());
}

bool hasIssue(const SessionParseResult& result, std::string_view code)
{
    return std::any_of(result.issues.begin(), result.issues.end(),
                       [&](const SessionIssue& i) { return i.code == code; });
}

const ChannelModel& channelOf(const SessionModel& session, std::uint32_t id)
{
    for (const auto& c : session.channels)
        if (c.id.value == id)
            return c;
    FAIL("canal inexistente");
    return session.channels.front();
}

SessionModel annexSession()
{
    const auto result = parseSession(annexText());
    REQUIRE(result.session.has_value());
    REQUIRE(result.issues.empty());
    return *result.session;
}

RackLayout layoutOf(const SessionModel& session)
{
    RackLayout rack;
    for (const auto& channel : session.channels)
        rack.channels.push_back(toStripDescription(channel, session));
    return rack;
}
} // namespace

TEST_CASE("ws024 annex E channel loads with sends nodes routing and sidechain", "[session][routing]")
{
    const auto session = annexSession();
    const auto& ch2 = channelOf(session, 2);
    REQUIRE(ch2.sends.size() == 2);
    CHECK(ch2.sends[0].id == makeNodeId(NodeSpace::Host, 7));
    CHECK(ch2.sends[0].toBus == ChannelId{4});
    CHECK(ch2.sends[0].gainDb == -12.0f);
    CHECK_FALSE(ch2.sends[0].pre);
    CHECK(ch2.sends[1].toSidechain == PluginId{9});
    CHECK_FALSE(ch2.sends[1].toBus.isValid());
    REQUIRE(ch2.nodes.size() == 1);
    CHECK(ch2.nodes[0].kind == HostNodeKind::Sum);
    REQUIRE(ch2.routing.size() == 6);
    CHECK(ch2.routing[5].from == Endpoint{EndpointKind::OtherIn, 1});
    CHECK(ch2.routing[5].to == Endpoint{EndpointKind::Plugin, 4});
    CHECK(ch2.routing[5].port == InputPort::Sidechain);
    CHECK(ch2.routing[4].to == Endpoint{EndpointKind::Pre, 0});
    CHECK(session.plugins[1].sidechainChannels == 2);
    CHECK(session.nextId.nd == 9);
}

TEST_CASE("ws024 annex E session round trip is a fixed point", "[session][routing]")
{
    const auto first = parseSession(annexText());
    REQUIRE(first.session.has_value());
    const auto saved = serializeSession(*first.session);
    const auto second = parseSession(saved);
    REQUIRE(second.session.has_value());
    CHECK(second.issues.empty());
    CHECK(serializeSession(*second.session) == saved);
    CHECK(json::parse(saved) == json::parse(annexText()));
}

TEST_CASE("ws024 bus channel round trip omits in and keeps kind and width", "[session][routing]")
{
    const auto session = annexSession();
    const auto& bus = channelOf(session, 4);
    CHECK(bus.kind == ChannelKind::Bus);
    CHECK(bus.busWidth == 2);
    CHECK(bus.in.empty());
    const auto saved = json::parse(serializeSession(session));
    const auto& jsonBus = saved.at("channels").at(2);
    CHECK(jsonBus.at("kind") == "bus");
    CHECK(jsonBus.at("busWidth") == 2);
    CHECK_FALSE(jsonBus.contains("in"));
}

TEST_CASE("ws024 linear channel is written exactly as before", "[session][routing]")
{
    const auto parsed = parseSession(baseText());
    REQUIRE(parsed.session.has_value());
    const auto saved = nlohmann::ordered_json::parse(serializeSession(*parsed.session)); // conserva el orden de claves
    for (const auto& channel : saved.at("channels"))
    {
        std::vector<std::string> keys;
        for (auto it = channel.begin(); it != channel.end(); ++it)
            keys.push_back(it.key());
        CHECK(keys == std::vector<std::string>{"id", "name", "color", "in", "out", "gainDb", "mute", "chain"});
    }
    CHECK_FALSE(saved.at("nextId").contains("nd"));
    for (const auto& snapshot : saved.at("snapshots"))
    {
        CHECK_FALSE(snapshot.contains("color"));
        CHECK_FALSE(snapshot.contains("keyTrigger"));
        CHECK_FALSE(snapshot.contains("sends"));
    }
    CHECK(json::parse(saved.dump()) == json::parse(baseText()));
    // Y el texto es un punto fijo, igual que antes de WS-024.
    const auto text = serializeSession(*parsed.session);
    CHECK(serializeSession(*parseSession(text).session) == text);
}

TEST_CASE("ws024 send to a missing target is dropped with an issue", "[session][routing][validation]")
{
    auto doc = json::parse(annexText());
    doc["channels"][1]["sends"][0]["to"] = "ch77";           // no existe
    doc["channels"][1]["sends"][1]["to"] = "pl99:sidechain"; // plugin inexistente
    const auto result = parseJson(doc);
    REQUIRE(result.session.has_value());
    CHECK(hasIssue(result, "session.danglingReference"));
    CHECK(channelOf(*result.session, 2).sends.empty());
    CHECK(channelOf(*result.session, 2).routing.size() == 6); // el resto carga
}

TEST_CASE("ws024 send to a channel that is not a bus is dropped", "[session][routing][validation]")
{
    auto doc = json::parse(annexText());
    doc["channels"][1]["sends"][0]["to"] = "ch1"; // canal de entrada
    const auto result = parseJson(doc);
    REQUIRE(result.session.has_value());
    CHECK(hasIssue(result, "session.danglingReference"));
    CHECK(channelOf(*result.session, 2).sends.size() == 1);
}

TEST_CASE("ws024 routing that references a missing plugin is dropped", "[session][routing][validation]")
{
    auto doc = json::parse(annexText());
    doc["channels"][1]["routing"].push_back({{"from", "in"}, {"to", "pl50"}});
    doc["channels"][1]["routing"].push_back({{"from", "ch9.in"}, {"to", "pl3"}});
    doc["channels"][1]["routing"].push_back({{"from", "nd44"}, {"to", "pre"}});
    const auto result = parseJson(doc);
    REQUIRE(result.session.has_value());
    CHECK(std::count_if(result.issues.begin(), result.issues.end(),
                        [](const SessionIssue& i) { return i.code == "session.danglingReference"; }) == 3);
    CHECK(channelOf(*result.session, 2).routing.size() == 6);
}

TEST_CASE("ws024 sidechain port toward a plugin without sidechain is dropped", "[session][routing][validation]")
{
    auto doc = json::parse(annexText());
    doc["plugins"][1]["sidechainChannels"] = 0; // pl4 declara que no tiene bus
    doc["plugins"][2]["sidechainChannels"] = 0; // pl9 tampoco
    const auto result = parseJson(doc);
    REQUIRE(result.session.has_value());
    CHECK(hasIssue(result, "session.sidechainPort"));
    const auto& ch2 = channelOf(*result.session, 2);
    CHECK(ch2.routing.size() == 5);
    CHECK(ch2.sends.size() == 1);

    // Sin la clave no se sabe: se acepta.
    auto unknown = json::parse(annexText());
    unknown["plugins"][1].erase("sidechainChannels");
    const auto accepted = parseJson(unknown);
    REQUIRE(accepted.session.has_value());
    CHECK(channelOf(*accepted.session, 2).routing.size() == 6);
    CHECK_FALSE(accepted.session->plugins[1].sidechainChannels.has_value());
}

TEST_CASE("ws024 bus with in loses it and warns", "[session][routing][validation]")
{
    auto doc = json::parse(annexText());
    doc["channels"][2]["in"] = json::array({5, 6});
    const auto result = parseJson(doc);
    REQUIRE(result.session.has_value());
    CHECK(hasIssue(result, "session.busHasInput"));
    CHECK(channelOf(*result.session, 4).in.empty());
    CHECK(channelOf(*result.session, 4).kind == ChannelKind::Bus);
}

TEST_CASE("ws024 duplicate node ids drop the second one", "[session][routing][validation]")
{
    // nd7 ya es un envio de ch2: como nodo (que se lee antes que los envios) gana, y el envio repetido se descarta.
    auto doc = json::parse(annexText());
    doc["channels"][1]["nodes"].push_back({{"id", "nd7"}, {"kind", "sum"}});
    const auto result = parseJson(doc);
    REQUIRE(result.session.has_value());
    CHECK(hasIssue(result, "session.duplicateNode"));
    const auto& ch2 = channelOf(*result.session, 2);
    CHECK(ch2.nodes.size() == 2);
    REQUIRE(ch2.sends.size() == 1);
    CHECK(ch2.sends[0].id == makeNodeId(NodeSpace::Host, 8));

    // Los ids nd son de toda la sesion: nd5 en ch1 (que se lee primero) deja sin nd5 a ch2.
    auto cross = json::parse(annexText());
    cross["channels"][0]["nodes"] = json::array({{{"id", "nd5"}, {"kind", "sum"}}});
    const auto crossResult = parseJson(cross);
    REQUIRE(crossResult.session.has_value());
    CHECK(hasIssue(crossResult, "session.duplicateNode"));
    CHECK(channelOf(*crossResult.session, 1).nodes.size() == 1);
    CHECK(channelOf(*crossResult.session, 2).nodes.empty());
}

TEST_CASE("ws024 node above nextId nd raises the counter with a warning", "[session][routing][validation]")
{
    auto doc = json::parse(annexText());
    doc["nextId"]["nd"] = 5; // hay nd5, nd7 y nd8
    const auto result = parseJson(doc);
    REQUIRE(result.session.has_value());
    CHECK(hasIssue(result, "session.ndAboveNext"));
    CHECK(result.session->nextId.nd == 9);
    CHECK(channelOf(*result.session, 2).sends.size() == 2); // no se descarta nada
}

TEST_CASE("ws024 nextId nd is derived written and omitted when 1", "[session][routing]")
{
    auto doc = json::parse(annexText());
    doc["nextId"].erase("nd");
    const auto derived = parseJson(doc);
    REQUIRE(derived.session.has_value());
    CHECK(derived.issues.empty());
    CHECK(derived.session->nextId.nd == 9); // max nd8 + 1
    CHECK(json::parse(serializeSession(*derived.session)).at("nextId").at("nd") == 9);

    SessionModel empty;
    CHECK(empty.nextId.nd == 1);
    CHECK_FALSE(json::parse(serializeSession(empty)).at("nextId").contains("nd"));
}

TEST_CASE("ws024 malformed routing items are discarded without failing the load", "[session][routing][validation]")
{
    auto doc = json::parse(annexText());
    doc["channels"][1]["sends"].push_back({{"id", "send1"}, {"to", "ch4"}});
    doc["channels"][1]["sends"].push_back({{"id", "nd30"}, {"to", "somewhere"}});
    doc["channels"][1]["nodes"].push_back({{"id", "nd31"}, {"kind", "mixer"}});
    doc["channels"][1]["routing"].push_back({{"from", "in"}, {"to", "elsewhere"}});
    doc["channels"][1]["routing"].push_back({{"from", "in"}, {"to", "pl3"}, {"port", "side"}});
    doc["channels"][1]["routing"].push_back({{"from", "pre"}, {"to", "in"}}); // sin sentido
    const auto result = parseJson(doc);
    REQUIRE(result.session.has_value());
    // WS-195 (e): antes eran 6 Warning (todo lo malformado se descartaba). Ahora lo DESCONOCIDO se conserva (no es
    // inválido) y deja un Info `session.foreignKept` en vez del Warning: el envío a «somewhere», el nodo «mixer», la
    // conexión a «elsewhere» y el puerto «side». Siguen siendo Warning el envío sin id legible (`send1`) y la conexión
    // sin sentido (pre -> in). Y los ids nd30 y nd31 de lo desconocido quedan reservados, así que el nextId.nd del
    // archivo (9) se sube con el aviso de siempre
    // (`session.ndAboveNext`): 7 en total (2 + 4 + 1).
    // WS-195 (f): y el aviso único `session.foreignDataKept` (Warning) porque la sesión trae cosas desconocidas: antes
    // 7, ahora 8.
    CHECK(result.issues.size() == 8);
    const auto kind = [&](IssueSeverity severity, const char* code)
    {
        int n = 0;
        for (const auto& issue : result.issues)
            n += issue.severity == severity && issue.code == code ? 1 : 0;
        return n;
    };
    CHECK(kind(IssueSeverity::Info, "session.foreignKept") == 4);
    CHECK(kind(IssueSeverity::Warning, "session.foreignDataKept") == 1);
    CHECK(kind(IssueSeverity::Warning, "session.ndAboveNext") == 1);
    CHECK(kind(IssueSeverity::Warning, "session.invalidId") == 1);
    CHECK(kind(IssueSeverity::Warning, "session.invalidConnection") == 1);
    CHECK(result.session->nextId.nd == 32); // por encima de nd31
    const auto& ch2 = channelOf(*result.session, 2);
    CHECK(ch2.sends.size() == 2);
    CHECK(ch2.nodes.size() == 1);
    CHECK(ch2.routing.size() == 6);
    CHECK(ch2.foreign.sends.size() == 1);
    CHECK(ch2.foreign.nodes.size() == 1);
    CHECK(ch2.foreign.routing.size() == 2);
}

TEST_CASE("ws024 snapshot color key trigger and sends round trip", "[session][routing][snapshot]")
{
    const auto session = annexSession();
    REQUIRE(session.snapshots.size() == 1);
    const auto& snapshot = session.snapshots[0];
    CHECK(snapshot.color == "#E0A030");
    CHECK(snapshot.keyTrigger == "F1");
    REQUIRE(snapshot.sends.size() == 2);
    CHECK(snapshot.sends[0].node == makeNodeId(NodeSpace::Host, 7));
    CHECK(snapshot.sends[0].gainDb == -6.0f);
    CHECK(snapshot.sends[1].mute);

    auto copy = session;
    copy.snapshots[0].keyTrigger = "ctrl+1";
    copy.snapshots[0].color.clear();
    const auto again = parseSession(serializeSession(copy));
    REQUIRE(again.session.has_value());
    CHECK(again.session->snapshots[0].keyTrigger == "ctrl+1");
    CHECK(again.session->snapshots[0].color.empty());
    CHECK_FALSE(json::parse(serializeSession(copy)).at("snapshots").at(0).contains("color"));
}

TEST_CASE("ws024 invalid snapshot color and dangling snapshot sends are dropped", "[session][routing][snapshot]")
{
    auto doc = json::parse(annexText());
    doc["snapshots"][0]["color"] = "red";
    doc["snapshots"][0]["sends"]["nd99"] = {{"gainDb", 0.0}, {"mute", false}};
    const auto result = parseJson(doc);
    REQUIRE(result.session.has_value());
    CHECK(hasIssue(result, "session.invalidColor"));
    CHECK(hasIssue(result, "session.danglingReference"));
    CHECK(result.session->snapshots[0].color.empty());
    CHECK(result.session->snapshots[0].sends.size() == 2);
}

TEST_CASE("ws024 endpoint and host node text round trips", "[session][routing][bridge]")
{
    for (const char* text : {"in", "pre", "trim", "ch1.in", "ch12.in", "pl3", "nd5"})
    {
        const auto endpoint = parseEndpoint(text);
        REQUIRE(endpoint.has_value());
        CHECK(endpointToString(*endpoint) == text);
    }
    for (const char* bad : {"", "out", "ch.in", "ch0.in", "pl0", "pl", "nd", "nd0", "nd-1", "ndx", "nd16777216", "ch1"})
        CHECK_FALSE(parseEndpoint(bad).has_value());
    CHECK(hostNodeToString(*parseHostNodeId("nd7")) == "nd7");
    CHECK(parseHostNodeId("nd7") == makeNodeId(NodeSpace::Host, 7));
    CHECK_FALSE(parseHostNodeId("pl7").has_value());
}

TEST_CASE("ws024 bridge maps the annex E channel to a strip and back", "[session][routing][bridge]")
{
    const auto session = annexSession();
    const auto& ch2 = channelOf(session, 2);
    const ChannelStrip strip = toStripDescription(ch2, session);
    CHECK(strip.sends.size() == 2);
    CHECK(strip.sends[1].toSidechain == PluginId{9});
    REQUIRE(strip.nodes.size() == 1);
    CHECK(strip.nodes[0].kind == NodeKind::Sum);
    CHECK(strip.nodes[0].channel == ChannelId{2});
    REQUIRE(strip.routing.size() == 6);
    CHECK(strip.routing[0].from == makeNodeId(NodeSpace::ChannelInput, 2));
    CHECK(strip.routing[4].to == makeNodeId(NodeSpace::ChannelPre, 2));
    CHECK(strip.routing[5].from == makeNodeId(NodeSpace::ChannelInput, 1));
    CHECK(strip.routing[5].toPort == InputPort::Sidechain);
    CHECK(classifyChannel(strip) == ChannelShape::HostNodes);
    CHECK(classifyChannel(toLinearForm(strip)) == classifyChannel(strip));
    CHECK(applyStrip(ch2, strip) == ch2);

    const ChannelStrip bus = toStripDescription(channelOf(session, 4), session);
    CHECK(bus.kind == ChannelKind::Bus);
    CHECK(bus.inputs.empty());
    CHECK(applyStrip(channelOf(session, 4), bus) == channelOf(session, 4));

    // La descripcion completa del rack se compila a un grafo coherente: todas las conexiones tienen sus nodos.
    const auto desc = describeRack(layoutOf(session));
    for (const auto& c : desc.connections)
    {
        CHECK(std::any_of(desc.nodes.begin(), desc.nodes.end(), [&](const NodeDesc& n) { return n.id == c.from; }));
        CHECK(std::any_of(desc.nodes.begin(), desc.nodes.end(), [&](const NodeDesc& n) { return n.id == c.to; }));
    }
}

TEST_CASE("ws024 anexo E properties hold for linear channels of the session", "[session][routing][bridge]")
{
    auto session = annexSession();
    // Dos canales lineales: uno con envio post a bus y otro con envio pre a la key de pl9.
    ChannelModel linear = channelOf(session, 1);
    linear.chain = {PluginId{3}};
    linear.sends.push_back({makeNodeId(NodeSpace::Host, 20), ChannelId{4}, PluginId{}, false, -3.0f, false});
    linear.sends.push_back({makeNodeId(NodeSpace::Host, 21), ChannelId{}, PluginId{9}, true, 0.0f, true});
    session.channels[0] = linear;
    session.channels.erase(session.channels.begin() + 1); // ch2 (libre) sale: sólo quedan ch1 y el bus ch4

    const RackLayout linearRack = layoutOf(session);
    RackLayout freeRack = linearRack;
    for (auto& strip : freeRack.channels)
        strip = toFreeForm(strip);

    for (std::size_t i = 0; i < linearRack.channels.size(); ++i)
    {
        const auto& s = linearRack.channels[i];
        CHECK(toLinearForm(toFreeForm(s)) == s);                       // propiedad 3
        CHECK(classifyChannel(toFreeForm(s)) == ChannelShape::Linear); // coincide en ambas formas
        CHECK(classifyChannel(toLinearForm(freeRack.channels[i])) == classifyChannel(freeRack.channels[i]));
    }
    CHECK(describeRack(freeRack) == describeRack(linearRack));   // propiedad 2
    CHECK(describeRack(linearRack) == describeRack(linearRack)); // propiedad 1

    // Via el modelo de sesion: modelo -> strip libre -> strip lineal -> modelo.
    const auto roundTripped =
        applyStrip(session.channels[0], toLinearForm(toFreeForm(toStripDescription(session.channels[0], session))));
    CHECK(roundTripped == session.channels[0]);
}

TEST_CASE("ws024 anexo E classification examples through the session model", "[session][routing][bridge]")
{
    SessionModel session;
    session.channels.resize(2);
    session.channels[0].id = ChannelId{1};
    session.channels[0].in = {1};
    session.channels[1].id = ChannelId{2};
    session.channels[1].in = {2};
    session.channels[1].chain = {PluginId{1}, PluginId{2}};
    const auto in = Endpoint{EndpointKind::In, 0};
    const auto pre = Endpoint{EndpointKind::Pre, 0};
    const auto pl1 = Endpoint{EndpointKind::Plugin, 1};
    const auto pl2 = Endpoint{EndpointKind::Plugin, 2};

    auto classify = [&](std::vector<ConnectionModel> routing)
    {
        ChannelModel c = session.channels[1];
        c.routing = std::move(routing);
        return classifyChannel(toStripDescription(c, session));
    };
    CHECK(classify({}) == ChannelShape::Linear);
    CHECK(classify({{in, pl1}, {pl1, pl2}, {pl2, pre}}) == ChannelShape::Linear);
    CHECK(classify({{in, pl1}, {in, pl2}, {pl1, pre}, {pl2, pre}}) == ChannelShape::Parallel);
    CHECK(classify(
              {{in, pl1}, {pl1, pl2}, {pl2, pre}, {Endpoint{EndpointKind::OtherIn, 1}, pl2, InputPort::Sidechain}}) ==
          ChannelShape::SidechainRouting);
    CHECK(classify({{in, pl2}, {pl2, pre}}) == ChannelShape::NotAChain);
}

TEST_CASE("ws024 state.full projects routing keys and snapshot color and key", "[session][routing][protocol]")
{
    const auto session = annexSession();
    StateInputs inputs{session, kReferenceLimits, "", false, false, {}, {}};
    const auto state = buildStateDocument(inputs);

    const auto& ch2 = state.at("channels").at("ch2");
    CHECK(ch2.at("kind") == "input");
    CHECK(ch2.at("busWidth").is_null());
    REQUIRE(ch2.at("sends").size() == 2);
    // WS-165: cada envío publica además su toma ya resuelta (`from`: "trim" la clásica post), y cada canal `outBus` y
    // `busRole` (null salvo en un bus).
    CHECK(ch2.at("sends").at(1) == json{{"id", "nd8"},
                                        {"to", "pl9:sidechain"},
                                        {"pre", false},
                                        {"gainDb", 0.0},
                                        {"mute", false},
                                        {"from", "trim"}});
    CHECK(ch2.at("outBus").is_null());
    CHECK(ch2.at("busRole").is_null());
    CHECK(ch2.at("nodes").at(0) == json{{"id", "nd5"}, {"kind", "sum"}});
    CHECK(ch2.at("routing").size() == 6);
    CHECK(ch2.at("routing").at(5) == json{{"from", "ch1.in"}, {"to", "pl4"}, {"port", "sidechain"}});
    CHECK_FALSE(ch2.at("routing").at(0).contains("port"));

    const auto& bus = state.at("channels").at("ch4");
    CHECK(bus.at("kind") == "bus");
    CHECK(bus.at("busWidth") == 2);
    CHECK(bus.at("busRole") == "fx");
    CHECK(bus.at("outBus").is_null());
    CHECK(bus.at("in").empty());

    const auto& sn1 = state.at("snapshots").at("sn1");
    CHECK(sn1.at("color") == "#E0A030");
    CHECK(sn1.at("keyTrigger") == "F1");
}
