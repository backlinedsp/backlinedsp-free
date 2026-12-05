// WS-215: la ganancia de salida de la cadena (`chainOutGainDb`, WS-211) se retira de la sesión y del protocolo. Una
// sesión de la beta.17 o la beta.18 que la trae carga sin aplicarla, con UN aviso que nombra todos los canales
// afectados (`session.chainOutGainRetired`), y la descarta: al guardar desaparece, y el aviso con ella (decisión del
// proyecto, 2026-11-17); una sin la clave no avisa. `channel.set {chainOutGainDb}` de un cliente antiguo no falla: se
// ignora y el motor avisa
// (`channel.chainOutGainRetired`); el estado ya no publica la clave; `meters.subscribe` con `chainOut` se acepta y no
// da datos. Sesión y códec puros y un motor sin audio (procesador nulo). Nombres de TEST_CASE en ASCII.

#include "Ws025Support.h"
#include "backlinedsp/audio/Meters.h"
#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/session/StripBridge.h"
#include "engine/SessionEditor.h"
#include "engine/ShowMode.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;

namespace
{
using ojson = nlohmann::ordered_json;
namespace fs = std::filesystem;

constexpr const char* kRetiredCode = "session.chainOutGainRetired";
/// Cola común de los avisos de carga.
constexpr const char* kRetiredTail =
    " ya no existe y no se aplica. Ajusta el fader si hace falta; al guardar la sesión, este aviso desaparece.";

/// Sesión guardada por la beta.17: Voz con −3 dB de salida de la cadena (y un plugin y un envío pre-fader al bus, que
/// la llevaba), Guitarra con +2,5, Bajo sin la clave y un bus con la clave a 0 (escrita a mano: la beta.17 no la
/// escribía con 0).
ojson beta17Doc()
{
    return ojson::parse(R"({
  "format": "backlinedsp.session", "schemaVersion": 1, "id": "ws215-beta17", "name": "Beta 17",
  "savedWith": {"app": "BacklineDSP Free", "version": "0.17.0-beta.17", "os": "windows"},
  "audio": {"sampleRate": 48000, "bufferSize": 64, "deviceHint": {"type": "Simulated", "name": "Sim"}},
  "channels": [
    {"id": "ch1", "name": "Voz", "color": "#E0A030", "in": [1], "out": [1, 2], "gainDb": 0.0, "mute": false,
     "inputGainDb": 6.0, "chainOutGainDb": -3.0, "chain": ["pl1"],
     "sends": [{"id": "nd5", "to": "ch4", "pre": true, "gainDb": -6.0, "mute": false}]},
    {"id": "ch2", "name": "Guitarra", "color": "#30A0E0", "in": [2], "out": [1, 2], "gainDb": -3.0, "mute": false,
     "chainOutGainDb": 2.5, "chain": []},
    {"id": "ch3", "name": "Bajo", "color": "#60E030", "in": [3], "out": [1, 2], "gainDb": 0.0, "mute": false,
     "chain": []},
    {"id": "ch4", "name": "Reverb", "color": "#A060E0", "kind": "bus", "busWidth": 2, "out": [3, 4], "gainDb": 0.0,
     "mute": false, "chainOutGainDb": 0.0, "chain": []}
  ],
  "plugins": [
    {"id": "pl1", "label": "EQ", "bypass": false, "ref": {"format": "CLAP", "uid": "eq", "name": "EQ", "vendor": "T", "version": "1", "path": ""}, "params": []}
  ],
  "snapshots": [],
  "nextId": {"ch": 5, "pl": 2, "sn": 1, "nd": 6}
})");
}

std::vector<const SessionIssue*> issuesWith(const SessionParseResult& result, std::string_view code)
{
    std::vector<const SessionIssue*> found;
    for (const auto& issue : result.issues)
        if (issue.code == code)
            found.push_back(&issue);
    return found;
}

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

template <typename T> T parseAs(const std::string& message)
{
    ErrorInfo error;
    const auto parsed = parseClientMessage(message, error);
    INFO(message);
    REQUIRE(parsed.has_value());
    const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
    REQUIRE(envelope != nullptr);
    const auto* command = std::get_if<T>(&envelope->command);
    REQUIRE(command != nullptr);
    return *command;
}

ChannelSet retiredSet(std::uint32_t channel)
{
    ChannelSet c;
    c.channelId = ChannelId{channel};
    c.retiredChainOutGainDb = true;
    return c;
}
} // namespace

// --- sesión (CA2) ---

TEST_CASE("ws215 session: a beta17 chain output gain loads unapplied with one warning and is dropped on save",
          "[ws215][session]")
{
    const auto parsed = parseSession(beta17Doc().dump());
    REQUIRE(parsed.session.has_value()); // la sesión no se rechaza
    const SessionModel& session = *parsed.session;

    // UN aviso con los canales afectados (Voz y Guitarra), con el texto pedido; ni el bajo (sin la clave) ni el bus (a
    // 0).
    const auto warnings = issuesWith(parsed, kRetiredCode);
    REQUIRE(warnings.size() == 1);
    CHECK(warnings[0]->severity == IssueSeverity::Warning);
    CHECK(warnings[0]->pointer == "/channels");
    CHECK(warnings[0]->message == std::string("Voz (\xE2\x88\x92"
                                              "3,0 dB), Guitarra (+2,5 dB): la ganancia de salida de la cadena") +
                                      kRetiredTail);
    CHECK(issuesWith(parsed, "session.gainOutOfRange").empty());

    // No se aplica ni se pliega en el fader: el fader y la ganancia de entrada quedan como estaban.
    CHECK(session.channels[0].gainDb == 0.0f);
    CHECK(session.channels[0].inputGainDb == 6.0f);
    CHECK(session.channels[1].gainDb == -3.0f);
    const ChannelStrip strip = toStripDescription(session.channels[0], session);
    CHECK(strip.gainDb == 0.0f);
    CHECK(strip.inputGainDb == 6.0f);

    // Se descarta: no queda entre las claves desconocidas y no se vuelve a escribir (tampoco la del bus a 0).
    for (const auto& channel : session.channels)
        CHECK(channel.unknown.find("chainOutGainDb") == std::string::npos);
    const auto text = serializeSession(session);
    CHECK(text.find("chainOutGainDb") == std::string::npos);
    const auto saved = ojson::parse(text);
    CHECK(saved["channels"][0]["inputGainDb"] == 6.0); // la de entrada, igual que siempre

    // Volver a cargar lo guardado: ningún aviso y los mismos bytes al guardar otra vez.
    const auto again = parseSession(text);
    REQUIRE(again.session.has_value());
    CHECK(issuesWith(again, kRetiredCode).empty());
    CHECK(serializeSession(*again.session) == text);

    // Con un solo canal afectado, el aviso lo nombra delante y apunta a su clave.
    auto one = beta17Doc();
    one["channels"][1].erase("chainOutGainDb");
    const auto single = parseSession(one.dump());
    REQUIRE(single.session.has_value());
    const auto oneWarning = issuesWith(single, kRetiredCode);
    REQUIRE(oneWarning.size() == 1);
    CHECK(oneWarning[0]->pointer == "/channels/0/chainOutGainDb");
    CHECK(oneWarning[0]->message == std::string("Voz: la ganancia de salida de la cadena (\xE2\x88\x92"
                                                "3,0 dB)") +
                                        kRetiredTail);
}

TEST_CASE("ws215 session: a session without the key gives no warning", "[ws215][session]")
{
    for (const char* name : {"ws192-golden-session-v1-example.backline", "ws192-golden-annex-e-routing.backline",
                             "session-v1-example.backline"})
    {
        INFO(name);
        const auto loaded = loadSessionFile(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / name);
        REQUIRE(loaded.session.has_value());
        CHECK(issuesWith(loaded, kRetiredCode).empty());
    }
    auto doc = beta17Doc();
    for (auto& channel : doc["channels"])
        channel.erase("chainOutGainDb");
    const auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());
    CHECK(issuesWith(parsed, kRetiredCode).empty());
    CHECK(serializeSession(*parsed.session).find("chainOutGainDb") == std::string::npos);
}

TEST_CASE("ws215 session: odd saved values are dropped and only numbers warn", "[ws215][session]")
{
    auto doc = beta17Doc();
    doc["channels"][0]["chainOutGainDb"] = "alto";  // no es un número: antes rechazaba la sesión; ya no se lee
    doc["channels"][1]["chainOutGainDb"] = 1.0e300; // fuera de todo rango: se avisa con el número corto
    doc["channels"][2]["chainOutGainDb"] = -0.26;   // se redondea a un decimal en el aviso
    const auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());
    const auto warnings = issuesWith(parsed, kRetiredCode);
    REQUIRE(warnings.size() == 1);
    CHECK(warnings[0]->message == std::string("Guitarra (+1e+300 dB), Bajo (\xE2\x88\x92"
                                              "0,3 dB): la ganancia de salida de la cadena") +
                                      kRetiredTail);
    CHECK(serializeSession(*parsed.session).find("chainOutGainDb") == std::string::npos); // todas se descartan
}

TEST_CASE("ws215 schema: chainOutGainDb is described as retired", "[ws215][session][schema]")
{
    const auto schema = ojson::parse(readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / ".." / ".." / ".." / "docs" /
                                             "schema" / "backline-1.schema.json"));
    const auto& property = schema.at("$defs").at("channel").at("properties").at("chainOutGainDb");
    const auto description = property.at("description").get<std::string>();
    CHECK(description.find("WS-215") != std::string::npos);
    CHECK(description.find("no se aplica") != std::string::npos);
}

// --- protocolo (CA3) ---

TEST_CASE("ws215 codec: channel.set with chainOutGainDb is accepted and flagged whatever its value", "[ws215][codec]")
{
    for (const char* value : {"-6", "0", "30", "1e39", "\"alto\"", "[1]"})
    {
        const auto message =
            std::string(R"({"type":"channel.set","id":3,"data":{"channelId":"ch1","chainOutGainDb":)") + value + "}}";
        const auto c = parseAs<ChannelSet>(message);
        CHECK(c.retiredChainOutGainDb);
        CHECK_FALSE(c.inputGainDb.has_value());
        CHECK_FALSE(c.gainDb.has_value());
    }
    // Junto a otros campos: esos se leen igual.
    const auto both = parseAs<ChannelSet>(
        R"({"type":"channel.set","id":4,"data":{"channelId":"ch1","inputGainDb":3,"chainOutGainDb":-3,"gainDb":-1}})");
    CHECK(both.retiredChainOutGainDb);
    REQUIRE(both.inputGainDb.has_value());
    CHECK(*both.inputGainDb == 3.0f);
    CHECK(*both.gainDb == -1.0f);
    // null = ausente: ni siquiera avisa.
    CHECK_FALSE(parseAs<ChannelSet>(R"({"type":"channel.set","id":5,"data":{"channelId":"ch1","chainOutGainDb":null}})")
                    .retiredChainOutGainDb);
    // Un cliente antiguo la manda por el cable (para los tests: el códec la escribe si está marcada).
    const auto wire = nlohmann::json::parse(serialize(ClientMessage{CommandEnvelope{6, retiredSet(1)}}));
    CHECK(wire.at("data").contains("chainOutGainDb"));
    // SHOW no la bloquea (se ignora).
    CHECK_FALSE(isLockedByShowMode(retiredSet(1)));
}

TEST_CASE("ws215 codec: meters.subscribe with chainOut is accepted", "[ws215][codec][meters]")
{
    const auto subscribe =
        parseAs<MetersSubscribe>(R"({"type":"meters.subscribe","id":7,"data":{"points":["channel","chainOut"]}})");
    REQUIRE(subscribe.points.size() == 2);
    CHECK(subscribe.points[1] == MeterPoint::RetiredChainOutput);
    CHECK_FALSE(isStageMeterPoint(MeterPoint::RetiredChainOutput)); // no enciende la medición de etapas
    const auto only = parseAs<MetersSubscribe>(R"({"type":"meters.subscribe","id":8,"data":{"points":["chainOut"]}})");
    REQUIRE(only.points.size() == 1); // no queda vacía: vacía serían los cuatro clásicos
    CHECK(only.points[0] == MeterPoint::RetiredChainOutput);
}

TEST_CASE("ws215 editor: the retired key changes nothing and the rest of the order applies", "[ws215][editor]")
{
    SessionModel session = routingSession();
    EditionLimits limits;
    SessionEditor editor{session, limits};
    const auto before = serializeSession(session);
    REQUIRE(editor.apply(retiredSet(1)).ok());
    CHECK(serializeSession(session) == before);

    ChannelSet withFader = retiredSet(1);
    withFader.gainDb = -2.0f;
    REQUIRE(editor.apply(withFader).ok());
    CHECK(session.channels[0].gainDb == -2.0f);
    CHECK(serializeSession(session).find("chainOutGainDb") == std::string::npos);

    const auto missing = editor.apply(retiredSet(99)); // un canal que no existe sigue siendo notFound.channel
    REQUIRE(missing.error.has_value());
    CHECK(missing.error->code == ErrorCode::NotFoundChannel);
}

TEST_CASE("ws215 engine: channel.set with chainOutGainDb does not fail warns and the state has no key",
          "[ws215][engine][protocol]")
{
    TestEngine e(routingSession());
    auto state = e.state();
    for (const auto& [id, channel] : state["channels"].items())
    {
        INFO(id);
        CHECK(channel.contains("inputGainDb"));
        CHECK_FALSE(channel.contains("chainOutGainDb"));
    }

    // Un cliente de la beta.17 manda «Poner a 0 dB» (chainOutGainDb: 0) junto al fader: ok, el fader se aplica y llega
    // un aviso antes del `result`.
    ChannelSet set = retiredSet(1);
    set.gainDb = -2.0f;
    std::vector<ServerMessage> seen;
    const auto result = e.call(set, &seen);
    CHECK(result.ok);
    const Notice* notice = nullptr;
    for (const auto& message : seen)
        if (const auto* n = std::get_if<Notice>(&message); n && n->code == "channel.chainOutGainRetired")
            notice = n;
    REQUIRE(notice != nullptr);
    CHECK(notice->level == NoticeLevel::Warning);
    CHECK(notice->message ==
          "Voz principal: la ganancia de salida de la cadena ya no existe; chainOutGainDb se ignora. "
          "Ajusta el fader si hace falta.");
    state = e.state();
    CHECK(state["channels"]["ch1"]["gainDb"] == -2.0);
    CHECK_FALSE(state["channels"]["ch1"].contains("chainOutGainDb"));

    // Sin la clave, ningún aviso.
    ChannelSet plain;
    plain.channelId = ChannelId{1};
    plain.gainDb = -1.0f;
    seen.clear();
    REQUIRE(e.call(plain, &seen).ok);
    CHECK(std::none_of(seen.begin(), seen.end(),
                       [](const ServerMessage& m)
                       {
                           const auto* n = std::get_if<Notice>(&m);
                           return n != nullptr && n->code == "channel.chainOutGainRetired";
                       }));

    // `meters.subscribe` con `chainOut` se acepta.
    MetersSubscribe subscribe;
    subscribe.points = {MeterPoint::RetiredChainOutput};
    CHECK(e.call(subscribe).ok);
}

TEST_CASE("ws215 engine: session.load of a beta17 session warns once and save drops the key",
          "[ws215][engine][session]")
{
    TestEngine e(routingSession());
    // La sesión del fixture como la habría guardado la beta.17 con −3 dB de salida en «Voz principal».
    auto doc = ojson::parse(serializeSession(routingSession()));
    doc["channels"][0]["chainOutGainDb"] = -3.0;
    const auto file = e.dataDir.path / "beta17.wstage";
    {
        std::ofstream out(file, std::ios::binary);
        out << doc.dump(2);
    }
    std::vector<ServerMessage> seen;
    REQUIRE(e.call(SessionLoad{file.generic_string()}, &seen).ok);
    std::vector<Notice> notices;
    for (const auto& message : seen)
        if (const auto* n = std::get_if<Notice>(&message); n && n->code == kRetiredCode)
            notices.push_back(*n);
    REQUIRE(notices.size() == 1);
    CHECK(notices[0].level == NoticeLevel::Warning);
    CHECK(notices[0].message == std::string("Voz principal: la ganancia de salida de la cadena (\xE2\x88\x92"
                                            "3,0 dB)") +
                                    kRetiredTail);
    auto state = e.state();
    CHECK(state["channels"]["ch1"]["gainDb"] == 0.0); // no se pliega en el fader
    CHECK_FALSE(state["channels"]["ch1"].contains("chainOutGainDb"));

    // Guardar (como) descarta la clave, y al volver a abrir lo guardado ya no hay aviso.
    const auto copy = e.dataDir.path / "copia.wstage";
    REQUIRE(e.call(SessionSave{copy.generic_string()}).ok);
    CHECK(readAll(copy).find("chainOutGainDb") == std::string::npos);
    seen.clear();
    REQUIRE(e.call(SessionLoad{copy.generic_string()}, &seen).ok);
    CHECK(std::none_of(seen.begin(), seen.end(),
                       [](const ServerMessage& m)
                       {
                           const auto* n = std::get_if<Notice>(&m);
                           return n != nullptr && n->code == kRetiredCode;
                       }));

    // Una sesión sin la clave: ningún aviso.
    const auto clean = e.dataDir.path / "limpia.wstage";
    REQUIRE(saveSessionFile(clean, routingSession(), false).ok);
    seen.clear();
    REQUIRE(e.call(SessionLoad{clean.generic_string()}, &seen).ok);
    CHECK(std::none_of(seen.begin(), seen.end(),
                       [](const ServerMessage& m)
                       {
                           const auto* n = std::get_if<Notice>(&m);
                           return n != nullptr && n->code == kRetiredCode;
                       }));
}
