// Tests de WS-164 en la sesión (ADR-0013 dec. 6 y 7; enmienda de ADR-0004): `channels[].outBus`, `channels[].busRole`
// y `sends[].from`. Ida y vuelta, sesiones sin las claves reescritas byte a byte, referencias inválidas y ciclos que se
// vacían con aviso sin impedir la carga, y el puente sesión <-> grafo. Sin motor. Nombres de TEST_CASE en ASCII.

#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/session/StripBridge.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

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

/// Sesión con un canal que sale al grupo ch5 y envía a la reverb ch6 tomando tras su EQ y desde su entrada, y otro
/// canal (libre) que envía a la reverb tomando tras su Suma nd7.
json baseDoc()
{
    return json::parse(R"({
  "format": "backlinedsp.session", "schemaVersion": 1, "id": "ws164-test", "name": "WS-164",
  "savedWith": {"app": "BacklineDSP Free", "version": "0.10.0", "os": "windows"},
  "audio": {"sampleRate": 48000, "bufferSize": 64, "deviceHint": {"type": "Simulated", "name": "Sim"}},
  "channels": [
    {"id": "ch1", "name": "Voz", "color": "#E0A030", "in": [1], "out": [], "outBus": "ch5", "gainDb": 0.0,
     "mute": false, "chain": ["pl1", "pl2"],
     "sends": [{"id": "nd3", "to": "ch6", "from": "pl1", "pre": false, "gainDb": -6.0, "mute": false},
               {"id": "nd4", "to": "ch6", "from": "in", "pre": true, "gainDb": -12.0, "mute": false}]},
    {"id": "ch2", "name": "Guitarra", "color": "#30A0E0", "in": [2], "out": [1, 2], "gainDb": 0.0, "mute": false,
     "chain": ["pl3"],
     "sends": [{"id": "nd8", "to": "ch6", "from": "nd7", "pre": false, "gainDb": -3.0, "mute": false}],
     "nodes": [{"id": "nd7", "kind": "sum"}, {"id": "nd9", "kind": "send"}],
     "routing": [{"from": "in", "to": "pl3"}, {"from": "pl3", "to": "nd7"}, {"from": "nd7", "to": "pre"}]},
    {"id": "ch5", "name": "Grupo", "color": "#60C060", "kind": "bus", "busWidth": 2, "busRole": "group",
     "out": [1, 2], "gainDb": 0.0, "mute": false, "chain": []},
    {"id": "ch6", "name": "Reverb", "color": "#A060E0", "kind": "bus", "busWidth": 2, "out": [3, 4], "gainDb": 0.0,
     "mute": false, "chain": []}
  ],
  "plugins": [
    {"id": "pl1", "label": "EQ", "bypass": false, "ref": {"format": "CLAP", "uid": "eq", "name": "EQ", "vendor": "T", "version": "1", "path": ""}, "params": []},
    {"id": "pl2", "label": "Comp", "bypass": false, "ref": {"format": "CLAP", "uid": "comp", "name": "Comp", "vendor": "T", "version": "1", "path": ""}, "params": []},
    {"id": "pl3", "label": "Amp", "bypass": false, "ref": {"format": "CLAP", "uid": "amp", "name": "Amp", "vendor": "T", "version": "1", "path": ""}, "params": []}
  ],
  "snapshots": [],
  "nextId": {"ch": 7, "pl": 4, "sn": 1, "nd": 10}
})");
}

SessionParseResult parseDoc(const json& doc)
{
    return parseSession(doc.dump());
}

std::size_t countIssues(const SessionParseResult& result, std::string_view code)
{
    return static_cast<std::size_t>(std::count_if(result.issues.begin(), result.issues.end(),
                                                  [&](const SessionIssue& i) { return i.code == code; }));
}

const ChannelModel& channelOf(const SessionModel& session, std::uint32_t id)
{
    const auto it = std::find_if(session.channels.begin(), session.channels.end(),
                                 [&](const ChannelModel& c) { return c.id.value == id; });
    REQUIRE(it != session.channels.end());
    return *it;
}

std::vector<std::string> keysOf(const json& object)
{
    std::vector<std::string> keys;
    for (auto it = object.begin(); it != object.end(); ++it)
        keys.push_back(it.key());
    return keys;
}

constexpr Endpoint kIn{EndpointKind::In, 0};
} // namespace

TEST_CASE("session: out bus and send from round trip", "[ws164][session]")
{
    const auto parsed = parseDoc(baseDoc());
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.issues.empty());
    const SessionModel& session = *parsed.session;
    const auto& voice = channelOf(session, 1);
    CHECK(voice.outBus == ChannelId{5});
    REQUIRE(voice.sends.size() == 2);
    CHECK(voice.sends[0].from == Endpoint{EndpointKind::Plugin, 1});
    CHECK_FALSE(voice.sends[0].pre);
    CHECK(voice.sends[1].from == kIn);
    CHECK(voice.sends[1].pre);
    CHECK(channelOf(session, 2).sends[0].from == Endpoint{EndpointKind::Node, 7});
    CHECK_FALSE(channelOf(session, 2).outBus.isValid());
    CHECK(channelOf(session, 5).busRole == BusRole::Group);
    CHECK(channelOf(session, 6).busRole == BusRole::Fx);

    // Escritura: `outBus` tras `out`, `busRole` tras `busWidth` y `from` tras `to`; el resto, como siempre.
    const auto text = serializeSession(session);
    const auto saved = json::parse(text);
    CHECK(keysOf(saved["channels"][0]) ==
          std::vector<std::string>{"id", "name", "color", "in", "out", "outBus", "gainDb", "mute", "chain", "sends"});
    CHECK(saved["channels"][0]["outBus"] == "ch5");
    CHECK(keysOf(saved["channels"][0]["sends"][0]) ==
          std::vector<std::string>{"id", "to", "from", "pre", "gainDb", "mute"});
    CHECK(saved["channels"][0]["sends"][1]["from"] == "in");
    CHECK(saved["channels"][1]["sends"][0]["from"] == "nd7");
    CHECK(keysOf(saved["channels"][2]) == std::vector<std::string>{"id", "name", "color", "kind", "busWidth", "busRole",
                                                                   "out", "gainDb", "mute", "chain"});
    CHECK_FALSE(saved["channels"][3].contains("busRole"));
    CHECK(saved["channels"] == baseDoc()["channels"]);

    // Punto fijo: releer y reescribir da los mismos bytes y el mismo modelo.
    const auto again = parseSession(text);
    REQUIRE(again.session.has_value());
    CHECK(again.issues.empty());
    CHECK(serializeSession(*again.session) == text);
    CHECK(again.session->channels == session.channels);

    // Puente sesión <-> grafo: la toma y la salida a bus viajan; para un canal lineal applyStrip es la inversa.
    const ChannelStrip strip = toStripDescription(voice, session);
    CHECK(strip.outBus == ChannelId{5});
    CHECK(strip.sends[0].tap == makeNodeId(NodeSpace::Plugin, 1));
    CHECK(strip.sends[1].tap == makeNodeId(NodeSpace::ChannelInput, 1));
    CHECK(applyStrip(voice, strip) == voice);
    const auto& guitar = channelOf(session, 2);
    CHECK(toStripDescription(guitar, session).sends[0].tap == makeNodeId(NodeSpace::Host, 7));
    CHECK(applyStrip(guitar, toStripDescription(guitar, session)) == guitar);
    ChannelModel group = channelOf(session, 5);
    ChannelStrip groupStrip = toStripDescription(group, session);
    CHECK(applyStrip(group, groupStrip).busRole == BusRole::Group); // sólo de la sesión: se conserva el de la base

    // Normalización al leer: "pre"/"trim" son la toma clásica y "chN.in" del propio canal es "in".
    auto doc = baseDoc();
    doc["channels"][0]["sends"][0]["from"] = "pre";  // pre: false en el documento -> pre-fader
    doc["channels"][0]["sends"][1]["from"] = "trim"; // pre: true en el documento -> post-fader
    doc["channels"][1]["sends"][0]["from"] = "ch2.in";
    const auto normalized = parseDoc(doc);
    REQUIRE(normalized.session.has_value());
    CHECK(normalized.issues.empty());
    const auto& n1 = channelOf(*normalized.session, 1);
    CHECK_FALSE(n1.sends[0].from.has_value());
    CHECK(n1.sends[0].pre);
    CHECK_FALSE(n1.sends[1].from.has_value());
    CHECK_FALSE(n1.sends[1].pre);
    CHECK(channelOf(*normalized.session, 2).sends[0].from == kIn);
    const auto rewritten = json::parse(serializeSession(*normalized.session));
    CHECK_FALSE(rewritten["channels"][0]["sends"][0].contains("from"));
    CHECK(rewritten["channels"][1]["sends"][0]["from"] == "in");
}

TEST_CASE("session: legacy channel is rewritten byte identical", "[ws164][session]")
{
    // Los golden de WS-192 los escribió un binario anterior a WS-164: sin `outBus`, `busRole` ni `from` el código nuevo
    // escribe exactamente los mismos bytes (canales de entrada, buses y envíos con toma clásica incluidos).
    for (const char* name : {"ws192-golden-session-v1-example.backline", "ws192-golden-annex-e-routing.backline"})
    {
        INFO(name);
        const auto golden = readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / name);
        REQUIRE_FALSE(golden.empty());
        const auto parsed = parseSession(golden);
        REQUIRE(parsed.session.has_value());
        for (const auto& channel : parsed.session->channels)
        {
            CHECK_FALSE(channel.outBus.isValid());
            CHECK(channel.busRole == BusRole::Fx);
            for (const auto& send : channel.sends)
                CHECK_FALSE(send.from.has_value());
        }
        const auto text = serializeSession(*parsed.session);
        CHECK(text == golden);
        CHECK(text.find("outBus") == std::string::npos);
        CHECK(text.find("busRole") == std::string::npos);
        const auto written = json::parse(text); // WS-256: en una variable (el temporal moría antes del bucle)
        for (const auto& channel : written.at("channels")) // `from` también es clave de `routing`: sólo envíos
            if (channel.contains("sends"))
                for (const auto& send : channel["sends"])
                    CHECK_FALSE(send.contains("from"));
    }
    // Y un canal sin las claves dentro de una sesión que sí las usa se escribe con las claves de siempre.
    auto doc = baseDoc();
    const auto parsed = parseDoc(doc);
    REQUIRE(parsed.session.has_value());
    const auto saved = json::parse(serializeSession(*parsed.session));
    CHECK(keysOf(saved["channels"][3]) ==
          std::vector<std::string>{"id", "name", "color", "kind", "busWidth", "out", "gainDb", "mute", "chain"});
    CHECK(saved["channels"][3] == doc["channels"][3]);
}

TEST_CASE("session: invalid out bus and from are dropped with warning", "[ws164][session][validation]")
{
    auto doc = baseDoc();
    doc["channels"][0]["outBus"] = "ch9";            // no existe
    doc["channels"][1]["outBus"] = "ch1";            // es un canal de entrada
    doc["channels"][2]["outBus"] = "ch5";            // el propio canal
    doc["channels"][3]["outBus"] = 42;               // ilegible
    doc["channels"][0]["sends"][0]["from"] = "pl3";  // plugin de OTRO canal (ch2)
    doc["channels"][0]["sends"][1]["from"] = "pl99"; // no existe
    doc["channels"][1]["sends"][0]["from"] = "nd9";  // nodo del canal, pero no es una Suma
    doc["channels"][1]["sends"].push_back({{"id", "nd11"}, {"to", "ch6"}, {"from", "ch1.in"}}); // entrada de otro canal
    doc["channels"][1]["sends"].push_back({{"id", "nd12"}, {"to", "ch6"}, {"from", "xyz"}});    // ilegible
    doc["channels"][1]["sends"].push_back({{"id", "nd13"}, {"to", "ch6"}, {"from", "nd99"}});   // no existe
    doc["nextId"]["nd"] = 14;
    const auto result = parseDoc(doc);
    REQUIRE(result.session.has_value()); // nada de esto impide cargar
    const SessionModel& session = *result.session;
    for (const auto& channel : session.channels)
    {
        INFO(toString(channel.id));
        CHECK_FALSE(channel.outBus.isValid());
        for (const auto& send : channel.sends)
            CHECK_FALSE(send.from.has_value());
    }
    CHECK(countIssues(result, "session.danglingReference") == 3 + 5);
    // WS-195 (d): `from: "xyz"` es un texto que esta versión no reconoce (de una versión posterior), no una toma
    // inválida: antes era el segundo `invalidRouting` (Warning) y se descartaba; ahora es un `foreignKept` (Info) y se
    // conserva. Queda un `invalidRouting`: el `outBus: 42` (no es texto).
    CHECK(countIssues(result, "session.invalidRouting") == 1);
    CHECK(countIssues(result, "session.foreignKept") == 1);
    // Los envíos siguen, con su nivel y su toma clásica.
    REQUIRE(channelOf(session, 1).sends.size() == 2);
    CHECK(channelOf(session, 1).sends[0].gainDb == -6.0f);
    CHECK_FALSE(channelOf(session, 1).sends[0].pre);
    CHECK(channelOf(session, 1).sends[1].pre);
    CHECK(channelOf(session, 2).sends.size() == 4);
    // Y al guardar ya no aparecen, salvo el texto ilegible de nd12, que se conserva tal cual (WS-195 d; antes también
    // se descartaba).
    const auto saved = json::parse(serializeSession(session));
    for (const auto& channel : saved["channels"])
    {
        CHECK_FALSE(channel.contains("outBus"));
        if (channel.contains("sends"))
            for (const auto& send : channel["sends"])
            {
                if (send["id"] == "nd12")
                    CHECK(send["from"] == "xyz");
                else
                    CHECK_FALSE(send.contains("from"));
            }
    }
}

TEST_CASE("session: out bus and tap cycles at load are dropped with warning", "[ws164][session][validation][cycle]")
{
    // Grupo ch5 -> ch6 y ch6 -> ch5 (editado a mano): se vacían las dos salidas implicadas; la de Voz (ch1 -> ch5) no
    // está en el bucle y se conserva.
    auto doc = baseDoc();
    doc["channels"][2]["outBus"] = "ch6";
    doc["channels"][3]["outBus"] = "ch5";
    auto result = parseDoc(doc);
    REQUIRE(result.session.has_value());
    CHECK(countIssues(result, "session.routingCycle") == 2);
    CHECK(channelOf(*result.session, 1).outBus == ChannelId{5});
    CHECK_FALSE(channelOf(*result.session, 5).outBus.isValid());
    CHECK_FALSE(channelOf(*result.session, 6).outBus.isValid());

    // Una toma que cierra un bucle que la toma clásica no cerraría: Voz envía a la reverb desde pl2 (que no va al pre)
    // y la reverb envía a la key de pl2. La toma vuelve a la clásica y la sesión carga sin ciclos.
    doc = baseDoc();
    doc["channels"][0]["routing"] = json::parse(R"([{"from": "in", "to": "pl1"}, {"from": "pl1", "to": "pre"}])");
    doc["channels"][0]["sends"][0]["from"] = "pl2";
    doc["channels"][3]["sends"] = json::parse(R"([{"id": "nd10", "to": "pl2:sidechain", "pre": true}])");
    doc["nextId"]["nd"] = 11;
    result = parseDoc(doc);
    REQUIRE(result.session.has_value());
    CHECK(countIssues(result, "session.routingCycle") == 1);
    CHECK_FALSE(channelOf(*result.session, 1).sends[0].from.has_value());
    CHECK(channelOf(*result.session, 1).sends[1].from == kIn); // la otra toma no estaba en el bucle
    RackLayout rack;
    for (const auto& channel : result.session->channels)
        rack.channels.push_back(toStripDescription(channel, *result.session));
    CHECK_FALSE(hasCycle(describeRack(rack)));

    // Corrección tras el QA (cobertura): Voz sale al grupo ch5 y el grupo envía a la key del compresor de Voz (pl2):
    // trim(Voz) -> ch5 -> ... -> pl2.sidechain -> pl2 -> trim(Voz). Se vacía la salida a bus; el envío a la key queda.
    doc = baseDoc();
    doc["channels"][2]["sends"] = json::parse(R"([{"id": "nd10", "to": "pl2:sidechain", "pre": true}])");
    doc["nextId"]["nd"] = 11;
    result = parseDoc(doc);
    REQUIRE(result.session.has_value());
    CHECK(countIssues(result, "session.routingCycle") == 1);
    CHECK_FALSE(channelOf(*result.session, 1).outBus.isValid());
    CHECK(channelOf(*result.session, 5).sends.size() == 1);

    // Límite conocido (QA): se vacían TODAS las salidas a bus que están en el bucle, no la mínima. Tres grupos en
    // bucle (ch5 -> ch6 -> ch7 -> ch5) pierden las tres salidas aunque bastaría con quitar una.
    doc = baseDoc();
    doc["channels"].push_back({{"id", "ch7"},
                               {"name", "Grupo 2"},
                               {"color", "#E06060"},
                               {"kind", "bus"},
                               {"busWidth", 2},
                               {"out", json::array()},
                               {"outBus", "ch5"},
                               {"gainDb", 0.0},
                               {"mute", false},
                               {"chain", json::array()}});
    doc["channels"][2]["outBus"] = "ch6";
    doc["channels"][3]["outBus"] = "ch7";
    doc["nextId"]["ch"] = 8;
    result = parseDoc(doc);
    REQUIRE(result.session.has_value());
    CHECK(countIssues(result, "session.routingCycle") == 3);
    for (const std::uint32_t bus : {5u, 6u, 7u})
        CHECK_FALSE(channelOf(*result.session, bus).outBus.isValid());
    CHECK(channelOf(*result.session, 1).outBus == ChannelId{5}); // fuera del bucle
}

TEST_CASE("session: every send from form validates against the public schema", "[ws164][session][schema]")
{
    // Corrección tras el QA: el esquema público admite en `from` lo mismo que el lector acepta (lo que escribe el motor
    // y lo que normaliza al leer) y rechaza lo que el lector descarta por ilegible. El patrón se lee del propio
    // esquema.
    const auto schema = json::parse(readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / ".." / ".." / ".." / "docs" /
                                            "schema" / "backline-1.schema.json"));
    const auto& defs = schema.at("$defs");
    const auto patternOf = [&](const json& property)
    {
        const json* resolved = &property;
        if (resolved->contains("$ref"))
        {
            const auto ref = resolved->at("$ref").get<std::string>(); // "#/$defs/endpoint"
            resolved = &defs.at(ref.substr(ref.rfind('/') + 1));
        }
        return std::regex(resolved->at("pattern").get<std::string>());
    };
    const std::regex fromPattern = patternOf(defs.at("send").at("properties").at("from"));
    const std::regex channelPattern = patternOf(defs.at("channel").at("properties").at("outBus"));
    const auto& roles = defs.at("channel").at("properties").at("busRole").at("enum");

    // 1. Lo que escribe el motor: "in", "plN" y "ndN" en `from`, `outBus` y `busRole`.
    const auto parsed = parseDoc(baseDoc());
    REQUIRE(parsed.session.has_value());
    const auto saved = json::parse(serializeSession(*parsed.session));
    std::vector<std::string> written;
    for (const auto& channel : saved["channels"])
    {
        if (channel.contains("outBus"))
            CHECK(std::regex_match(channel["outBus"].get<std::string>(), channelPattern));
        if (channel.contains("busRole"))
            CHECK(std::find(roles.begin(), roles.end(), channel["busRole"]) != roles.end());
        if (channel.contains("sends"))
            for (const auto& send : channel["sends"])
                if (send.contains("from"))
                {
                    written.push_back(send["from"].get<std::string>());
                    CHECK(std::regex_match(written.back(), fromPattern));
                }
    }
    CHECK(written == std::vector<std::string>{"pl1", "in", "nd7"});

    // 2. Lo que el lector acepta y normaliza también lo admite el esquema (en ch2: in, pl3 y nd7 son suyos).
    for (const char* form : {"in", "pl3", "nd7", "pre", "trim", "ch2.in"})
    {
        INFO(form);
        CHECK(std::regex_match(std::string(form), fromPattern));
        auto doc = baseDoc();
        doc["channels"][1]["sends"][0]["from"] = form;
        const auto result = parseDoc(doc);
        REQUIRE(result.session.has_value());
        CHECK(result.issues.empty());
    }

    // 3. Lo que el lector no reconoce tampoco lo admite el esquema. WS-195 (d): antes daba `session.invalidRouting` y
    // se descartaba; ahora da `session.foreignKept` (Info, el texto se conserva) y ya no hay `invalidRouting`.
    for (const char* form : {"xyz", "ch2.out", "pl0", "nd", "", "pre:1"})
    {
        INFO(form);
        CHECK_FALSE(std::regex_match(std::string(form), fromPattern));
        auto doc = baseDoc();
        doc["channels"][1]["sends"][0]["from"] = form;
        const auto result = parseDoc(doc);
        REQUIRE(result.session.has_value());
        CHECK(countIssues(result, "session.foreignKept") == 1);
        CHECK(countIssues(result, "session.invalidRouting") == 0);
    }
}

TEST_CASE("session: bus role round trip and default fx", "[ws164][session]")
{
    // "group" se lee y se escribe; sin la clave el bus es de efecto y no se escribe nada.
    auto parsed = parseDoc(baseDoc());
    REQUIRE(parsed.session.has_value());
    CHECK(channelOf(*parsed.session, 5).busRole == BusRole::Group);
    CHECK(channelOf(*parsed.session, 6).busRole == BusRole::Fx);
    auto saved = json::parse(serializeSession(*parsed.session));
    CHECK(saved["channels"][2]["busRole"] == "group");
    CHECK_FALSE(saved["channels"][3].contains("busRole"));

    // "fx" explícito se lee como el valor por defecto (y se omite al escribir).
    auto doc = baseDoc();
    doc["channels"][3]["busRole"] = "fx";
    parsed = parseDoc(doc);
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.issues.empty());
    CHECK(channelOf(*parsed.session, 6).busRole == BusRole::Fx);
    CHECK_FALSE(json::parse(serializeSession(*parsed.session))["channels"][3].contains("busRole"));

    // Un papel de una versión futura se conserva tal cual (clave desconocida) y el bus se trata como de efecto.
    doc = baseDoc();
    doc["channels"][3]["busRole"] = "monitor";
    parsed = parseDoc(doc);
    REQUIRE(parsed.session.has_value());
    CHECK(countIssues(parsed, "session.unknownBusRole") == 1);
    CHECK(channelOf(*parsed.session, 6).busRole == BusRole::Fx);
    CHECK(json::parse(serializeSession(*parsed.session))["channels"][3]["busRole"] == "monitor");

    // Un canal de entrada no es un grupo: se avisa y se descarta.
    doc = baseDoc();
    doc["channels"][1]["busRole"] = "group";
    parsed = parseDoc(doc);
    REQUIRE(parsed.session.has_value());
    CHECK(countIssues(parsed, "session.invalidBusRole") == 1);
    CHECK(channelOf(*parsed.session, 2).busRole == BusRole::Fx);
    CHECK_FALSE(json::parse(serializeSession(*parsed.session))["channels"][1].contains("busRole"));

    // El papel no cambia el grafo: un grupo y un bus de efecto se describen igual.
    ChannelModel fx = channelOf(*parsed.session, 6);
    ChannelModel group = fx;
    group.busRole = BusRole::Group;
    CHECK(toStripDescription(fx, *parsed.session) == toStripDescription(group, *parsed.session));
}
