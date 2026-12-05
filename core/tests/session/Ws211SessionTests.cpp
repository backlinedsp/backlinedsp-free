// WS-211 (a) · ADR-0017 en la sesión: `channels[].inputGainDb`. Ida y vuelta (también por el puente sesión <-> grafo),
// sesiones sin la clave reescritas byte a byte, valores fuera de [−24, +12] que cargan saturados con
// `session.gainOutOfRange` (por debajo) o `session.inputGainClamped` (por encima, WS-229 b), que no aparece como clave
// desconocida y el esquema público al día. WS-215 retiró `chainOutGainDb`: lo que hace una sesión de la beta.17 que la
// trae se prueba en protocol/Ws215ProtocolTests.cpp. Sin motor. Nombres de TEST_CASE en ASCII.

#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/session/StripBridge.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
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

/// Voz (entrada, +6 de entrada), Guitarra (sin la clave) y un bus de efecto con −24 de entrada (el extremo del rango).
json baseDoc()
{
    return json::parse(R"({
  "format": "backlinedsp.session", "schemaVersion": 1, "id": "ws211-test", "name": "WS-211",
  "savedWith": {"app": "BacklineDSP Free", "version": "0.10.0", "os": "windows"},
  "audio": {"sampleRate": 48000, "bufferSize": 64, "deviceHint": {"type": "Simulated", "name": "Sim"}},
  "channels": [
    {"id": "ch1", "name": "Voz", "color": "#E0A030", "in": [1], "out": [1, 2], "gainDb": 0.0, "mute": false,
     "inputGainDb": 6.0, "chain": ["pl1"],
     "sends": [{"id": "nd4", "to": "ch3", "pre": true, "gainDb": -6.0, "mute": false}]},
    {"id": "ch2", "name": "Guitarra", "color": "#30A0E0", "in": [2], "out": [1, 2], "gainDb": -3.0, "mute": false,
     "chain": []},
    {"id": "ch3", "name": "Reverb", "color": "#A060E0", "kind": "bus", "busWidth": 2, "out": [3, 4], "gainDb": 0.0,
     "mute": false, "inputGainDb": -24.0, "chain": []}
  ],
  "plugins": [
    {"id": "pl1", "label": "EQ", "bypass": false, "ref": {"format": "CLAP", "uid": "eq", "name": "EQ", "vendor": "T", "version": "1", "path": ""}, "params": []}
  ],
  "snapshots": [],
  "nextId": {"ch": 4, "pl": 2, "sn": 1, "nd": 5}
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

std::vector<std::string> keysOf(const json& object)
{
    std::vector<std::string> keys;
    for (auto it = object.begin(); it != object.end(); ++it)
        keys.push_back(it.key());
    return keys;
}

json schemaDoc()
{
    return json::parse(readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / ".." / ".." / ".." / "docs" / "schema" /
                               "backline-1.schema.json"));
}
} // namespace

TEST_CASE("session: stage gains round trip", "[ws211a][session]")
{
    const auto parsed = parseDoc(baseDoc());
    REQUIRE(parsed.session.has_value());
    CHECK(countIssues(parsed, "session.gainOutOfRange") == 0);
    const SessionModel& session = *parsed.session;
    REQUIRE(session.channels.size() == 3);
    CHECK(session.channels[0].inputGainDb == 6.0f);
    CHECK(session.channels[1].inputGainDb == 0.0f); // sin la clave: 0 dB
    CHECK(session.channels[2].inputGainDb == -24.0f);
    for (const auto& channel : session.channels)
        CHECK(channel.unknown.empty()); // es clave conocida: no se guarda aparte ni se duplica

    // Se escribe detrás de `mute`, sólo en los canales que la tienen distinta de 0.
    const auto text = serializeSession(session);
    const auto saved = json::parse(text);
    CHECK(keysOf(saved["channels"][0]) == std::vector<std::string>{"id", "name", "color", "in", "out", "gainDb", "mute",
                                                                   "inputGainDb", "chain", "sends"});
    CHECK(saved["channels"][0]["inputGainDb"] == 6.0);
    CHECK_FALSE(saved["channels"][1].contains("inputGainDb"));
    CHECK(saved["channels"][2]["inputGainDb"] == -24.0);
    CHECK(text.find("chainOutGainDb") == std::string::npos); // WS-215: el motor nuevo no la escribe
    CHECK(saved["channels"] == baseDoc()["channels"]); // el documento escrito a mano ya estaba en el formato del motor

    // Guardar -> cargar -> guardar: los mismos bytes. Un paso de 0,1 dB vuelve exacto (float más corto).
    SessionModel tenth = session;
    tenth.channels[1].inputGainDb = -3.7f;
    tenth.channels[2].inputGainDb = 0.1f;
    for (const SessionModel* model : std::vector<const SessionModel*>{&session, &tenth})
    {
        const auto first = serializeSession(*model);
        const auto again = parseSession(first);
        REQUIRE(again.session.has_value());
        CHECK(again.session->channels == model->channels);
        CHECK(serializeSession(*again.session) == first);
    }

    // Puente sesión <-> grafo: el strip la lleva y applyStrip la devuelve.
    for (const auto& channel : session.channels)
    {
        const ChannelStrip strip = toStripDescription(channel, session);
        CHECK(strip.inputGainDb == channel.inputGainDb);
        CHECK(applyStrip(channel, strip) == channel);
        CHECK(applyStrip(channel, toFreeForm(strip)).inputGainDb == channel.inputGainDb);
        CHECK(applyStrip(channel, toLinearForm(toFreeForm(strip))) == channel);
        ChannelModel blank = channel;
        blank.inputGainDb = 0.0f;
        CHECK(applyStrip(blank, strip) == channel);
    }
}

TEST_CASE("session: legacy channel without stage gains is byte identical", "[ws211a][session]")
{
    // Los golden de WS-192 los escribió un binario anterior a WS-211: sin las claves cargan a 0 dB y el código nuevo
    // escribe exactamente los mismos bytes.
    for (const char* name : {"ws192-golden-session-v1-example.backline", "ws192-golden-annex-e-routing.backline"})
    {
        INFO(name);
        const auto golden = readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / name);
        REQUIRE_FALSE(golden.empty());
        const auto parsed = parseSession(golden);
        REQUIRE(parsed.session.has_value());
        for (const auto& channel : parsed.session->channels)
            CHECK(channel.inputGainDb == 0.0f);
        const auto text = serializeSession(*parsed.session);
        CHECK(text == golden);
        CHECK(text.find("inputGainDb") == std::string::npos);
        CHECK(text.find("chainOutGainDb") == std::string::npos);
    }
    // La clave escrita a mano con 0 (o −0) carga y desaparece al guardar (0 = sin clave, como antes de WS-211).
    auto doc = baseDoc();
    doc["channels"][1]["inputGainDb"] = -0.0;
    const auto parsed = parseDoc(doc);
    REQUIRE(parsed.session.has_value());
    const auto saved = json::parse(serializeSession(*parsed.session));
    CHECK(keysOf(saved["channels"][1]) ==
          std::vector<std::string>{"id", "name", "color", "in", "out", "gainDb", "mute", "chain"});
}

TEST_CASE("session: out of range stage gain saturates with warning", "[ws211a][session][validation]")
{
    auto doc = baseDoc();
    // WS-229 (b): antes de esta tarea +30 saturaba a +24 con `gainOutOfRange` y +24 era el extremo sin aviso. Ahora el
    // tope es +12: lo que pasa de él va al aviso único `session.inputGainClamped` (ver Ws229bSessionTests.cpp); por
    // debajo del mínimo sigue el `gainOutOfRange` de siempre.
    doc["channels"][0]["inputGainDb"] = 30.0;     // por encima del tope
    doc["channels"][1]["inputGainDb"] = -1.0e300; // cabe en un double, no en un float; por debajo (no es silencio: −24)
    doc["channels"][2]["inputGainDb"] = 12.0;     // el extremo entra sin aviso
    const auto result = parseDoc(doc);
    REQUIRE(result.session.has_value()); // la sesión no se rechaza
    CHECK(countIssues(result, "session.gainOutOfRange") == 1);
    CHECK(countIssues(result, "session.inputGainClamped") == 1);
    const auto& channels = result.session->channels;
    CHECK(channels[0].inputGainDb == 12.0f);
    CHECK(channels[1].inputGainDb == -24.0f);
    CHECK(channels[2].inputGainDb == 12.0f);
    for (const auto& channel : channels)
        CHECK(channel.unknown.empty());
    const auto first = std::find_if(result.issues.begin(), result.issues.end(),
                                    [](const SessionIssue& i) { return i.code == "session.gainOutOfRange"; });
    REQUIRE(first != result.issues.end());
    CHECK(first->severity == IssueSeverity::Warning);
    CHECK(first->pointer == "/channels/1/inputGainDb");
    // WS-232: antes «El canal ch2 guarda inputGainDb -1e+300, fuera del rango del motor (de -24 a +12 dB); se carga a
    // -24 dB.»
    CHECK(first->message.find("Canal 2 \xC2\xB7 ") == 0);
    CHECK(first->message.find(": la ganancia de entrada guardada (\xE2\x88\x92"
                              "1e+300 dB) est\xC3\xA1"
                              " fuera del rango permitido (de "
                              "\xE2\x88\x92"
                              "24,0 dB a +12,0 dB); se carga en \xE2\x88\x92"
                              "24,0 dB.") != std::string::npos);

    // Guardada otra vez ya va en rango (y vuelve a cargar sin avisos).
    const auto again = parseSession(serializeSession(*result.session));
    REQUIRE(again.session.has_value());
    CHECK(countIssues(again, "session.gainOutOfRange") == 0);

    // Un valor que no es un número rechaza la sesión, como `gainDb`.
    auto wrong = baseDoc();
    wrong["channels"][0]["inputGainDb"] = "alto";
    CHECK_FALSE(parseDoc(wrong).session.has_value());
}

TEST_CASE("session: stage gains in the public schema", "[ws211a][session][schema]")
{
    // El esquema público describe la clave como número sin mínimo ni máximo (una sesión guardada fuera de rango sigue
    // validando y carga saturada) y toda clave que escribe el motor en un canal está en sus propiedades. WS-215:
    // `chainOutGainDb` sigue descrita (una sesión antigua puede traerla; el motor la descarta al cargar); su texto se
    // comprueba en protocol/Ws215ProtocolTests.cpp.
    const auto schema = schemaDoc();
    const auto& properties = schema.at("$defs").at("channel").at("properties");
    for (const char* key : {"inputGainDb"})
    {
        INFO(key);
        REQUIRE(properties.contains(key));
        CHECK(properties.at(key).at("type") == "number");
        CHECK_FALSE(properties.at(key).contains("minimum"));
        CHECK_FALSE(properties.at(key).contains("maximum"));
        CHECK(properties.at(key).at("description").get<std::string>().find("WS-211") != std::string::npos);
    }
    CHECK(schema.at("properties").at("schemaVersion").at("const") == 1); // aditivo: schemaVersion sigue en 1
    const auto parsed = parseDoc(baseDoc());
    REQUIRE(parsed.session.has_value());
    const auto written = json::parse(serializeSession(*parsed.session)); // WS-256: en una variable (el temporal moría)
    REQUIRE_FALSE(written.at("channels").empty());
    for (const auto& channel : written.at("channels"))
        for (const auto& key : keysOf(channel))
        {
            INFO(key);
            CHECK(properties.contains(key));
        }
}
