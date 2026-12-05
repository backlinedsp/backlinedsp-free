// Tests de WS-192: los snapshots (cues) conservan al guardar las claves que esta versión no entiende, también en sus
// objetos anidados, y un `scope` desconocido se conserva tal cual (ADR-0004 §2). Nombres de test en ASCII.

#include "backlinedsp/control/ControlRouter.h"
#include "backlinedsp/session/SessionIo.h"
#include "engine/SessionEditor.h"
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

json baseJson()
{
    return json::parse(readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline"));
}

json annexJson()
{
    return json::parse(
        readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / ".." / "session" / "fixtures" / "annex-e-routing.backline"));
}

/// Añade claves desconocidas al snapshot sn1 y a cada objeto anidado que tenga.
json withUnknownInSnapshot(json doc, bool withScope)
{
    auto& sn = doc["snapshots"][0];
    sn["cueNotes"] = {{"author", "pro"}, {"tags", json::array({1, 2})}};
    if (withScope)
        sn["scope"] = "rack:ch1";
    if (sn.contains("trigger"))
    {
        sn["trigger"]["osc"] = {{"address", "/cue/1"}};
        sn["trigger"]["midi"]["velocityMin"] = 10;
    }
    for (auto& [key, value] : sn["channels"].items())
        value["pan"] = 0.25;
    for (auto& [key, value] : sn["plugins"].items())
        value["morph"] = {{"curve", "exp"}};
    if (sn.contains("sends"))
        for (auto& [key, value] : sn["sends"].items())
            value["fadeMs"] = 250;
    return doc;
}

SessionModel load(const json& doc)
{
    const auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());
    return *parsed.session;
}

json roundTrip(const SessionModel& session)
{
    return json::parse(serializeSession(session));
}

bool hasIssue(const SessionParseResult& result, std::string_view code)
{
    return std::any_of(result.issues.begin(), result.issues.end(),
                       [&](const SessionIssue& i) { return i.code == code; });
}
} // namespace

TEST_CASE("ws192 snapshot keeps unknown keys at every level on load and save", "[ws192][session][snapshot]")
{
    const auto input = withUnknownInSnapshot(baseJson(), false);
    const auto saved = roundTrip(load(input));
    CHECK(saved["snapshots"][0] == input["snapshots"][0]);
    CHECK(saved == input);
}

TEST_CASE("ws192 snapshot keeps unknown keys in sends", "[ws192][session][snapshot]")
{
    const auto input = withUnknownInSnapshot(annexJson(), false);
    REQUIRE(input["snapshots"][0]["sends"]["nd7"].contains("fadeMs"));
    const auto saved = roundTrip(load(input));
    CHECK(saved["snapshots"][0] == input["snapshots"][0]);
}

TEST_CASE("ws192 trigger without midi but with unknown keys is kept", "[ws192][session][snapshot]")
{
    auto input = baseJson();
    input["snapshots"][0]["trigger"] = {{"osc", {{"address", "/cue/9"}}}};
    const auto session = load(input);
    CHECK_FALSE(session.snapshots[0].trigger.has_value());
    CHECK(roundTrip(session)["snapshots"][0]["trigger"] == input["snapshots"][0]["trigger"]);
}

TEST_CASE("ws192 unknown scope is kept, warns and behaves as all", "[ws192][session][snapshot]")
{
    const auto input = withUnknownInSnapshot(baseJson(), true);
    const auto parsed = parseSession(input.dump());
    REQUIRE(parsed.session.has_value());
    CHECK(hasIssue(parsed, "session.unknownScope"));
    CHECK(parsed.session->snapshots[0].scope == SnapshotScope::All);
    CHECK(parsed.session->snapshots[0].unknownScope == "rack:ch1");
    CHECK(roundTrip(*parsed.session)["snapshots"][0]["scope"] == "rack:ch1");

    // El estado publicado por el protocolo no gana campos (ni el alcance ni las claves desconocidas).
    StateInputs inputs{*parsed.session, EditionLimits{}, "", false, false, {}, {}};
    const auto published = buildStateDocument(inputs);
    const auto& sn = published.at("snapshots").at("sn1");
    // Ningún campo nuevo en ningún nivel: el mismo conjunto de claves que antes de WS-192.
    CHECK(sn.size() == 7); // channels, color, keyTrigger, name, plugins, sends, trigger
    for (const auto* key : {"scope", "cueNotes", "unknown", "unknownScope"})
        CHECK_FALSE(sn.contains(key));
    CHECK(sn.at("trigger").size() == 1);
    CHECK(sn.at("trigger").at("midi").size() == 3); // type, channel, program
    for (const auto& [id, channel] : sn.at("channels").items())
    {
        CHECK(channel.size() == 2); // gainDb, mute
        CHECK_FALSE(channel.contains("pan"));
    }
    for (const auto& [id, plugin] : sn.at("plugins").items())
    {
        CHECK(plugin.size() == 2); // bypass, params
        CHECK_FALSE(plugin.contains("morph"));
    }
    CHECK(published.dump().find("rack:ch1") == std::string::npos);
    CHECK(published.dump().find("cueNotes") == std::string::npos);
    CHECK(published.dump().find("velocityMin") == std::string::npos);
}

TEST_CASE("ws192 a known scope all is still written as all", "[ws192][session][snapshot]")
{
    const auto saved = roundTrip(load(baseJson()));
    CHECK(saved["snapshots"][0]["scope"] == "all");
}

TEST_CASE("ws192 recapturing a snapshot keeps its unknown keys", "[ws192][session][snapshot]")
{
    const auto input = withUnknownInSnapshot(annexJson(), true);
    auto session = load(input);
    EditionLimits limits;
    SessionEditor editor{session, limits};
    const auto outcome = editor.apply(SnapshotUpdate{session.snapshots[0].id});
    REQUIRE(outcome.ok());

    const auto saved = roundTrip(session)["snapshots"][0];
    const auto& expected = input["snapshots"][0];
    CHECK(saved["cueNotes"] == expected["cueNotes"]);
    CHECK(saved["scope"] == "rack:ch1");
    CHECK(saved["channels"]["ch2"]["pan"] == 0.25);
    CHECK(saved["sends"]["nd7"]["fadeMs"] == 250);
    CHECK(saved["sends"]["nd8"]["fadeMs"] == 250);
}

TEST_CASE("ws192 recapturing keeps unknown keys of plugins and trigger", "[ws192][session][snapshot]")
{
    const auto input = withUnknownInSnapshot(baseJson(), false);
    auto session = load(input);
    EditionLimits limits;
    SessionEditor editor{session, limits};
    REQUIRE(editor.apply(SnapshotUpdate{session.snapshots[0].id}).ok());

    const auto saved = roundTrip(session)["snapshots"][0];
    CHECK(saved["plugins"]["pl1"]["morph"] == json({{"curve", "exp"}}));
    CHECK(saved["plugins"]["pl2"]["morph"] == json({{"curve", "exp"}}));
    CHECK(saved["channels"]["ch3"]["pan"] == 0.25);
    CHECK(saved["trigger"] == input["snapshots"][0]["trigger"]);
}

TEST_CASE("ws192 copying a snapshot copies its unknown keys and deleting removes them", "[ws192][session][snapshot]")
{
    const auto input = withUnknownInSnapshot(baseJson(), true);
    auto session = load(input);

    // No hay orden de duplicar en el protocolo: duplicar es copiar el valor (lo hace quien lo necesite).
    Snapshot copy = session.snapshots[0];
    copy.id = SnapshotId{2};
    session.snapshots.push_back(copy);
    session.nextId.sn = 3;
    const auto saved = roundTrip(session);
    REQUIRE(saved["snapshots"].size() == 2);
    auto expected = input["snapshots"][0];
    expected["id"] = "sn2";
    CHECK(saved["snapshots"][1] == expected);

    EditionLimits limits;
    SessionEditor editor{session, limits};
    REQUIRE(editor.apply(SnapshotDelete{SnapshotId{2}}).ok());
    const auto after = roundTrip(session);
    REQUIRE(after["snapshots"].size() == 1);
    CHECK(after["snapshots"][0] == input["snapshots"][0]);
}

TEST_CASE("ws192 new snapshots and sessions without unknown keys are written without extras",
          "[ws192][session][snapshot]")
{
    auto session = load(baseJson());
    CHECK(session.snapshots[0].unknown.empty());
    CHECK_FALSE(session.snapshots[0].unknownScope.has_value());
    CHECK(session.snapshots[0].triggerForeignMidi.empty());
    CHECK(session.snapshots[0].triggerUnknown.empty());
    CHECK(session.snapshots[0].triggerMidiUnknown.empty());
    for (const auto& channel : session.snapshots[0].channels)
        CHECK(channel.unknown.empty());
    for (const auto& plugin : session.snapshots[0].plugins)
        CHECK(plugin.unknown.empty());

    EditionLimits limits;
    SessionEditor editor{session, limits};
    REQUIRE(editor.apply(SnapshotSave{"Nuevo"}).ok());
    const auto saved = roundTrip(session);
    const auto& fresh = saved["snapshots"][1];
    CHECK(fresh["scope"] == "all");
    CHECK(fresh.size() == 5); // id, name, scope, channels, plugins
}

TEST_CASE("ws192 golden sessions written by the previous binary are rewritten byte for byte",
          "[ws192][session][snapshot]")
{
    // Los golden son la salida de `session.save` del motor ANTERIOR a WS-192 (commit 754695f, ver
    // WS-192) para el fixture del ADR-0004 y el del anexo E: sin claves desconocidas, el
    // código nuevo escribe exactamente los mismos bytes.
    for (const char* name : {"ws192-golden-session-v1-example.backline", "ws192-golden-annex-e-routing.backline"})
    {
        INFO(name);
        const auto golden = readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / name);
        REQUIRE_FALSE(golden.empty());
        const auto parsed = parseSession(golden);
        REQUIRE(parsed.session.has_value());
        CHECK(serializeSession(*parsed.session) == golden);
    }
}

TEST_CASE("ws192 an empty scope is kept as an unknown scope", "[ws192][session][snapshot]")
{
    auto input = baseJson();
    input["snapshots"][0]["scope"] = "";
    const auto parsed = parseSession(input.dump());
    REQUIRE(parsed.session.has_value());
    CHECK(hasIssue(parsed, "session.unknownScope"));
    REQUIRE(parsed.session->snapshots[0].unknownScope.has_value());
    CHECK(roundTrip(*parsed.session)["snapshots"][0]["scope"] == "");
}

TEST_CASE("ws192 a non program change midi trigger is not interpreted but kept as it was", "[ws192][session][snapshot]")
{
    auto input = baseJson();
    input["snapshots"][0]["trigger"]["midi"] = {
        {"type", "controlChange"}, {"channel", 3}, {"controller", 7}, {"value", 100}, {"curve", "log"}};
    const auto parsed = parseSession(input.dump());
    REQUIRE(parsed.session.has_value());
    CHECK(hasIssue(parsed, "session.unknownTrigger"));
    const auto& snapshot = parsed.session->snapshots[0];
    CHECK_FALSE(snapshot.trigger.has_value()); // no dispara con un Program Change que nadie configuro
    CHECK(roundTrip(*parsed.session)["snapshots"][0]["trigger"] == input["snapshots"][0]["trigger"]);

    // Y no hay binding implicito para ese cue: el router no tiene nada que disparar.
    CHECK(effectiveBindings(parsed.session->control, parsed.session->snapshots).empty());

    // Tampoco se publica un disparo en el estado.
    StateInputs inputs{*parsed.session, EditionLimits{}, "", false, false, {}, {}};
    const auto published = buildStateDocument(inputs);
    CHECK(published.at("snapshots").at("sn1").at("trigger").is_null());
}

TEST_CASE("ws192 a midi trigger without type is a program change as before", "[ws192][session][snapshot]")
{
    auto input = baseJson();
    input["snapshots"][0]["trigger"]["midi"].erase("type");
    const auto parsed = parseSession(input.dump());
    REQUIRE(parsed.session.has_value());
    CHECK_FALSE(hasIssue(parsed, "session.unknownTrigger"));
    REQUIRE(parsed.session->snapshots[0].trigger.has_value());
    CHECK(parsed.session->snapshots[0].trigger->channel == 1);
}

TEST_CASE("ws192 assigning or removing a trigger replaces the kept foreign one", "[ws192][session][snapshot]")
{
    auto input = baseJson();
    input["snapshots"][0]["trigger"]["midi"] = {{"type", "note"}, {"channel", 2}, {"note", 60}};
    input["snapshots"][0]["trigger"]["osc"] = {{"address", "/cue/1"}};
    auto session = load(input);
    EditionLimits limits;
    SessionEditor editor{session, limits};

    SnapshotSetTrigger set;
    set.snapshotId = session.snapshots[0].id;
    set.midi = MidiProgramChange{5, 9};
    REQUIRE(editor.apply(set).ok());
    const auto saved = roundTrip(session)["snapshots"][0]["trigger"];
    CHECK(saved["midi"] == json({{"type", "programChange"}, {"channel", 5}, {"program", 9}}));
    CHECK(saved["osc"] == json({{"address", "/cue/1"}})); // lo desconocido del `trigger` no es el disparo MIDI

    auto again = load(input);
    SessionEditor second{again, limits};
    set.midi.reset();
    REQUIRE(second.apply(set).ok());
    const auto removed = roundTrip(again)["snapshots"][0]["trigger"];
    CHECK_FALSE(removed.contains("midi"));
}
