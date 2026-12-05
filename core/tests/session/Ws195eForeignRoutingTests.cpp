// Tests de WS-195 (parte e): envios, nodos y conexiones ENTEROS de una version posterior (un nodo `split`, un puerto
// `aux`, un destino `out:3`...) se guardan tal cual, fuera del modelo vivo, con su id reservado y sus niveles de cue;
// sólo se escriben mientras la topologia conocida de SU canal no cambie (D2 de WS-195). Fixture a mano: cargar ->
// guardar devuelve los mismos bytes. Nombres de TEST_CASE en ASCII.

#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/session/StripBridge.h"
#include "engine/SessionEditor.h"
#include "engine/StateDocument.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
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
    return readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-e-future.backline");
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

int count(const SessionParseResult& result, std::string_view code, IssueSeverity severity)
{
    int n = 0;
    for (const auto& issue : result.issues)
        if (issue.code == code && issue.severity == severity)
            ++n;
    return n;
}

json saved(const SessionModel& session)
{
    return json::parse(serializeSession(session));
}

NodeId nd(std::uint32_t n)
{
    return makeNodeId(NodeSpace::Host, n);
}

/// El mismo documento sin nada de lo desconocido: es lo que carga una sesion de hoy sin esas piezas.
json cleanDoc()
{
    auto doc = futureDoc();
    doc["channels"][0].erase("sends");
    auto& ch2 = doc["channels"][1];
    ch2["sends"].erase(ch2["sends"].begin() + 2);
    ch2["sends"][0].erase("from");
    ch2["nodes"].erase(ch2["nodes"].begin() + 1);
    for (int i = 0; i < 3; ++i)
        ch2["routing"].erase(ch2["routing"].end() - 1);
    doc["snapshots"][0]["sends"].erase("nd11");
    doc["snapshots"][1].erase("sends");
    return doc;
}

EditionLimits limits;

/// Una orden y su resultado (la orden debe aceptarse).
template <typename Command> void run(SessionEditor& editor, const Command& command)
{
    const auto outcome = editor.apply(command);
    REQUIRE(outcome.ok());
}

/// ¿Conserva el canal `index` (0 = ch1, 1 = ch2) todo lo desconocido de su ruteo al guardar?
bool keepsAll(const json& doc, std::size_t index)
{
    const auto text = doc["channels"][index].dump();
    if (index == 0)
        return text.find("out:4") != std::string::npos;
    return text.find("out:3") != std::string::npos && text.find("split") != std::string::npos &&
           text.find("aux") != std::string::npos && text.find("\"from\":\"nd10\"") != std::string::npos;
}

bool keepsNothing(const json& doc, std::size_t index)
{
    const auto text = doc["channels"][index].dump();
    if (index == 0)
        return text.find("out:4") == std::string::npos && !doc["channels"][index].contains("sends");
    return text.find("out:3") == std::string::npos && text.find("split") == std::string::npos &&
           text.find("aux") == std::string::npos && text.find("nd10") == std::string::npos;
}

bool cueHas(const json& doc, std::size_t cue, const char* key)
{
    return doc["snapshots"][cue].contains("sends") && doc["snapshots"][cue]["sends"].contains(key);
}
} // namespace

TEST_CASE("ws195e future routing pieces are rewritten byte for byte and as the same tree",
          "[ws195][ws195e][session][routing]")
{
    const auto text = futureText();
    REQUIRE_FALSE(text.empty());
    const auto parsed = parseSession(text);
    REQUIRE(parsed.session.has_value());
    const auto out = serializeSession(*parsed.session);
    CHECK(out == text);
    CHECK(json::parse(out) == json::parse(text));
    CHECK(serializeSession(load(out)) == text);
    // Un Info `session.foreignKept` por pieza: nodo split, envios nd11 y nd12, tres conexiones y la toma de nd7; ningun
    // Warning.
    CHECK(count(parsed, "session.foreignKept", IssueSeverity::Info) == 7);
    // WS-195 (f): el aviso único `session.foreignDataKept` se suma a los 7 Info: antes 7, ahora 8.
    CHECK(count(parsed, "session.foreignDataKept", IssueSeverity::Warning) == 1);
    CHECK(parsed.issues.size() == 8);
}

TEST_CASE("ws195e unknown pieces never enter the live model, the graph or the published state",
          "[ws195][ws195e][session][routing]")
{
    const auto session = load(futureText());
    REQUIRE(session.channels.size() == 3);
    const auto& ch1 = session.channels[0];
    const auto& ch2 = session.channels[1];
    CHECK(ch1.sends.empty());
    CHECK(ch2.sends.size() == 2);
    CHECK(ch2.nodes.size() == 1);
    CHECK(ch2.routing.size() == 6);
    CHECK_FALSE(ch2.sends[0].from.has_value()); // toma de un nodo desconocido: toma clasica
    CHECK(ch2.foreign.sends.size() == 1);
    CHECK(ch2.foreign.nodes.size() == 1);
    CHECK(ch2.foreign.routing.size() == 3);
    CHECK(ch1.foreign.sends.size() == 1);
    // Los niveles de cue de las piezas desconocidas no estan en `snapshot.sends` (ni el recall ni el estado los ven).
    REQUIRE(session.snapshots.size() == 2);
    CHECK(session.snapshots[0].sends.size() == 2);
    CHECK(session.snapshots[1].sends.empty());
    CHECK(ch2.foreign.cueLevels.size() == 2); // sn1 y sn2
    CHECK(ch1.foreign.cueLevels.size() == 1); // sn2

    // El grafo y el estado son los de la misma sesion sin esas piezas.
    const auto clean = load(cleanDoc().dump());
    for (std::size_t i = 0; i < session.channels.size(); ++i)
    {
        INFO(i);
        CHECK(toStripDescription(session.channels[i], session) == toStripDescription(clean.channels[i], clean));
    }
    StateInputs withInputs{session, EditionLimits{}, "", false, false, {}, {}};
    StateInputs cleanInputs{clean, EditionLimits{}, "", false, false, {}, {}};
    const auto withState = buildStateDocument(withInputs);
    CHECK(withState == buildStateDocument(cleanInputs));
    const auto dump = withState.dump();
    for (const char* text : {"split", "out:3", "out:4", "aux", "\"nd10\"", "\"nd11\"", "\"nd12\"", "ways", "stereo"})
    {
        INFO(text);
        CHECK(dump.find(text) == std::string::npos);
    }
}

TEST_CASE("ws195e the ids of unknown pieces are reserved: new sends and nodes never reuse them",
          "[ws195][ws195e][session][routing][edit]")
{
    auto session = load(futureText());
    CHECK(session.nextId.nd == 13); // por encima de nd10, nd11 y nd12
    SessionEditor editor{session, limits};
    std::set<std::uint32_t> ids;
    for (int i = 0; i < 3; ++i)
    {
        SendAdd add;
        add.channelId = ChannelId{1};
        add.toBus = ChannelId{4};
        const auto outcome = editor.apply(add);
        REQUIRE(outcome.ok());
        ids.insert(nodeNumber(session.channels[0].sends.back().id));
        RoutingAddNode node;
        node.channelId = ChannelId{2};
        const auto added = editor.apply(node);
        REQUIRE(added.ok());
        ids.insert(nodeNumber(session.channels[1].nodes.back().id));
    }
    CHECK(ids.size() == 6);
    for (const auto id : ids)
    {
        INFO(id);
        CHECK(id >= 13);
        for (const std::uint32_t reserved : {10u, 11u, 12u})
            CHECK(id != reserved);
    }
}

TEST_CASE("ws195e orders that do not change the known topology keep every unknown piece",
          "[ws195][ws195e][session][routing][edit]")
{
    // D2: «editar el ruteo» = cambiar la cadena, los nodos, las conexiones o el id/destino de los envios de ESE canal.
    // Nivel, mute, `pre`, la toma de un envio conocido, el bypass, el nombre, el color, los parametros y la salida a
    // bus NO cuentan.
    const auto original = futureDoc();
    const auto check = [&](const char* what, auto&& orders)
    {
        INFO(what);
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        orders(editor);
        const auto doc = saved(session);
        CHECK(keepsAll(doc, 0));
        CHECK(keepsAll(doc, 1));
        CHECK(cueHas(doc, 0, "nd11"));
        CHECK(cueHas(doc, 1, "nd11"));
        CHECK(cueHas(doc, 1, "nd12"));
        CHECK_FALSE(foreignRoutingStatus(session.channels[0]).dropped);
        CHECK_FALSE(foreignRoutingStatus(session.channels[1]).dropped);
    };
    check("channel.set gain, mute, name, color, input gain, out",
          [](SessionEditor& e)
          {
              ChannelSet set;
              set.channelId = ChannelId{2};
              set.gainDb = -3.0f;
              set.mute = true;
              set.name = "Otro nombre";
              set.color = "#112233";
              set.inputGainDb = 4.0f;
              set.out = std::vector<int>{3, 4};
              run(e, set);
          });
    check("send.set gain, mute, pre",
          [](SessionEditor& e)
          {
              SendSet set;
              set.channelId = ChannelId{2};
              set.nodeId = nd(7);
              set.gainDb = -5.0f;
              set.mute = true;
              set.pre = true;
              run(e, set);
          });
    check("send.set from (known tap)",
          [](SessionEditor& e)
          {
              SendSet set;
              set.channelId = ChannelId{2};
              set.nodeId = nd(7);
              set.from = std::optional<Endpoint>{Endpoint{EndpointKind::In, 0}};
              run(e, set);
          });
    check("plugin.bypass and plugin.rename",
          [](SessionEditor& e)
          {
              PluginBypass bypass;
              bypass.nodeId = PluginId{3};
              bypass.bypass = true;
              run(e, bypass);
              PluginRename rename;
              rename.nodeId = PluginId{4};
              rename.label = "Compresor";
              run(e, rename);
          });
    check("an edit in the other channel",
          [](SessionEditor& e)
          {
              ChannelSet set;
              set.channelId = ChannelId{1};
              set.gainDb = -1.0f;
              run(e, set);
          });
    check("snapshot.update (recapture) keeps the unknown levels",
          [](SessionEditor& e)
          {
              run(e, SnapshotUpdate{SnapshotId{1}});
              run(e, SnapshotUpdate{SnapshotId{2}});
          });
}

TEST_CASE("ws195e every order that changes the known topology of a channel drops ITS unknown pieces and only those",
          "[ws195][ws195e][session][routing][edit]")
{
    const auto original = futureDoc();
    // Cada caso edita ch2 (índice 1); ch1 debe conservar las suyas byte a byte.
    const auto check = [&](const char* what, auto&& orders)
    {
        INFO(what);
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        orders(editor);
        const auto doc = saved(session);
        CHECK(keepsNothing(doc, 1));
        CHECK(foreignRoutingStatus(session.channels[1]).dropped);
        CHECK_FALSE(foreignRoutingStatus(session.channels[0]).dropped);
        // Sus niveles de cue se van con ellas; los de ch1 (nd12) se quedan.
        CHECK_FALSE(cueHas(doc, 0, "nd11"));
        CHECK_FALSE(cueHas(doc, 1, "nd11"));
        CHECK(cueHas(doc, 1, "nd12"));
        // ch1: byte a byte igual que en el original.
        CHECK(doc["channels"][0].dump(2) == original["channels"][0].dump(2));
    };
    check("routing.connect",
          [](SessionEditor& e)
          {
              RoutingConnect c;
              c.channelId = ChannelId{2};
              c.from = Endpoint{EndpointKind::In, 0};
              c.to = Endpoint{EndpointKind::Node, 5};
              run(e, c);
          });
    check("routing.disconnect",
          [](SessionEditor& e)
          {
              RoutingDisconnect c;
              c.channelId = ChannelId{2};
              c.from = Endpoint{EndpointKind::Plugin, 3};
              c.to = Endpoint{EndpointKind::Node, 5};
              run(e, c);
          });
    check("routing.addNode",
          [](SessionEditor& e)
          {
              RoutingAddNode n;
              n.channelId = ChannelId{2};
              run(e, n);
          });
    check("send.add",
          [](SessionEditor& e)
          {
              SendAdd a;
              a.channelId = ChannelId{2};
              a.toBus = ChannelId{4};
              run(e, a);
          });
    check("send.remove",
          [](SessionEditor& e)
          {
              SendRemove r;
              r.channelId = ChannelId{2};
              r.nodeId = nd(8);
              run(e, r);
          });
    check("send.set toBus (destination)",
          [](SessionEditor& e)
          {
              SendSet s;
              s.channelId = ChannelId{2};
              s.nodeId = nd(8); // iba a la key de pl9: pasa al bus ch4
              s.toBus = ChannelId{4};
              run(e, s);
          });
    check("plugin.move inside the channel",
          [](SessionEditor& e)
          {
              PluginMove m;
              m.nodeId = PluginId{4};
              m.channelId = ChannelId{2};
              m.slot = 0;
              run(e, m);
          });
    check("plugin.remove", [](SessionEditor& e) { run(e, PluginRemove{PluginId{3}}); });
}

TEST_CASE(
    "ws195e removing a node and moving a plugin to another channel also drop the pieces of the channels they edit",
    "[ws195][ws195e][session][routing][edit]")
{
    // routing.removeNode: el nodo nd5 recibe dos ramas (pl3 y pl4): antes se quita la de pl4 (el motor lo exige).
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        RoutingDisconnect branch;
        branch.channelId = ChannelId{2};
        branch.from = Endpoint{EndpointKind::Plugin, 4};
        branch.to = Endpoint{EndpointKind::Node, 5};
        run(editor, branch);
        CHECK(foreignRoutingStatus(session.channels[1]).dropped); // ya la primera orden cambió la huella
        RoutingRemoveNode remove;
        remove.channelId = ChannelId{2};
        remove.nodeId = nd(5);
        run(editor, remove);
        CHECK(keepsNothing(saved(session), 1));
    }
    // plugin.move de ch2 a ch1: cambia la cadena de los DOS canales, así que los dos pierden sus piezas desconocidas.
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        PluginMove move;
        move.nodeId = PluginId{4};
        move.channelId = ChannelId{1};
        move.slot = 0;
        run(editor, move);
        const auto doc = saved(session);
        CHECK(keepsNothing(doc, 0));
        CHECK(keepsNothing(doc, 1));
    }
    // channel.remove: se va el canal y con él lo suyo; ch1 conserva lo suyo, byte a byte.
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        run(editor, ChannelRemove{ChannelId{2}});
        const auto doc = saved(session);
        CHECK(doc["channels"][0].dump(2) == futureDoc()["channels"][0].dump(2));
        CHECK(doc.dump().find("split") == std::string::npos);
        CHECK(cueHas(doc, 1, "nd12"));
        CHECK_FALSE(cueHas(doc, 1, "nd11"));
    }
}

TEST_CASE("ws195e a dropped piece does not come back when the edit is undone by hand",
          "[ws195][ws195e][session][routing][edit]")
{
    auto session = load(futureText());
    SessionEditor editor{session, limits};
    RoutingConnect connect;
    connect.channelId = ChannelId{2};
    connect.from = Endpoint{EndpointKind::In, 0};
    connect.to = Endpoint{EndpointKind::Node, 5};
    run(editor, connect);
    RoutingDisconnect disconnect;
    disconnect.channelId = ChannelId{2};
    disconnect.from = connect.from;
    disconnect.to = connect.to;
    run(editor, disconnect);
    // La topologia conocida es otra vez la de la carga, pero las piezas ya se descartaron.
    CHECK(session.channels[1].routing == load(futureText()).channels[1].routing);
    CHECK(keepsNothing(saved(session), 1));
    CHECK(foreignRoutingStatus(session.channels[1]).dropped);
}

TEST_CASE("ws195e a send that takes from an unknown node loses that text when the pieces are dropped",
          "[ws195][ws195e][session][routing][edit]")
{
    auto session = load(futureText());
    SessionEditor editor{session, limits};
    SendAdd add;
    add.channelId = ChannelId{2};
    add.toBus = ChannelId{4};
    run(editor, add);
    const auto doc = saved(session);
    const auto& nd7 = *std::find_if(doc["channels"][1]["sends"].begin(), doc["channels"][1]["sends"].end(),
                                    [](const json& s) { return s["id"] == "nd7"; });
    CHECK_FALSE(nd7.contains("from")); // nd10 ya no existe en el archivo: la toma no apunta a nada
    CHECK(nd7["gainDb"] == -12.0);     // y el resto del envio conocido sigue
}

TEST_CASE("ws195e deleting a cue drops its unknown levels, other cues keep theirs", "[ws195][ws195e][session][edit]")
{
    auto session = load(futureText());
    SessionEditor editor{session, limits};
    run(editor, SnapshotDelete{SnapshotId{2}});
    const auto doc = saved(session);
    REQUIRE(doc["snapshots"].size() == 1);
    CHECK(cueHas(doc, 0, "nd11"));       // sn1 conserva el suyo
    CHECK_FALSE(cueHas(doc, 0, "nd12")); // sn1 nunca tuvo nivel de nd12
    CHECK(keepsAll(doc, 0));             // y las piezas de los canales siguen
    CHECK(keepsAll(doc, 1));
}

TEST_CASE("ws195e unknown pieces report their counts and whether they will be dropped", "[ws195][ws195e][session]")
{
    auto session = load(futureText());
    const auto ch1 = foreignRoutingStatus(session.channels[0]);
    const auto ch2 = foreignRoutingStatus(session.channels[1]);
    const auto ch4 = foreignRoutingStatus(session.channels[2]);
    CHECK((ch1.sends == 1 && ch1.nodes == 0 && ch1.routing == 0 && !ch1.dropped));
    CHECK((ch2.sends == 1 && ch2.nodes == 1 && ch2.routing == 3 && !ch2.dropped));
    CHECK((ch4.sends == 0 && ch4.nodes == 0 && ch4.routing == 0 && !ch4.dropped));
    SessionEditor editor{session, limits};
    SendAdd add;
    add.channelId = ChannelId{1};
    add.toBus = ChannelId{4};
    run(editor, add);
    CHECK(foreignRoutingStatus(session.channels[0]).dropped);
    CHECK(foreignRoutingStatus(session.channels[0]).sends == 1); // el dato sigue para el aviso
    CHECK_FALSE(foreignRoutingStatus(session.channels[1]).dropped);
}

TEST_CASE("ws195e what is invalid, not unknown, is discarded with the same warnings as before",
          "[ws195][ws195e][session][routing]")
{
    auto doc = futureDoc();
    auto& ch2 = doc["channels"][1];
    ch2["routing"].push_back({{"from", "pl99"}, {"to", "pl3"}});              // plugin inexistente
    ch2["nodes"].push_back({{"id", "nd5"}, {"kind", "sum"}});                 // id repetido
    ch2["nodes"].push_back({{"id", "nd10"}, {"kind", "otro"}});               // id repetido de un desconocido
    ch2["sends"].push_back({{"id", "nd30"}, {"to", "ch99"}, {"pre", false}}); // bus inexistente
    ch2["sends"].push_back({{"to", "out:9"}});                                // sin id
    ch2["routing"].push_back({{"from", 5}, {"to", "pl3"}});                   // extremo que no es texto
    doc["nextId"]["nd"] = 31;
    const auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());
    CHECK(count(parsed, "session.danglingReference", IssueSeverity::Warning) == 2); // pl99 y ch99
    CHECK(count(parsed, "session.duplicateNode", IssueSeverity::Warning) == 2);
    CHECK(count(parsed, "session.missingField", IssueSeverity::Warning) == 1); // el envio sin id
    CHECK(count(parsed, "session.invalidType", IssueSeverity::Warning) == 1);  // el extremo numérico
    // Lo invalido no se conserva; lo desconocido de siempre, si.
    const auto& channel = parsed.session->channels[1];
    CHECK(channel.foreign.sends.size() == 1);
    CHECK(channel.foreign.nodes.size() == 1);
    CHECK(channel.foreign.routing.size() == 3);
    CHECK(count(parsed, "session.foreignKept", IssueSeverity::Info) == 7);
}

TEST_CASE("ws195e a session without unknown pieces is written as before", "[ws195][ws195e][session][routing]")
{
    const auto golden = readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-golden-known.backline");
    const auto session = load(golden);
    for (const auto& channel : session.channels)
    {
        CHECK(channel.foreign == ForeignRouting{});
        CHECK_FALSE(foreignRoutingStatus(channel).dropped);
    }
    CHECK(serializeSession(session) == golden);
    // Las fixtures de d (claves por elemento, sin piezas enteras) tampoco ganan piezas.
    for (const char* name : {"ws195-d-future.backline", "ws195-d-rich.backline"})
    {
        INFO(name);
        const auto text = readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / name);
        const auto loaded = load(text);
        for (const auto& channel : loaded.channels)
        {
            CHECK(channel.foreign.sends.empty());
            CHECK(channel.foreign.nodes.empty());
            CHECK(channel.foreign.routing.empty());
        }
        CHECK(serializeSession(loaded) == text);
    }
}

TEST_CASE("ws195e after saving a dropped channel and loading it again nothing is left to count or to warn about",
          "[ws195][ws195e][session][routing][edit]")
{
    // «Se perderán al guardar» (huella cambiada, aún sin guardar) frente a «ya no están» (tras guardar y recargar).
    auto session = load(futureText());
    SessionEditor editor{session, limits};
    SendAdd add;
    add.channelId = ChannelId{2};
    add.toBus = ChannelId{4};
    run(editor, add);
    const auto before = foreignRoutingStatus(session.channels[1]);
    CHECK(before.dropped); // antes de guardar: se perderán
    CHECK((before.sends == 1 && before.nodes == 1 && before.routing == 3));
    const auto reloaded = parseSession(serializeSession(session));
    REQUIRE(reloaded.session.has_value());
    const auto after = foreignRoutingStatus(reloaded.session->channels[1]);
    CHECK((after.sends == 0 && after.nodes == 0 && after.routing == 0));
    CHECK_FALSE(after.dropped); // tras guardar y recargar: ya no están, no hay nada que avisar de ese canal
    CHECK(count(reloaded, "session.foreignKept", IssueSeverity::Info) == 1); // sólo las de ch1 (nd12), que no se tocó
    // ch1 sigue con las suyas y sin descartar.
    const auto ch1 = foreignRoutingStatus(reloaded.session->channels[0]);
    CHECK((ch1.sends == 1 && !ch1.dropped));
}
