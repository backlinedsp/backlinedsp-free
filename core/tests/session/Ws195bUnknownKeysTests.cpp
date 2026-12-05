// Tests de WS-195 (parte b): claves desconocidas de `audio`, `audio.deviceHint`, `nextId` y `plugins[].ref`, y textos
// desconocidos de `channels[].kind` y `channels[].outBus` (ADR-0004, enmienda propuesta). Fixture escrita a mano:
// cargar -> guardar devuelve los mismos bytes. Nombres de TEST_CASE en ASCII.

#include "backlinedsp/audio/AudioDevice.h"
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
    return readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-b-future.backline");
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

const SessionIssue* find(const SessionParseResult& result, std::string_view code)
{
    for (const auto& issue : result.issues)
        if (issue.code == code)
            return &issue;
    return nullptr;
}

json futureDoc()
{
    return json::parse(futureText());
}
} // namespace

TEST_CASE("ws195b future session is rewritten byte for byte and as the same tree", "[ws195][ws195b][session]")
{
    const auto text = futureText();
    REQUIRE_FALSE(text.empty());
    const auto parsed = parseSession(text);
    REQUIRE(parsed.session.has_value());
    const auto saved = serializeSession(*parsed.session);
    CHECK(saved == text);
    CHECK(json::parse(saved) == json::parse(text));
    // Y una segunda vuelta no cambia nada.
    CHECK(serializeSession(load(saved)) == text);
}

TEST_CASE("ws195b future values keep the live model as before and raise the expected issues",
          "[ws195][ws195b][session]")
{
    const auto parsed = parseSession(futureText());
    REQUIRE(parsed.session.has_value());
    const auto& s = *parsed.session;
    // ch1: el outBus "vc2" no es un canal: sin salida a bus. ch2: kind "vca" actua como canal de entrada sin `in`.
    CHECK_FALSE(s.channels[0].outBus.isValid());
    CHECK(s.channels[1].kind == ChannelKind::Input);
    CHECK(s.channels[1].in.empty());
    CHECK(s.channels[2].kind == ChannelKind::Bus);
    CHECK(s.channels[2].busRole == BusRole::Fx);
    // Las claves desconocidas estan en su sitio y nada mas.
    CHECK(json::parse(s.audio.unknown) ==
          json::parse(R"({"monitorMix":{"enabled":true,"levelDb":-6.0},"clock":"word"})"));
    CHECK(json::parse(s.audio.deviceHintUnknown) == json::parse(R"({"channelMap":[1,2],"exclusive":true})"));
    CHECK(json::parse(s.nextIdUnknown) == json::parse(R"({"vc":3})"));
    CHECK(json::parse(s.plugins[0].refUnknown) ==
          json::parse(R"({"signature":"sha:ab12","formatVersion":{"major":2}})"));
    CHECK(json::parse(s.channels[1].unknown) == json::parse(R"({"kind":"vca"})"));
    CHECK(json::parse(s.channels[0].unknown) == json::parse(R"({"outBus":"vc2"})"));
    CHECK(json::parse(s.channels[2].unknown) == json::parse(R"({"busRole":"monitor"})"));
    // Avisos: kind (Warning, "y se conserva"), outBus (Info foreignKept), busRole (Warning, de WS-164).
    REQUIRE(count(parsed, "session.unknownChannelKind") == 1);
    const auto* kind = find(parsed, "session.unknownChannelKind");
    CHECK(kind->severity == IssueSeverity::Warning);
    CHECK(kind->message.find("y se conserva") != std::string::npos);
    REQUIRE(count(parsed, "session.foreignKept") == 1);
    const auto* kept = find(parsed, "session.foreignKept");
    CHECK(kept->severity == IssueSeverity::Info);
    CHECK(kept->pointer == "/channels/0/outBus");
    CHECK(count(parsed, "session.unknownBusRole") == 1);
    CHECK(count(parsed, "session.invalidRouting") == 0);
    // WS-195 (f): el aviso único `session.foreignDataKept` se suma a los tres de siempre: antes 3, ahora 4.
    CHECK(count(parsed, "session.foreignDataKept") == 1);
    CHECK(parsed.issues.size() == 4);
}

TEST_CASE("ws195b the published state does not carry the unknown values", "[ws195][ws195b][session]")
{
    const auto session = load(futureText());
    StateInputs inputs{session, EditionLimits{}, "", false, false, {}, {}};
    const auto dump = buildStateDocument(inputs).dump();
    for (const char* text : {"vc2", "vca", "monitor", "monitorMix", "channelMap", "exclusive", "word", "signature",
                             "formatVersion", "sha:ab12", "\"vc\""})
    {
        INFO(text);
        CHECK(dump.find(text) == std::string::npos);
    }
}

TEST_CASE("ws195b unknown values do not change what reaches the graph", "[ws195][ws195b][session]")
{
    // Cada canal se describe igual que el mismo canal sin nada desconocido.
    const auto with = load(futureText());
    auto doc = futureDoc();
    doc["channels"][0].erase("outBus");
    doc["channels"][1].erase("kind");
    doc["channels"][2].erase("busRole");
    doc["audio"].erase("monitorMix");
    const auto clean = load(doc.dump());
    REQUIRE(with.channels.size() == clean.channels.size());
    for (std::size_t i = 0; i < with.channels.size(); ++i)
    {
        INFO(i);
        CHECK(toStripDescription(with.channels[i], with) == toStripDescription(clean.channels[i], clean));
    }
}

TEST_CASE("ws195b a session without unknown values is written as before", "[ws195][ws195b][session]")
{
    const auto golden = readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-golden-known.backline");
    const auto session = load(golden);
    CHECK(session.audio.unknown.empty());
    CHECK(session.audio.deviceHintUnknown.empty());
    CHECK(session.nextIdUnknown.empty());
    for (const auto& plugin : session.plugins)
        CHECK(plugin.refUnknown.empty());
    for (const auto& channel : session.channels)
        CHECK(channel.unknown.empty());
    CHECK(serializeSession(session) == golden);
}

TEST_CASE("ws195b invalid values stay invalid as before", "[ws195][ws195b][session]")
{
    auto doc = futureDoc();
    doc["channels"].push_back({{"id", "ch4"},
                               {"name", "Bus malo"},
                               {"color", "#FFFFFF"},
                               {"kind", "bus"},
                               {"busWidth", 6},
                               {"out", json::array({1, 2})},
                               {"gainDb", 0.0},
                               {"mute", false},
                               {"chain", json::array()}});
    doc["channels"].push_back({{"id", "ch5"},
                               {"name", "Otro"},
                               {"color", "#FFFFFF"},
                               {"in", json::array({3})},
                               {"out", json::array({1, 2})},
                               {"outBus", 42}, // no es texto
                               {"gainDb", 0.0},
                               {"mute", false},
                               {"chain", json::array()}});
    doc["channels"][0]["outBus"] = "ch99"; // chN legible pero inexistente
    doc["nextId"]["ch"] = 6;
    const auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());
    const auto& s = *parsed.session;
    CHECK(count(parsed, "session.danglingReference") == 1);
    CHECK_FALSE(s.channels[0].outBus.isValid());
    CHECK(count(parsed, "session.invalidRouting") == 1); // outBus: 42
    CHECK(count(parsed, "session.invalidBusWidth") == 1);
    CHECK(s.channels[3].busWidth == 2);
    CHECK(count(parsed, "session.foreignKept") == 0);
    // 42 no se conserva (era invalido, no desconocido) y "ch99" se vacia.
    const auto saved = json::parse(serializeSession(s));
    CHECK_FALSE(saved["channels"][0].contains("outBus"));
    CHECK_FALSE(saved["channels"][4].contains("outBus"));
}

TEST_CASE("ws195b channel.set busRole and outBus drop their unknown text", "[ws195][ws195b][session][edit]")
{
    EditionLimits limits;
    // busRole, tambien "fx" (H5): antes el valor viejo reaparecia al guardar.
    for (const auto role : {BusRole::Fx, BusRole::Group})
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        ChannelSet command;
        command.channelId = session.channels[2].id;
        command.busRole = role;
        REQUIRE(editor.apply(command).ok());
        const auto saved = json::parse(serializeSession(session));
        CHECK(saved["channels"][2].contains("busRole") == (role == BusRole::Group));
        if (role == BusRole::Group)
            CHECK(saved["channels"][2]["busRole"] == "group");
        CHECK(session.channels[2].unknown.empty());
    }
    // outBus: un bus valido (o quitarlo con ChannelId{}) borra el texto "vc2".
    for (const auto target : {ChannelId{3}, ChannelId{}})
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        ChannelSet command;
        command.channelId = session.channels[0].id;
        command.outBus = target;
        REQUIRE(editor.apply(command).ok());
        const auto saved = json::parse(serializeSession(session));
        CHECK(session.channels[0].unknown.empty());
        CHECK(saved["channels"][0].contains("outBus") == target.isValid());
        if (target.isValid())
            CHECK(saved["channels"][0]["outBus"] == "ch3");
    }
    // Una orden que no toca esas claves las conserva.
    auto session = load(futureText());
    SessionEditor editor{session, limits};
    ChannelSet rename;
    rename.channelId = session.channels[0].id;
    rename.name = "Voz 2";
    REQUIRE(editor.apply(rename).ok());
    CHECK(json::parse(serializeSession(session))["channels"][0]["outBus"] == "vc2");
}

TEST_CASE("ws195b plugin.replace clears the unknown ref keys and keeps the plugin keys",
          "[ws195][ws195b][session][edit]")
{
    EditionLimits limits;
    auto doc = futureDoc();
    doc["plugins"][0]["costume"] = "x"; // clave desconocida del PLUGIN (no del ref): se queda
    auto session = load(doc.dump());
    REQUIRE_FALSE(session.plugins[0].refUnknown.empty());
    SessionEditor editor{session, limits};
    PluginReplace replace;
    replace.nodeId = session.plugins[0].id;
    replace.ref = session.plugins[0].ref;
    replace.ref.uid = "eq2";
    REQUIRE(editor.apply(replace).ok());
    CHECK(session.plugins[0].refUnknown.empty());
    const auto saved = json::parse(serializeSession(session));
    CHECK(saved["plugins"][0]["ref"]["uid"] == "eq2");
    CHECK_FALSE(saved["plugins"][0]["ref"].contains("signature"));
    CHECK(saved["plugins"][0]["costume"] == "x");
}

TEST_CASE("ws195b audio setup keeps unknown keys for the same device and drops them for another",
          "[ws195][ws195b][session][edit]")
{
    const auto base = load(futureText()).audio;
    REQUIRE_FALSE(base.unknown.empty());
    REQUIRE_FALSE(base.deviceHintUnknown.empty());
    AudioDeviceSetup same;
    same.backend = base.deviceType;
    same.inputDevice = base.inputDevice;
    same.outputDevice = base.outputDevice;
    same.sampleRate = 44100.0;
    same.bufferSize = 256;

    auto audio = base;
    applyAudioDeviceSetup(audio, same); // sólo frecuencia y bloque
    CHECK(audio.sampleRate == 44100.0);
    CHECK(audio.bufferSize == 256);
    CHECK(audio.unknown == base.unknown);
    CHECK(audio.deviceHintUnknown == base.deviceHintUnknown);

    for (int which = 0; which < 3; ++which)
    {
        auto other = same;
        if (which == 0)
            other.backend = "ASIO";
        else if (which == 1)
            other.inputDevice = "Otra entrada";
        else
            other.outputDevice = "Otra salida";
        audio = base;
        applyAudioDeviceSetup(audio, other);
        INFO(which);
        CHECK(audio.unknown.empty());
        CHECK(audio.deviceHintUnknown.empty());
    }
}

TEST_CASE("ws195b an unknown kind keeps an explicit empty in and its busWidth", "[ws195][ws195b][session]")
{
    // Antes (parte b) era una perdida conocida: sin un campo nuevo no se distinguia «sin in» de «in vacio» en un canal
    // de kind desconocido, y busWidth sólo se escribia en un bus. WS-195 (e): los dos se conservan como claves
    // desconocidas del canal.
    auto doc = futureDoc();
    doc["channels"][1]["in"] = json::array();
    doc["channels"][1]["busWidth"] = 1;
    const auto saved = json::parse(serializeSession(load(doc.dump())));
    REQUIRE(saved["channels"][1].contains("in"));
    CHECK(saved["channels"][1]["in"] == json::array());
    CHECK(saved["channels"][1]["busWidth"] == 1);
    CHECK(saved["channels"][1]["kind"] == "vca");
    // Sin `in` ni busWidth en el archivo, tampoco se inventan (la fixture de b sigue byte a byte en su test).
    const auto plain = json::parse(serializeSession(load(futureText())));
    CHECK_FALSE(plain["channels"][1].contains("in"));
    CHECK_FALSE(plain["channels"][1].contains("busWidth"));
}

TEST_CASE("ws195b audio setup of a session without input and output compares the effective device",
          "[ws195][ws195b][session][edit]")
{
    // Sesion anterior a WS-056: `deviceHint` sin input/output. Abrir el MISMO dispositivo (la interfaz manda ahora
    // input y output) no es un cambio; otro dispositivo u otro backend, si.
    auto doc = futureDoc();
    doc["audio"]["deviceHint"].erase("input");
    doc["audio"]["deviceHint"].erase("output");
    const auto base = load(doc.dump()).audio;
    REQUIRE(base.inputDevice.empty());
    REQUIRE(base.outputDevice.empty());
    REQUIRE_FALSE(base.unknown.empty());

    AudioDeviceSetup same;
    same.backend = base.deviceType;
    same.inputDevice = base.deviceName;
    same.outputDevice = base.deviceName;
    same.sampleRate = 44100.0;
    auto audio = base;
    applyAudioDeviceSetup(audio, same);
    CHECK(audio.unknown == base.unknown);
    CHECK(audio.deviceHintUnknown == base.deviceHintUnknown);

    auto otherName = same;
    otherName.outputDevice = "Otra";
    audio = base;
    applyAudioDeviceSetup(audio, otherName);
    CHECK(audio.unknown.empty());
    CHECK(audio.deviceHintUnknown.empty());

    auto otherBackend = same;
    otherBackend.backend = "ASIO";
    audio = base;
    applyAudioDeviceSetup(audio, otherBackend);
    CHECK(audio.unknown.empty());

    // Sin `type` en la sesion tampoco cuenta como cambio de backend.
    auto noType = base;
    noType.deviceType.clear();
    applyAudioDeviceSetup(noType, same);
    CHECK(noType.unknown == base.unknown);
}
