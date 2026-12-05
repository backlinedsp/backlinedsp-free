// Tests de WS-195 (parte d): claves desconocidas de envios, nodos y conexiones, y el texto de un `from` que esta
// version no reconoce, se conservan al guardar (ADR-0004, enmienda propuesta). Viven en `ChannelModel::foreign.keys`,
// por identidad (nd7, nd5, "pl3>nd5"), no dentro de SendModel/HostNodeModel/ConnectionModel: applyStrip rehace esas
// listas. Fixture a mano: cargar -> guardar devuelve los mismos bytes. Nombres de TEST_CASE en ASCII.

#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/session/StripBridge.h"
#include "engine/SessionEditor.h"
#include "engine/StateDocument.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;
using namespace backlinedsp;

namespace
{
using json = nlohmann::ordered_json;

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

std::string futureText()
{
    return readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-d-future.backline");
}

json futureDoc()
{
    return json::parse(futureText());
}

SessionModel load(const std::string& text)
{
    const auto parsed = parseSession(text);
    REQUIRE(parsed.session.has_value());
    return *parsed.session;
}

int count(const SessionParseResult& result, std::string_view code)
{
    int n = 0;
    for (const auto& issue : result.issues)
        if (issue.code == code)
            ++n;
    return n;
}

json saved(const SessionModel& session)
{
    return json::parse(serializeSession(session));
}

json& ch2(json& doc)
{
    return doc["channels"][1];
}

const json& ch2(const json& doc)
{
    return doc["channels"][1];
}

const json* sendById(const json& channel, std::string_view id)
{
    for (const auto& send : channel["sends"])
        if (send["id"].get<std::string>() == id)
            return &send;
    return nullptr;
}

const json* connection(const json& channel, std::string_view from, std::string_view to)
{
    for (const auto& c : channel["routing"])
        if (c["from"].get<std::string>() == from && c["to"].get<std::string>() == to)
            return &c;
    return nullptr;
}

/// El mismo documento sin nada de lo desconocido: es lo que carga una sesion de hoy.
json cleanDoc()
{
    auto doc = futureDoc();
    auto& channel = ch2(doc);
    for (auto& send : channel["sends"])
        for (const char* key : {"from", "pan", "name"})
            send.erase(key);
    channel["nodes"][0].erase("label");
    for (auto& c : channel["routing"])
        c.erase("gainDb");
    return doc;
}

/// ch2 en forma lineal (sin nodos ni routing): cadena pl3, pl4 y los dos envios con sus claves.
json linearDoc()
{
    auto doc = futureDoc();
    ch2(doc).erase("nodes");
    ch2(doc).erase("routing");
    return doc;
}

EditionLimits limits;
} // namespace

TEST_CASE("ws195d future routing keys are rewritten byte for byte and as the same tree",
          "[ws195][ws195d][session][routing]")
{
    const auto text = futureText();
    REQUIRE_FALSE(text.empty());
    const auto parsed = parseSession(text);
    REQUIRE(parsed.session.has_value());
    const auto out = serializeSession(*parsed.session);
    CHECK(out == text);
    CHECK(json::parse(out) == json::parse(text));
    CHECK(serializeSession(load(out)) == text);
}

TEST_CASE("ws195d the unknown from keeps the classic tap, raises an Info and the graph is the same as without it",
          "[ws195][ws195d][session][routing]")
{
    const auto parsed = parseSession(futureText());
    REQUIRE(parsed.session.has_value());
    const auto& session = *parsed.session;
    const auto& channel = session.channels[1];
    REQUIRE(channel.sends.size() == 2);
    CHECK_FALSE(channel.sends[0].from.has_value());
    CHECK(count(parsed, "session.foreignKept") == 1);
    CHECK(count(parsed, "session.invalidRouting") == 0);
    for (const auto& issue : parsed.issues)
        if (issue.code == "session.foreignKept")
        {
            CHECK(issue.severity == IssueSeverity::Info);
            CHECK(issue.pointer == "/channels/1/sends/0/from");
        }
    // WS-195 (f): el aviso único `session.foreignDataKept` se suma al Info: antes 1, ahora 2.
    CHECK(count(parsed, "session.foreignDataKept") == 1);
    CHECK(parsed.issues.size() == 2);
    // Lo desconocido esta por identidad y nada mas.
    CHECK(json::parse(channel.foreign.keys.at("nd7")) == json::parse(R"({"from":"pl3.out2","pan":-0.5})"));
    CHECK(json::parse(channel.foreign.keys.at("nd8")) == json::parse(R"({"name":"Key del gate"})"));
    CHECK(json::parse(channel.foreign.keys.at("nd5")) == json::parse(R"({"label":"Suma EQ"})"));
    CHECK(json::parse(channel.foreign.keys.at("pl3>nd5")) == json::parse(R"({"gainDb":-6.0})"));
    CHECK(json::parse(channel.foreign.keys.at("ch1.in>pl4#sidechain")) == json::parse(R"({"gainDb":-3.0})"));
    CHECK(channel.foreign.keys.size() == 5);
    CHECK(channel.foreign.sends.empty());
    CHECK(channel.foreign.nodes.empty());
    CHECK(channel.foreign.routing.empty());

    // d-CA4: la descripcion que llega al grafo es la de la misma sesion sin nada desconocido.
    const auto clean = load(cleanDoc().dump());
    REQUIRE(clean.channels.size() == session.channels.size());
    for (std::size_t i = 0; i < session.channels.size(); ++i)
    {
        INFO(i);
        CHECK(toStripDescription(session.channels[i], session) == toStripDescription(clean.channels[i], clean));
    }
    // Y el estado publicado no lleva nada de lo conservado.
    StateInputs inputs{session, EditionLimits{}, "", false, false, {}, {}};
    const auto dump = buildStateDocument(inputs).dump();
    for (const char* text : {"pl3.out2", "Key del gate", "Suma EQ", "\"pan\""})
    {
        INFO(text);
        CHECK(dump.find(text) == std::string::npos);
    }
}

TEST_CASE("ws195d a session without unknown routing keys is written as before", "[ws195][ws195d][session][routing]")
{
    const auto golden = readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-golden-known.backline");
    const auto session = load(golden);
    for (const auto& channel : session.channels)
        CHECK(channel.foreign == ForeignRouting{});
    CHECK(serializeSession(session) == golden);
    const auto clean = load(cleanDoc().dump());
    for (const auto& channel : clean.channels)
        CHECK(channel.foreign == ForeignRouting{});
}

TEST_CASE("ws195d editing levels, adding and removing other elements keeps each key with its own element",
          "[ws195][ws195d][session][routing][edit]")
{
    auto session = load(futureText());
    SessionEditor editor{session, limits};
    const ChannelId id{2};

    SendSet level;
    level.channelId = id;
    level.nodeId = makeNodeId(NodeSpace::Host, 7);
    level.gainDb = -3.0f;
    level.mute = true;
    REQUIRE(editor.apply(level).ok());
    auto doc = saved(session);
    CHECK((*sendById(ch2(doc), "nd7"))["pan"] == -0.5);
    CHECK((*sendById(ch2(doc), "nd7"))["from"] == "pl3.out2");
    CHECK((*sendById(ch2(doc), "nd7"))["gainDb"] == -3.0);

    // Un envio nuevo no hereda nada y no mueve las claves de los demas.
    SendAdd add;
    add.channelId = id;
    add.toBus = ChannelId{4};
    REQUIRE(editor.apply(add).ok());
    doc = saved(session);
    REQUIRE(ch2(doc)["sends"].size() == 3);
    CHECK(ch2(doc)["sends"][2].size() == 5); // id, to, pre, gainDb, mute
    CHECK((*sendById(ch2(doc), "nd7"))["pan"] == -0.5);
    CHECK((*sendById(ch2(doc), "nd8"))["name"] == "Key del gate");

    // Una conexion nueva y su baja: las demas conservan lo suyo.
    RoutingConnect connect;
    connect.channelId = id;
    connect.from = Endpoint{EndpointKind::In, 0};
    connect.to = Endpoint{EndpointKind::Node, 5};
    REQUIRE(editor.apply(connect).ok());
    doc = saved(session);
    CHECK((*connection(ch2(doc), "pl3", "nd5"))["gainDb"] == -6.0);
    CHECK((*connection(ch2(doc), "in", "nd5")).size() == 2);
    RoutingDisconnect disconnect;
    disconnect.channelId = id;
    disconnect.from = connect.from;
    disconnect.to = connect.to;
    REQUIRE(editor.apply(disconnect).ok());
    doc = saved(session);
    CHECK((*connection(ch2(doc), "pl3", "nd5"))["gainDb"] == -6.0);
    CHECK(connection(ch2(doc), "in", "nd5") == nullptr);
}

TEST_CASE("ws195d the keys go away with their own element and never move to another one",
          "[ws195][ws195d][session][routing][edit]")
{
    const ChannelId id{2};
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        SendRemove remove;
        remove.channelId = id;
        remove.nodeId = makeNodeId(NodeSpace::Host, 7);
        REQUIRE(editor.apply(remove).ok());
        const auto doc = saved(session);
        REQUIRE(ch2(doc)["sends"].size() == 1);
        const auto& left = ch2(doc)["sends"][0];
        CHECK(left["id"] == "nd8");
        CHECK(left["name"] == "Key del gate");
        CHECK_FALSE(left.contains("pan"));
        CHECK_FALSE(left.contains("from"));
    }
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        RoutingDisconnect disconnect;
        disconnect.channelId = id;
        disconnect.from = Endpoint{EndpointKind::Plugin, 3};
        disconnect.to = Endpoint{EndpointKind::Node, 5};
        REQUIRE(editor.apply(disconnect).ok());
        const auto doc = saved(session);
        CHECK(connection(ch2(doc), "pl3", "nd5") == nullptr);
        for (const auto& c : ch2(doc)["routing"])
            if (c.contains("port"))
                CHECK(c["gainDb"] == -3.0); // la del sidechain sigue siendo suya
            else
                CHECK_FALSE(c.contains("gainDb"));
    }
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        // El nodo recibe dos ramas (pl3 y pl4): antes se quita la de pl4 (el motor lo exige) y el nodo se sustituye por
        // un cable pl3 -> pre.
        RoutingDisconnect branch;
        branch.channelId = id;
        branch.from = Endpoint{EndpointKind::Plugin, 4};
        branch.to = Endpoint{EndpointKind::Node, 5};
        REQUIRE(editor.apply(branch).ok());
        RoutingRemoveNode remove;
        remove.channelId = id;
        remove.nodeId = makeNodeId(NodeSpace::Host, 5);
        REQUIRE(editor.apply(remove).ok());
        const auto text = serializeSession(session);
        CHECK(text.find("Suma EQ") == std::string::npos);
        const auto written = json::parse(text);       // WS-256: en una variable (el temporal moría antes del bucle)
        for (const auto& c : ch2(written)["routing"]) // la conexion pl3>nd5 se fue con el nodo
            if (!c.contains("port"))
                CHECK_FALSE(c.contains("gainDb"));
        CHECK(text.find("\"pan\"") != std::string::npos);
    }
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        REQUIRE(editor.apply(ChannelRemove{id}).ok());
        const auto text = serializeSession(session);
        for (const char* gone : {"pl3.out2", "Key del gate", "Suma EQ", "\"pan\""})
        {
            INFO(gone);
            CHECK(text.find(gone) == std::string::npos);
        }
    }
}

TEST_CASE("ws195d keys survive a linear channel becoming free and a plugin moving",
          "[ws195][ws195d][session][routing][edit]")
{
    auto session = load(linearDoc().dump());
    REQUIRE(session.channels[1].routing.empty());
    CHECK(session.channels[1].foreign.keys.size() == 2); // nd7 y nd8
    SessionEditor editor{session, limits};

    PluginMove move;
    move.nodeId = PluginId{4};
    move.channelId = ChannelId{2};
    move.slot = 0;
    REQUIRE(editor.apply(move).ok());
    auto doc = saved(session);
    CHECK((*sendById(ch2(doc), "nd7"))["pan"] == -0.5);
    CHECK((*sendById(ch2(doc), "nd8"))["name"] == "Key del gate");

    RoutingAddNode add; // lineal -> libre (makeFree)
    add.channelId = ChannelId{2};
    REQUIRE(editor.apply(add).ok());
    REQUIRE_FALSE(session.channels[1].routing.empty());
    doc = saved(session);
    CHECK((*sendById(ch2(doc), "nd7"))["pan"] == -0.5);
    CHECK((*sendById(ch2(doc), "nd7"))["from"] == "pl3.out2");
    CHECK((*sendById(ch2(doc), "nd8"))["name"] == "Key del gate");
}

TEST_CASE("ws195d routing.toLinear drops the keys of the connections it removes",
          "[ws195][ws195d][session][routing][edit]")
{
    auto doc = futureDoc();
    auto& channel = ch2(doc);
    channel.erase("nodes");
    channel["sends"] = json::array();
    channel["routing"] = json::array({{{"from", "in"}, {"to", "pl3"}, {"gainDb", -1.0}},
                                      {{"from", "pl3"}, {"to", "pl4"}, {"gainDb", -2.0}},
                                      {{"from", "pl4"}, {"to", "pre"}}});
    doc["snapshots"][0]["sends"] = json::object();
    doc["nextId"]["nd"] = 9;
    auto session = load(doc.dump());
    REQUIRE(session.channels[1].foreign.keys.size() == 2);
    SessionEditor editor{session, limits};
    RoutingToLinear toLinear;
    toLinear.channelId = ChannelId{2};
    REQUIRE(editor.apply(toLinear).ok());
    CHECK(session.channels[1].routing.empty());
    const auto text = serializeSession(session);
    CHECK(text.find("\"gainDb\": -1.0") == std::string::npos);
    CHECK(text.find("\"gainDb\": -2.0") == std::string::npos);
}

TEST_CASE("ws195d send.set from drops the unknown text, send.set pre or gainDb keeps it",
          "[ws195][ws195d][session][routing][edit]")
{
    const ChannelId id{2};
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        SendSet set;
        set.channelId = id;
        set.nodeId = makeNodeId(NodeSpace::Host, 7);
        set.pre = true;
        set.gainDb = -9.0f;
        REQUIRE(editor.apply(set).ok());
        const auto doc = saved(session);
        CHECK((*sendById(ch2(doc), "nd7"))["from"] == "pl3.out2");
        CHECK((*sendById(ch2(doc), "nd7"))["pan"] == -0.5);
    }
    for (const bool toNull : {false, true})
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        SendSet set;
        set.channelId = id;
        set.nodeId = makeNodeId(NodeSpace::Host, 7);
        if (toNull)
            set.from = std::optional<Endpoint>{}; // "from": null
        else
            set.from = std::optional<Endpoint>{Endpoint{EndpointKind::In, 0}};
        REQUIRE(editor.apply(set).ok());
        const auto doc = saved(session);
        const auto& send = *sendById(ch2(doc), "nd7");
        INFO(toNull);
        CHECK(send["pan"] == -0.5); // lo demas del envio sigue
        if (toNull)
            CHECK_FALSE(send.contains("from"));
        else
            CHECK(send["from"] == "in"); // el nuevo, no el texto viejo
    }
}

TEST_CASE("ws195d a deleted and recreated connection is born without the old keys",
          "[ws195][ws195d][session][routing][edit]")
{
    // Antes era una perdida conocida: la identidad de una conexion es "from>to" y borrarla y crearla igual recuperaba
    // sus claves desconocidas (una clave futura como un `mute` habria resucitado sin que nadie la pidiera). Ahora las
    // claves se vacian cuando la conexion desaparece.
    auto session = load(futureText());
    SessionEditor editor{session, limits};
    RoutingDisconnect disconnect;
    disconnect.channelId = ChannelId{2};
    disconnect.from = Endpoint{EndpointKind::Plugin, 3};
    disconnect.to = Endpoint{EndpointKind::Node, 5};
    REQUIRE(editor.apply(disconnect).ok());
    RoutingConnect connect;
    connect.channelId = ChannelId{2};
    connect.from = disconnect.from;
    connect.to = disconnect.to;
    REQUIRE(editor.apply(connect).ok());
    const auto doc = saved(session);
    REQUIRE(connection(ch2(doc), "pl3", "nd5") != nullptr);
    CHECK_FALSE((*connection(ch2(doc), "pl3", "nd5")).contains("gainDb"));
    CHECK(session.channels[1].foreign.keys.count("pl3>nd5") == 0);
    // La otra conexion con claves (el sidechain) sigue con las suyas.
    CHECK(session.channels[1].foreign.keys.count("ch1.in>pl4#sidechain") == 1);
}

TEST_CASE("ws195d keys of connections vanish when the connection disappears by any edit",
          "[ws195][ws195d][session][routing][edit]")
{
    // Quitar el plugin pl3 se lleva sus conexiones (y sus claves); pasar a lineal, las de la forma libre.
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        REQUIRE(editor.apply(PluginRemove{PluginId{3}}).ok());
        CHECK(session.channels[1].foreign.keys.count("pl3>nd5") == 0);
        CHECK(session.channels[1].foreign.keys.count("nd7") == 1); // los envios siguen
    }
    // Borrar el canal y crear otro no hereda nada (ids nuevos).
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        REQUIRE(editor.apply(ChannelRemove{ChannelId{2}}).ok());
        for (const auto& channel : session.channels)
            CHECK(channel.foreign.keys.empty());
    }
}

TEST_CASE("ws195d a send or a node deleted and created again does not inherit keys",
          "[ws195][ws195d][session][routing][edit]")
{
    auto session = load(futureText());
    SessionEditor editor{session, limits};
    SendRemove remove;
    remove.channelId = ChannelId{2};
    remove.nodeId = makeNodeId(NodeSpace::Host, 7);
    REQUIRE(editor.apply(remove).ok());
    CHECK(session.channels[1].foreign.keys.count("nd7") == 0);
    SendAdd add;
    add.channelId = ChannelId{2};
    add.toBus = ChannelId{4};
    const auto added = editor.apply(add);
    REQUIRE(added.ok());
    const auto doc = saved(session);
    for (const auto& send : ch2(doc)["sends"])
        if (send["id"] != "nd8")
        {
            CHECK_FALSE(send.contains("pan"));
            CHECK_FALSE(send.contains("from"));
        }
    // Un nodo nuevo tampoco hereda la etiqueta del que se quito.
    RoutingDisconnect branch;
    branch.channelId = ChannelId{2};
    branch.from = Endpoint{EndpointKind::Plugin, 4};
    branch.to = Endpoint{EndpointKind::Node, 5};
    REQUIRE(editor.apply(branch).ok());
    RoutingRemoveNode removeNode;
    removeNode.channelId = ChannelId{2};
    removeNode.nodeId = makeNodeId(NodeSpace::Host, 5);
    REQUIRE(editor.apply(removeNode).ok());
    CHECK(session.channels[1].foreign.keys.count("nd5") == 0);
    RoutingAddNode addNode;
    addNode.channelId = ChannelId{2};
    REQUIRE(editor.apply(addNode).ok());
    CHECK(serializeSession(session).find("Suma EQ") == std::string::npos);
}

TEST_CASE("ws195d moving a plugin to another channel removes the node it leaves behind with its keys",
          "[ws195][ws195d][session][routing][edit]")
{
    // Esperado: al sacar pl3 del canal libre, el motor purga sus cables y el nodo de suma (nd5) deja de existir; sus
    // claves desconocidas se van con el. Las de los envios, que siguen existiendo, se quedan.
    auto session = load(futureText());
    SessionEditor editor{session, limits};
    PluginMove move;
    move.nodeId = PluginId{3};
    move.channelId = ChannelId{1};
    move.slot = 0;
    REQUIRE(editor.apply(move).ok());
    const auto doc = saved(session);
    // El nodo nd5 deja de existir (el motor purga los cables de pl3 y el nodo de suma que quedaba): sus claves se van
    // con el.
    REQUIRE(session.channels[1].nodes.empty());
    CHECK(session.channels[1].foreign.keys.count("nd5") == 0);
    CHECK(session.channels[1].foreign.keys.count("pl3>nd5") == 0);
    CHECK(serializeSession(session).find("Suma EQ") == std::string::npos);
    // Lo de los envios, que siguen existiendo, se queda.
    CHECK((*sendById(ch2(doc), "nd7"))["pan"] == -0.5);
    CHECK((*sendById(ch2(doc), "nd8"))["name"] == "Key del gate");
    for (const auto& c : session.channels[1].routing)
        CHECK_FALSE(c.from == Endpoint{EndpointKind::Plugin, 3});
}

TEST_CASE("ws195d KNOWN LOSS pending part e: two identical connections share the keys of the first",
          "[ws195][ws195d][session][routing][knownloss]")
{
    // Dos conexiones con el mismo from>to (ya redundante) comparten identidad: las claves de la primera se escriben en
    // las dos. No se pierde ningun elemento. Si se vuelve a distinguir por posicion, actualiza este test.
    auto doc = futureDoc();
    auto& routing = ch2(doc)["routing"];
    auto twin = *connection(ch2(doc), "pl3", "nd5");
    twin["gainDb"] = -9.0;
    routing.push_back(twin);
    const auto out = saved(load(doc.dump()));
    int sixes = 0;
    for (const auto& c : ch2(out)["routing"])
        if (c["from"] == "pl3" && c["to"] == "nd5")
        {
            CHECK(c["gainDb"] == -6.0);
            ++sixes;
        }
    CHECK(sixes == 2);
}

TEST_CASE("ws195d a richer session (linear channel, channel with branches and a bus) is rewritten byte for byte",
          "[ws195][ws195d][session][routing]")
{
    // Canal lineal con un envio de `from` raro y claves anidadas, null y Unicode; canal libre con ramas y claves en
    // envios, nodo y conexiones; y un bus.
    const auto text = readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-d-rich.backline");
    REQUIRE_FALSE(text.empty());
    const auto parsed = parseSession(text);
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.session->channels[2].routing.empty()); // ch3 es lineal
    CHECK(parsed.session->channels[2].foreign.keys.size() == 1);
    const auto out = serializeSession(*parsed.session);
    CHECK(out == text);
    CHECK(json::parse(out) == json::parse(text));
}
