// Tests de persistencia del mapa de control (WS-018): round-trip por SessionIo, avisos y purga de referencias.

#include "backlinedsp/session/SessionIo.h"
#include "engine/SessionEditor.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <cstdlib>
#include <fstream>

using namespace backlinedsp;
using json = nlohmann::json;

namespace
{
Binding makeBinding(std::uint32_t id, const char* source, ControlAction action, const char* label = "")
{
    Binding binding;
    binding.id = id;
    binding.source = *parseMidiSource(source);
    binding.action = action;
    binding.label = label;
    return binding;
}

SessionModel sessionWithControl()
{
    SessionModel session;
    session.id = "00000000-0000-4000-8000-000000000018";
    session.name = "Control";
    session.savedWith = {"BacklineDSP Test", "0.0.1", "windows"};

    ChannelModel channel;
    channel.id = ChannelId{1};
    channel.name = "Voz";
    channel.color = "#E0A030";
    channel.in = {1};
    channel.out = {1};
    session.channels.push_back(channel);
    session.nextId.ch = 2;

    PluginModel plugin;
    plugin.id = PluginId{2};
    plugin.label = "Comp";
    plugin.ref.format = PluginFormatId::Vst3;
    plugin.ref.uid = "0F1E2D3C4B5A69788796A5B4C3D2E1F0";
    plugin.ref.name = "Comp";
    plugin.params.push_back({ParamId{1001}, "Threshold", 0.5f, "0.500"});
    session.plugins.push_back(plugin);
    session.nextId.pl = 3;

    Snapshot snapshot;
    snapshot.id = SnapshotId{1};
    snapshot.name = "Cancion 1";
    session.snapshots.push_back(snapshot);
    session.nextId.sn = 2;

    ControlAction recall;
    recall.snapshot = SnapshotId{1};
    ControlAction step;
    step.kind = ControlActionKind::StepSnapshot;
    step.step = -1;
    ControlAction param;
    param.kind = ControlActionKind::SetParam;
    param.param = {PluginId{2}, ParamId{1001}};
    param.min = 0.25f;
    param.max = 0.75f;
    param.inverted = true;
    ControlAction bypass;
    bypass.kind = ControlActionKind::SetBypass;
    bypass.plugin = PluginId{2};
    ControlAction mute;
    mute.kind = ControlActionKind::SetMute;
    mute.channel = ChannelId{1};

    auto& control = session.control;
    control.midiDevice = "Mi Controlador";
    control.bindings = {makeBinding(1, "pc:1:5:b129", recall, "Cancion 1"), makeBinding(2, "note:10:36", step),
                        makeBinding(4, "cc:*:7", param, "Threshold"), makeBinding(5, "note:1:40", bypass),
                        makeBinding(6, "cc:2:21", mute)};
    control.osc = {true, 9100, "192.168.1.20", 9101};
    control.nextBindingId = 9; // hay huecos: los ids no se reutilizan
    return session;
}
} // namespace

TEST_CASE("control map survives a SessionIo round trip", "[control][session]")
{
    const auto original = sessionWithControl();
    const auto text = serializeSession(original);
    const auto parsed = parseSession(text);
    REQUIRE(parsed.session.has_value());
    for (const auto& issue : parsed.issues)
        INFO(issue.code << ": " << issue.message);
    CHECK(parsed.issues.empty());
    CHECK(parsed.session->control == original.control);
    CHECK(serializeSession(*parsed.session) == text);

    // Forma en disco: orden estable, texto de origen y sin ids implicitos.
    const auto doc = json::parse(text);
    REQUIRE(doc.contains("control"));
    const auto& control = doc.at("control");
    CHECK(control.at("midiDevice") == "Mi Controlador");
    CHECK(control.at("bindings").size() == 5);
    CHECK(control.at("bindings")[0].at("id") == "bd1");
    CHECK(control.at("bindings")[0].at("source") == "pc:1:5:b129");
    CHECK(control.at("bindings")[0].at("action").at("kind") == "recallSnapshot");
    CHECK(control.at("bindings")[2].at("action").at("inverted") == true);
    CHECK(control.at("osc").at("outHost") == "192.168.1.20");
    CHECK(control.at("nextBindingId") == 9);

    // Para validar contra docs/schema/backline-1.schema.json fuera de los tests (sanity de la tarea).
    if (const char* dir = std::getenv("WS_SCHEMA_DUMP_DIR"))
        std::ofstream(std::filesystem::path(dir) / "control-session.wstage", std::ios::binary) << text;
}

TEST_CASE("session without control does not write the key and loads defaults", "[control][session]")
{
    SessionModel session = sessionWithControl();
    session.control = {};
    const auto text = serializeSession(session);
    CHECK_FALSE(json::parse(text).contains("control"));
    const auto parsed = parseSession(text);
    REQUIRE(parsed.session.has_value());
    CHECK(isDefault(parsed.session->control));
}

TEST_CASE("invalid bindings are skipped with a warning and the rest load", "[control][session]")
{
    auto doc = json::parse(serializeSession(sessionWithControl()));
    doc["control"]["bindings"][1]["source"] = "zz:1:2";
    doc["control"]["bindings"][2]["action"]["kind"] = "launchMissiles";
    doc["control"]["bindings"][3]["id"] = "bd1"; // repetido
    doc["control"]["osc"]["inPort"] = 70000;
    const auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.session->control.bindings.size() == 2);
    CHECK(parsed.session->control.nextBindingId == 9);
    // WS-195 (c): el origen `zz:1:2` y la accion `launchMissiles` son DESCONOCIDOS (de una version posterior), no
    // invalidos: se conservan tal cual (session.foreignKept, Info) en vez de avisar. Antes: 4 Warning. Ahora: el id
    // repetido y el puerto OSC fuera de rango siguen siendo 2 Warning, y las dos desconocidas, 2 Info.
    int warnings = 0;
    int kept = 0;
    for (const auto& issue : parsed.issues)
    {
        if (issue.code == "session.invalidControl" && issue.severity == IssueSeverity::Warning)
            ++warnings;
        if (issue.code == "session.foreignKept" && issue.severity == IssueSeverity::Info)
            ++kept;
    }
    CHECK(warnings == 2);
    CHECK(kept == 2);
    CHECK(parsed.session->control.foreignBindings.size() == 2);
}

TEST_CASE("removing a plugin, channel or snapshot purges its bindings", "[control][session]")
{
    auto session = sessionWithControl();
    const EditionLimits limits = kReferenceLimits;
    SessionEditor editor(session, limits);

    REQUIRE(editor.apply(PluginRemove{PluginId{2}}).ok()); // param + bypass
    CHECK(session.control.bindings.size() == 3);
    REQUIRE(editor.apply(ChannelRemove{ChannelId{1}}).ok()); // mute
    CHECK(session.control.bindings.size() == 2);
    REQUIRE(editor.apply(SnapshotDelete{SnapshotId{1}}).ok()); // recall
    REQUIRE(session.control.bindings.size() == 1);
    CHECK(session.control.bindings[0].action.kind == ControlActionKind::StepSnapshot);
    CHECK(session.control.nextBindingId == 9);
}
