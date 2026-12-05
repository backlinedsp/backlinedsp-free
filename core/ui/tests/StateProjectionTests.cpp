// WS-039 (a): proyeccion del documento de estado del protocolo a RackState/ChainState, sin red ni motor. ASCII en los
// nombres de los casos (ctest/Windows).

#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using json = nlohmann::json;

namespace
{
/// Documento con la forma de docs/protocol.md: 2 canales de entrada, un bus, 2 plugins, un snapshot y limites de Free.
json sampleDocument()
{
    return json::parse(R"({
      "engine": {"audio": {"state": "running", "backend": "ASIO", "deviceName": "Volt", "sampleRate": 48000,
                           "bufferSize": 64, "effectiveBufferSize": 64, "measuredPeriodMs": 1.3,
                           "inputLatencySamples": 96, "outputLatencySamples": 96, "cpuLoad": 0.25,
                           "driverXruns": 1, "overruns": 0, "callbackGaps": 3},
                 "showLocked": true},
      "limits": {"channels": {"used": 3, "max": 4}, "pluginInstances": {"used": 2, "max": 5},
                 "remoteClients": {"used": 0, "max": null}},
      "session": {"id": "abc", "name": "Bar La Ruta", "path": null, "dirty": false, "readOnly": false},
      "channelOrder": ["ch1", "ch2", "ch3"],
      "channels": {
        "ch1": {"name": "Voz", "color": "#E0A030", "kind": "input", "busWidth": null, "in": [1], "out": [1],
                "gainDb": -3.5, "mute": false, "active": true, "chain": ["pl1", "pl2"], "latencySamples": 96,
                "sends": [{"id": "nd1", "to": "ch3", "pre": true, "gainDb": -6.0, "mute": false},
                          {"id": "nd2", "to": "pl2:sidechain", "pre": false, "gainDb": 0.0, "mute": true}],
                "nodes": [], "routing": [], "shape": "linear"},
        "ch2": {"name": "Bajo", "color": "", "kind": "input", "busWidth": null, "in": [2], "out": [2],
                "gainDb": 0.0, "mute": true, "active": true, "chain": [], "latencySamples": 0,
                "sends": [], "nodes": [{"id": "nd3", "kind": "sum"}],
                "routing": [{"from": "in", "to": "nd3"}, {"from": "nd3", "to": "pre"}], "shape": "hostNodes"},
        "ch3": {"name": "Bus FX", "color": "#A060E0", "kind": "bus", "busWidth": 2, "in": [], "out": [5, 6],
                "gainDb": 0.0, "mute": false, "active": true, "chain": [], "latencySamples": 0,
                "sends": [], "nodes": [], "routing": [], "shape": "linear"}
      },
      "plugins": {
        "pl1": {"label": "EQ voz", "bypass": true, "active": true, "missing": false, "hasEditor": false,
                "latencySamples": 48, "ref": {"format": "CLAP", "uid": "u1", "name": "EQ", "vendor": "V", "version": "1"},
                "paramOrder": ["1001"], "params": {"1001": {"name": "Gain", "value": 0.5, "text": "0 dB"}}},
        "pl2": {"label": "Comp", "bypass": false, "active": true, "missing": true, "hasEditor": false,
                "latencySamples": 0, "ref": {"format": "VST3", "uid": "u2", "name": "Comp", "vendor": "V", "version": "1"},
                "paramOrder": [], "params": {}}
      },
      "snapshotOrder": ["sn2", "sn1"],
      "snapshots": {
        "sn1": {"name": "Uno", "trigger": null, "color": "#E5534B", "keyTrigger": ""},
        "sn2": {"name": "Dos", "trigger": {"midi": {"type": "programChange", "channel": 2, "program": 7}},
                "color": "", "keyTrigger": "F2"}
      },
      "activeSnapshot": "sn1",
      "editors": {}, "scanner": {"running": false}, "clients": [], "control": {}
    })");
}

StateFull fullOf(const json& doc, std::uint64_t revision = 10)
{
    return StateFull{revision, doc.dump()};
}

Delta deltaOf(std::uint64_t revision, std::vector<DeltaOp> ops)
{
    Delta d;
    d.revision = revision;
    d.ops = std::move(ops);
    return d;
}

ProjectedState project(const json& doc)
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(fullOf(doc)));
    return mirror.project(kReferenceLimits);
}
} // namespace

TEST_CASE("ws039 projection: channels, plugins and snapshots come from the document in order", "[ws039][projection]")
{
    const auto p = project(sampleDocument());
    REQUIRE(p.valid);
    CHECK(p.revision == 10);
    CHECK(p.session.name == "Bar La Ruta");
    REQUIRE(p.session.channels.size() == 3);
    const auto& ch1 = p.session.channels[0];
    CHECK(ch1.id == ChannelId{1});
    CHECK(ch1.gainDb == Catch::Approx(-3.5f));
    CHECK(ch1.chain == std::vector<PluginId>{PluginId{1}, PluginId{2}});
    REQUIRE(ch1.sends.size() == 2);
    CHECK(ch1.sends[0].toBus == ChannelId{3});
    CHECK(ch1.sends[0].pre);
    CHECK(ch1.sends[1].toSidechain == PluginId{2});
    CHECK(ch1.sends[1].mute);
    const auto& ch2 = p.session.channels[1];
    CHECK(ch2.mute);
    CHECK(ch2.nodes.size() == 1);
    CHECK(ch2.routing.size() == 2);
    CHECK(p.session.channels[2].kind == ChannelKind::Bus);
    CHECK(p.session.channels[2].busWidth == 2);

    REQUIRE(p.session.plugins.size() == 2);
    CHECK(p.session.plugins[0].label == "EQ voz");
    CHECK(p.session.plugins[0].bypass);
    CHECK(p.session.plugins[0].ref.format == PluginFormatId::Clap);
    CHECK(p.session.plugins[1].missing);

    REQUIRE(p.session.snapshots.size() == 2);
    CHECK(p.session.snapshots[0].id == SnapshotId{2}); // snapshotOrder manda, no el orden de las claves
    REQUIRE(p.session.snapshots[0].trigger.has_value());
    CHECK(p.session.snapshots[0].trigger->channel == 2);
    CHECK(p.session.snapshots[0].trigger->program == 7);
    CHECK(p.session.snapshots[0].keyTrigger == "F2");
    REQUIRE(p.session.activeSnapshot.has_value());
    CHECK(*p.session.activeSnapshot == SnapshotId{1});
}

TEST_CASE("ws039 projection: limits, usage, show lock and audio come from the engine", "[ws039][projection]")
{
    const auto p = project(sampleDocument());
    CHECK(p.limits.channels == 4);
    CHECK(p.limits.pluginInstances == 5);
    CHECK(isUnlimited(p.limits.remoteClients)); // max null = ilimitado
    CHECK(p.hasUsage);
    CHECK(p.usage.channels.used == 3);
    CHECK(p.showLocked);
    CHECK(p.audio.state == EngineState::Running);
    CHECK(p.audio.backend == "ASIO");
    CHECK(p.audio.cpuLoad == Catch::Approx(0.25f));
    CHECK(p.pluginLatencySamples.at(1) == 48);
    CHECK(p.channelLatencySamples.at(1) == 96);
}

TEST_CASE("ws039 projection: RackState uses real values and the reused mock logic", "[ws039][projection]")
{
    AudioDeviceInfo device;
    device.backend = "ASIO";
    device.name = "Volt";
    device.inputNames = {"In 1", "In 2"};
    device.outputNames = {"Out 1"};
    device.sampleRates = {44100.0, 48000.0};
    device.bufferSizes = {32, 64};
    const auto p = project(sampleDocument());
    const auto rack = projectRackState(p, {device});

    CHECK(rack.showName == "Bar La Ruta");
    CHECK(rack.showMode);
    CHECK(rack.connection == ConnectionStatus::Connected);
    CHECK(rack.sampleRate == 48000.0);
    CHECK(rack.bufferSize == 64);
    CHECK(rack.limits.channels == 4);
    CHECK(rack.usage.channels.used == 3); // el del motor, no el recalculado
    REQUIRE(rack.channels.size() == 3);
    CHECK(rack.channels[0].slots.size() == 2);
    CHECK(rack.channels[0].slots[0].format == "CLAP");
    CHECK(rack.channels[0].slots[0].bypass);
    CHECK(rack.channels[0].slots[0].latencyMs == Catch::Approx(1.0f)); // 48 muestras a 48 kHz, no el estimado
    CHECK(rack.channels[0].slots[1].missing);
    CHECK(rack.channels[0].sends.size() == 2);
    CHECK(rack.channels[1].shape == ChannelShape::HostNodes);
    CHECK(rack.channels[2].bus);
    CHECK(rack.latencyMs == Catch::Approx(2.0f)); // 96 muestras del canal 1
    CHECK(rack.activeSnapshotIndex == 1);         // sn1 es el segundo de la lista
    CHECK(rack.snapshots[1].colourArgb == 0xFFE5534Bu);
    CHECK(rack.snapshots[0].colourArgb == 0u); // sin color

    CHECK(rack.io.engine == EngineState::Running);
    CHECK(rack.io.deviceName == "Volt");
    CHECK(rack.io.inputNames.size() == 2);
    CHECK(rack.io.sampleRates.size() == 2);
    CHECK(rack.io.reportedLatencyMs == Catch::Approx(4.0f));
    CHECK(rack.io.xruns == 3); // el mayor entre el contador del driver y los huecos de callback
}

TEST_CASE("ws039 projection: chain state keeps reported latencies, not the estimated ones", "[ws039][projection]")
{
    const auto p = project(sampleDocument());
    const auto chain = projectChainState(p, ChannelId{1});
    REQUIRE(chain.valid);
    bool sawPl1 = false;
    for (const auto& node : chain.nodes)
    {
        CHECK(node.pathLatencyMs == 0.0f);
        if (node.kind == ChainNodeKind::Plugin && node.plugin == PluginId{1})
        {
            sawPl1 = true;
            CHECK(node.latencySamples == 48);
            CHECK(node.latencyMs == Catch::Approx(1.0f));
        }
    }
    CHECK(sawPl1);
    for (const auto& edge : chain.edges)
        CHECK(edge.pdcDelayMs == 0.0f);
    CHECK(chain.totalLatencyMs == Catch::Approx(2.0f));

    const auto graph = projectChainState(p, ChannelId{2});
    CHECK(graph.freeForm);
    CHECK(graph.shape == ChannelShape::HostNodes);
    CHECK_FALSE(projectChainState(p, ChannelId{77}).valid);
}

TEST_CASE("ws039 projection: missing or odd keys fall back to defaults instead of failing", "[ws039][projection]")
{
    const auto p = project(json::parse(R"({"channels": {"ch1": {"name": "Solo"}}, "limits": "raro"})"));
    REQUIRE(p.valid);
    REQUIRE(p.session.channels.size() == 1); // sin channelOrder se usan las claves
    CHECK(p.session.channels[0].name == "Solo");
    CHECK(p.session.channels[0].busWidth == 2);
    CHECK_FALSE(p.hasUsage);
    CHECK(p.limits == kReferenceLimits);
}

TEST_CASE("ws039 mirror: deltas patch the document and say whether the Rack must repaint", "[ws039][mirror]")
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(fullOf(sampleDocument())));

    auto outcome = mirror.applyDelta(deltaOf(11, {{DeltaOpKind::Replace, "/channels/ch2/mute", "false"}}));
    CHECK(outcome.kind == DeltaApplied::Kind::Applied);
    CHECK(outcome.relevant);
    CHECK_FALSE(mirror.project(kReferenceLimits).session.channels[1].mute);
    CHECK(mirror.revision() == 11);

    outcome = mirror.applyDelta(deltaOf(12, {{DeltaOpKind::Replace, "/plugins/pl1/params/1001/value", "0.9"}}));
    CHECK(outcome.kind == DeltaApplied::Kind::Applied);
    CHECK_FALSE(outcome.relevant); // un parametro no cambia el Rack

    outcome = mirror.applyDelta(deltaOf(13, {{DeltaOpKind::Add, "/channels/ch1/chain/0", "\"pl2\""},
                                             {DeltaOpKind::Replace, "/limits/pluginInstances/used", "3"}}));
    CHECK(outcome.kind == DeltaApplied::Kind::Applied);
    CHECK(outcome.relevant);
    const auto p = mirror.project(kReferenceLimits);
    CHECK(p.session.channels[0].chain.front() == PluginId{2});
    CHECK(p.usage.pluginInstances.used == 3);

    outcome = mirror.applyDelta(deltaOf(14, {{DeltaOpKind::Remove, "/channels/ch2", {}}}));
    CHECK(outcome.kind == DeltaApplied::Kind::Applied);
    CHECK(mirror.project(kReferenceLimits).session.channels.size() == 2);
}

TEST_CASE("ws039 mirror: stale, skipped and impossible deltas ask for a new state", "[ws039][mirror]")
{
    StateMirror mirror;
    CHECK(mirror.applyDelta(deltaOf(1, {})).kind == DeltaApplied::Kind::Gap); // sin estado previo

    REQUIRE(mirror.applyFull(fullOf(sampleDocument(), 20)));
    CHECK(mirror.applyDelta(deltaOf(20, {})).kind == DeltaApplied::Kind::Stale);
    CHECK(mirror.applyDelta(deltaOf(5, {})).kind == DeltaApplied::Kind::Stale);
    CHECK(mirror.applyDelta(deltaOf(22, {})).kind == DeltaApplied::Kind::Gap);
    CHECK(mirror.revision() == 20); // ni la vieja ni el salto cambian nada

    const auto bad = mirror.applyDelta(deltaOf(21, {{DeltaOpKind::Replace, "/channels/ch9/mute", "true"}}));
    CHECK(bad.kind == DeltaApplied::Kind::Invalid);
    CHECK_FALSE(mirror.hasState()); // a medias: se descarta hasta el siguiente state.full
    CHECK_FALSE(mirror.applyFull(StateFull{30, "no es json"}));
    CHECK(mirror.applyFull(fullOf(sampleDocument(), 30)));
    CHECK(mirror.hasState());
}

TEST_CASE("ws039 errors: protocol codes map to UI results", "[ws039][errors]")
{
    CHECK(commandResultFor(ErrorCode::ShowLocked) == CommandResult::Locked);
    CHECK(commandResultFor(ErrorCode::LimitChannels) == CommandResult::LimitReached);
    CHECK(commandResultFor(ErrorCode::LimitPluginInstances) == CommandResult::LimitReached);
    CHECK(commandResultFor(ErrorCode::NotFoundChannel) == CommandResult::NotFound);
    CHECK(commandResultFor(ErrorCode::NotFoundSnapshot) == CommandResult::NotFound);
    CHECK(commandResultFor(ErrorCode::NotFoundEndpoint) == CommandResult::NotFound);
    CHECK(commandResultFor(ErrorCode::NotFoundConnection) == CommandResult::NotFound);
    CHECK(commandResultFor(ErrorCode::RoutingCycle) == CommandResult::Invalid);
    CHECK(commandResultFor(ErrorCode::RoutingNoSidechain) == CommandResult::Invalid);
    CHECK(commandResultFor(ErrorCode::RoutingNotLinear) == CommandResult::Invalid);
    CHECK(commandResultFor(ErrorCode::AudioDeviceFailed) == CommandResult::Invalid);
    CHECK(commandResultFor(ErrorCode::Internal) == CommandResult::Invalid);
}

TEST_CASE("ws039 devices: audio.listDevices answer is parsed and garbage gives an empty list", "[ws039][devices]")
{
    const auto devices = parseAudioDevices(
        R"({"backends": [{"name": "ASIO", "devices": [{"name": "Volt", "inputNames": ["In 1"], "outputNames": ["Out 1", "Out 2"],
            "sampleRates": [44100, 48000], "bufferSizes": [64, 128], "defaultSampleRate": 48000, "defaultBufferSize": 64}]},
            {"name": "WASAPI", "devices": [{"name": "Altavoces"}]}]})");
    REQUIRE(devices.size() == 2);
    CHECK(devices[0].backend == "ASIO");
    CHECK(devices[0].outputNames.size() == 2);
    CHECK(devices[0].bufferSizes == std::vector<int>{64, 128});
    CHECK(devices[0].defaultBufferSize == 64);
    CHECK(devices[1].backend == "WASAPI");
    CHECK(devices[1].sampleRates.empty());
    CHECK(parseAudioDevices("{\"backends\":[]}").empty());
    CHECK(parseAudioDevices("basura").empty());
}

TEST_CASE("ws039 meters: linear levels become dB inside the meter range", "[ws039][meters]")
{
    CHECK(linearToMeterDb(1.0f) == Catch::Approx(0.0f));
    CHECK(linearToMeterDb(0.5f) == Catch::Approx(-6.0206f).margin(0.001));
    CHECK(linearToMeterDb(0.0f) == kMinDb);
    CHECK(linearToMeterDb(-1.0f) == kMinDb);
    CHECK(linearToMeterDb(1e-9f) == kMinDb);
    CHECK(linearToMeterDb(100.0f) == kMaxDb);
}

// ---------------------------------------------------------------------------------------------------------------
// WS-039 (c): sesion sucia, escaner, catalogo y lista negra
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("ws039c projection: session dirty flag and path reach RackState", "[ws039c][projection]")
{
    auto doc = sampleDocument();
    auto p = project(doc);
    CHECK_FALSE(p.dirty);
    CHECK(p.sessionPath.empty()); // path: null
    CHECK_FALSE(projectRackState(p, {}).sessionDirty);

    doc["session"]["dirty"] = true;
    doc["session"]["path"] = "C:/Users/a/Documents/BacklineDSP/bar.wstage";
    p = project(doc);
    CHECK(p.dirty);
    const auto rack = projectRackState(p, {});
    CHECK(rack.sessionDirty);
    CHECK(rack.sessionPath == "C:/Users/a/Documents/BacklineDSP/bar.wstage");
}

TEST_CASE("ws039c projection: the scanner block becomes ScannerState", "[ws039c][projection]")
{
    auto doc = sampleDocument();
    CHECK_FALSE(project(doc).scanner.running);
    CHECK_FALSE(project(doc).scanner.lastSummary.has_value());

    doc["scanner"] = json::parse(R"({"running": true, "filesDone": 4, "filesTotal": 12,
        "currentFile": "C:/Plugins/Pro-Q 3.vst3", "lastSummary": null})");
    auto running = project(doc).scanner;
    CHECK(running.running);
    CHECK(running.filesDone == 4);
    CHECK(running.filesTotal == 12);
    CHECK(running.currentFile == "C:/Plugins/Pro-Q 3.vst3");
    CHECK_FALSE(running.lastSummary.has_value());

    doc["scanner"] = json::parse(R"({"running": false, "filesDone": 12, "filesTotal": 12, "currentFile": null,
        "lastSummary": {"found": 9, "fromCache": 2, "failures": [{"file": "a", "reason": "crashed"},
        {"file": "b", "reason": "timedOut"}], "cancelled": false}})");
    const auto done = project(doc).scanner;
    CHECK_FALSE(done.running);
    CHECK(done.currentFile.empty());
    REQUIRE(done.lastSummary.has_value());
    CHECK(done.lastSummary->found == 9);
    CHECK(done.lastSummary->fromCache == 2);
    CHECK(done.lastSummary->failed == 2);
    CHECK_FALSE(done.lastSummary->cancelled);
}

TEST_CASE("ws039c projection: a scanner delta is flagged and does not count as a rack change", "[ws039c][projection]")
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(fullOf(sampleDocument(), 10)));
    const auto progress = mirror.applyDelta(deltaOf(11, {DeltaOp{DeltaOpKind::Replace, "/scanner/running", "true"},
                                                         DeltaOp{DeltaOpKind::Add, "/scanner/filesTotal", "3"}}));
    CHECK(progress.kind == DeltaApplied::Kind::Applied);
    CHECK(progress.scanner);
    CHECK_FALSE(progress.relevant);
    CHECK(mirror.scanner().running);
    CHECK(mirror.scanner().filesTotal == 3);

    const auto other = mirror.applyDelta(deltaOf(12, {DeltaOp{DeltaOpKind::Replace, "/channels/ch1/mute", "true"}}));
    CHECK_FALSE(other.scanner);
    CHECK(other.relevant);
}

TEST_CASE("ws039c projection: plugins.catalog answer is parsed and bad entries are skipped", "[ws039c][projection]")
{
    const auto plugins = parsePluginCatalog(R"({"plugins": [
        {"format": "VST3", "uid": "AB12", "name": "Pro-Q 3", "vendor": "FabFilter", "version": "3.2", "path": "$VST3/ProQ3.vst3",
         "category": "Fx|EQ", "numInputs": 2, "numOutputs": 2, "hasEditor": true, "isInstrument": false,
         "acceptsMidi": false, "sidechainChannels": 2},
        {"format": "CLAP", "uid": "cl.nova", "name": "Nova", "vendor": "TDR"},
        {"format": "NOPE", "uid": "x"},
        {"format": "VST3", "uid": ""}
    ]})");
    REQUIRE(plugins.size() == 2);
    CHECK(plugins[0].ref.format == PluginFormatId::Vst3);
    CHECK(plugins[0].ref.uid == "AB12");
    CHECK(plugins[0].ref.vendor == "FabFilter");
    CHECK(plugins[0].category == "Fx|EQ");
    CHECK(plugins[0].hasEditor);
    CHECK(plugins[0].sidechainChannels == 2);
    CHECK(plugins[1].ref.format == PluginFormatId::Clap);
    CHECK(plugins[1].ref.name == "Nova");
    CHECK_FALSE(plugins[1].hasEditor);
    CHECK(parsePluginCatalog("basura").empty());
    CHECK(parsePluginCatalog("{}").empty());
}

TEST_CASE("ws039c projection: the blacklist answer is parsed and both spellings of the reason are normalised",
          "[ws039c][projection]")
{
    const auto list = parseBlacklist(R"({"files": [
        {"path": "C:/Plugins/malo.vst3", "reason": "crashed", "when": "2026-10-28T10:00:00Z"},
        {"path": "C:/Plugins/lento.vst3", "reason": "TimedOut", "when": "2026-10-28T11:00:00Z"},
        {"path": "C:/Plugins/raro.vst3", "reason": "Crashed"},
        {"path": "", "reason": "crashed"}
    ]})");
    REQUIRE(list.size() == 3);
    CHECK(list[0].reason == "crashed");
    CHECK(list[0].when == "2026-10-28T10:00:00Z");
    CHECK(list[1].reason == "timedOut");
    CHECK(list[2].reason == "crashed");
    CHECK(parseBlacklist("basura").empty());
}

TEST_CASE("ws039c projection: the removed flag of scanner.unblacklist", "[ws039c][projection]")
{
    CHECK(parseRemovedFlag(R"({"removed": true})", false));
    CHECK_FALSE(parseRemovedFlag(R"({"removed": false})", true));
    CHECK(parseRemovedFlag("", true));
    CHECK_FALSE(parseRemovedFlag("basura", false));
}

// ---- WS-034 (b): entradas y salidas por separado, errores por dispositivo y descripcion del dispositivo
// ---------------

TEST_CASE("ws034b projection: audio.listDevices trae isInput, isOutput y el error de cada dispositivo",
          "[ws034b][devices]")
{
    const auto devices = parseAudioDevices(
        R"({"backends": [{"name": "Windows Audio", "devices": [
              {"name": "Altavoces", "isInput": false, "isOutput": true},
              {"name": "Microfono", "isInput": true, "isOutput": false}]},
            {"name": "ASIO", "devices": [
              {"name": "Volt", "isInput": true, "isOutput": true, "inputNames": ["In 1"], "outputNames": ["Out 1"],
               "sampleRates": [48000], "bufferSizes": [64], "error": null},
              {"name": "Fantasma", "isInput": true, "isOutput": true, "inputNames": [], "outputNames": [],
               "sampleRates": [], "bufferSizes": [], "error": "No device is connected to the PC."}]}]})");
    REQUIRE(devices.size() == 4);
    CHECK(devices[0].isOutput);
    CHECK_FALSE(devices[0].isInput);
    CHECK(devices[1].isInput);
    CHECK_FALSE(devices[1].isOutput);
    CHECK(devices[2].error.empty());
    CHECK(devices[3].error == "No device is connected to the PC.");
}

TEST_CASE("ws034b projection: los tipos con entradas y salidas separadas y los dispositivos del sistema",
          "[ws034b][devices]")
{
    const auto backends = parseAudioBackends(
        R"({"backends": [
            {"name": "Windows Audio", "separateInputsAndOutputs": true, "inputs": ["Microfono"], "outputs": ["Altavoces"],
             "defaultInput": "Microfono", "defaultOutput": "Altavoces", "devices": []},
            {"name": "ASIO", "separateInputsAndOutputs": false, "inputs": ["Volt"], "outputs": ["Volt"],
             "defaultInput": null, "defaultOutput": null, "devices": []},
            {"separateInputsAndOutputs": true}]})");
    REQUIRE(backends.size() == 2); // el tipo sin nombre se descarta
    CHECK(backends[0].separateInputsAndOutputs);
    CHECK(backends[0].defaultOutput == "Altavoces");
    CHECK_FALSE(backends[1].separateInputsAndOutputs);
    CHECK(backends[1].defaultInput.empty());
    CHECK(parseAudioBackends("basura").empty());
}

TEST_CASE("ws034b projection: la descripcion de un dispositivo se lee con su metodo, avisos y error",
          "[ws034b][devices]")
{
    const auto d = parseAudioDescription(
        R"({"backend": "Windows Audio", "inputDevice": "Mic", "outputDevice": "Speakers",
            "inputNames": ["In 1", "In 2"], "outputNames": ["Out 1"], "sampleRates": [48000], "bufferSizes": [480],
            "defaultSampleRate": 48000, "defaultBufferSize": 480, "currentSampleRate": 0,
            "defaultInputChannels": [1, 2], "defaultOutputChannels": [1], "method": "deviceObject",
            "warnings": ["no existe la salida 'X'"], "error": null, "elapsedMs": 41.2})");
    CHECK(d.backend == "Windows Audio");
    CHECK(d.inputNames.size() == 2);
    CHECK(d.sampleRates == std::vector<double>{48000.0});
    CHECK(d.bufferSizes == std::vector<int>{480});
    CHECK(d.defaultInputChannels == std::vector<int>{1, 2});
    CHECK(d.method == DescribeMethod::DeviceObject);
    REQUIRE(d.warnings.size() == 1);
    CHECK(d.error.empty());
    CHECK(d.elapsedMs == Catch::Approx(41.2));
    CHECK_FALSE(parseAudioDescription("basura").error.empty());
}

TEST_CASE("ws034b projection: engine.audio publica la entrada, la salida y la descripcion del dispositivo",
          "[ws034b][projection]")
{
    auto doc = sampleDocument();
    auto& audio = doc["engine"]["audio"];
    audio["backend"] = "Windows Audio";
    audio["deviceName"] = "Speakers";
    audio["inputDevice"] = "Mic";
    audio["outputDevice"] = "Speakers";
    audio["device"] = json::parse(
        R"({"backend": "Windows Audio", "inputDevice": "Mic", "outputDevice": "Speakers",
            "inputNames": ["Mic 1", "Mic 2"], "outputNames": ["L", "R", "C"], "sampleRates": [44100, 48000],
            "bufferSizes": [128, 480], "defaultSampleRate": 48000, "defaultBufferSize": 480, "method": "deviceObject",
            "warnings": ["no existe la salida 'X': se usa 'Speakers'"], "error": null})");
    const auto s = projectRackState(project(doc), {});
    CHECK(s.io.inputDevice == "Mic");
    CHECK(s.io.outputDevice == "Speakers");
    CHECK(s.io.inputNames == std::vector<std::string>{"Mic 1", "Mic 2"});
    CHECK(s.io.outputNames.size() == 3);
    CHECK(s.io.sampleRates == std::vector<double>{44100.0, 48000.0});
    CHECK(s.io.bufferSizes == std::vector<int>{128, 480});
    REQUIRE(s.io.warnings.size() == 1);
}

TEST_CASE("ws034b projection: un motor anterior a WS-022 solo publica deviceName y vale para los dos lados",
          "[ws034b][projection]")
{
    AudioDeviceInfo volt;
    volt.backend = "ASIO";
    volt.name = "Volt";
    volt.inputNames = {"In 1", "In 2"};
    volt.outputNames = {"Out 1", "Out 2", "Out 3"};
    volt.sampleRates = {48000.0};
    volt.bufferSizes = {64};
    const auto s = projectRackState(project(sampleDocument()), {volt});
    CHECK(s.io.inputDevice == "Volt");
    CHECK(s.io.outputDevice == "Volt");
    CHECK(s.io.inputNames.size() == 2);
    CHECK(s.io.outputNames.size() == 3);
    CHECK(s.io.bufferSizes == std::vector<int>{64});
}

TEST_CASE("ws034b projection: sin descripcion cada lado toma sus canales de su propio dispositivo",
          "[ws034b][projection]")
{
    auto doc = sampleDocument();
    auto& audio = doc["engine"]["audio"];
    audio["backend"] = "Windows Audio";
    audio["deviceName"] = "Speakers";
    audio["inputDevice"] = "Mic";
    audio["outputDevice"] = "Speakers";
    audio["device"] = nullptr;
    AudioDeviceInfo mic;
    mic.backend = "Windows Audio";
    mic.name = "Mic";
    mic.isInput = true;
    mic.inputNames = {"M1"};
    mic.sampleRates = {44100.0};
    mic.bufferSizes = {256};
    AudioDeviceInfo speakers;
    speakers.backend = "Windows Audio";
    speakers.name = "Speakers";
    speakers.isOutput = true;
    speakers.outputNames = {"L", "R"};
    speakers.sampleRates = {48000.0};
    speakers.bufferSizes = {480};
    const auto s = projectRackState(project(doc), {mic, speakers});
    CHECK(s.io.inputNames == std::vector<std::string>{"M1"});
    CHECK(s.io.outputNames == std::vector<std::string>{"L", "R"});
    CHECK(s.io.sampleRates == std::vector<double>{48000.0}); // las del lado de salida
}

// ---- WS-032 (b): editors del motor real -> PluginDetail
// --------------------------------------------------------------

TEST_CASE("ws032b projection: editors publica estado, bounds, display y fullscreen del editor", "[ws032b][projection]")
{
    auto doc = sampleDocument();
    doc["plugins"]["pl1"]["hasEditor"] = true;
    doc["editors"] = {{"pl1",
                       {{"visibility", "visible"},
                        {"bounds", {{"x", 1920}, {"y", 64}, {"width", 1280}, {"height", 736}}},
                        {"display", 1},
                        {"fullscreen", false}}}};
    const auto p = project(doc);
    const auto it = p.details.find(1);
    REQUIRE(it != p.details.end());
    const auto& d = it->second;
    CHECK(d.hasEditor);
    CHECK(d.editor == EditorStatus::Visible);
    CHECK(d.placement.x == 1920);
    CHECK(d.placement.y == 64);
    CHECK(d.placement.width == 1280);
    CHECK(d.placement.height == 736);
    CHECK(d.placement.display == 1);
    CHECK_FALSE(d.placement.fullscreen);
}

TEST_CASE("ws032b projection: un editor oculto conserva su sitio y uno cerrado no figura", "[ws032b][projection]")
{
    auto doc = sampleDocument();
    doc["plugins"]["pl1"]["hasEditor"] = true;
    doc["editors"] = {{"pl1",
                       {{"visibility", "hidden"},
                        {"bounds", {{"x", -1600}, {"y", 40}, {"width", 900}, {"height", 600}}},
                        {"display", 2},
                        {"fullscreen", true}}}};
    const auto hidden = project(doc);
    CHECK(hidden.details.at(1).editor == EditorStatus::Hidden);
    CHECK(hidden.details.at(1).placement.x == -1600); // una pantalla a la izquierda del principal
    CHECK(hidden.details.at(1).placement.display == 2);
    CHECK(hidden.details.at(1).placement.fullscreen);

    doc["editors"] = json::object();
    const auto closed = project(doc);
    CHECK(closed.details.at(1).editor == EditorStatus::Closed);
    CHECK(closed.details.at(1).placement == EditorWindowInfo{});
}

TEST_CASE("ws032b projection: un editor sin bounds legibles no rompe la proyeccion", "[ws032b][projection]")
{
    auto doc = sampleDocument();
    doc["plugins"]["pl1"]["hasEditor"] = true;
    doc["editors"] = {{"pl1", {{"visibility", "visible"}, {"bounds", "raro"}}}};
    const auto p = project(doc);
    CHECK(p.details.at(1).editor == EditorStatus::Visible);
    CHECK(p.details.at(1).placement == EditorWindowInfo{});
}

TEST_CASE("ws032b mirror: un delta de editors avisa de que cambia el editor del plugin", "[ws032b][mirror]")
{
    auto doc = sampleDocument();
    doc["plugins"]["pl1"]["hasEditor"] = true;
    StateMirror mirror;
    REQUIRE(mirror.applyFull(fullOf(doc, 10)));
    const auto before = mirror.project(kReferenceLimits);
    CHECK(before.details.at(1).editor == EditorStatus::Closed);
    const auto outcome = mirror.applyDelta(deltaOf(
        11,
        {{DeltaOpKind::Add, "/editors/pl1",
          R"({"visibility":"visible","bounds":{"x":10,"y":20,"width":300,"height":200},"display":0,"fullscreen":false})"}}));
    CHECK(outcome.kind == DeltaApplied::Kind::Applied);
    CHECK_FALSE(outcome.relevant); // el Rack no cambia...
    CHECK(outcome.details);        // ...pero la pantalla del plugin si
    const auto after = mirror.project(kReferenceLimits);
    CHECK(after.details.at(1).editor == EditorStatus::Visible);
    CHECK(after.details.at(1).placement.width == 300);
}

TEST_CASE("ws153 projection: the cut count is engine.audio.xruns.total, or the legacy rule with an older engine",
          "[ws153][projection]")
{
    // Motor anterior a WS-153 (sin `xruns`): overruns + max(driverXruns, callbackGaps), la regla del remoto.
    auto doc = sampleDocument();
    doc["engine"]["audio"]["overruns"] = 2;
    auto p = project(doc);
    CHECK_FALSE(p.xrunTotal.has_value());
    CHECK(projectedXruns(p) == 5); // 2 + max(1, 3)
    CHECK(projectRackState(p, {}).io.xruns == 5);

    // Motor con WS-153: manda el total ya deduplicado, y el desglose llega a AudioEngineStatus.
    doc["engine"]["audio"]["xruns"] = json::parse(R"({"total": 4, "overload": 1, "late": 2, "driver": 1,
        "startup": 3, "interruptions": 1, "since": {"atMs": 10, "wallTimeMs": 1, "wallTime": "x", "reason": "open"},
        "last": null, "lastSeq": 9})");
    p = project(doc);
    REQUIRE(p.xrunTotal.has_value());
    CHECK(*p.xrunTotal == 4);
    CHECK(projectedXruns(p) == 4);
    CHECK(projectRackState(p, {}).io.xruns == 4);
    CHECK(p.audio.overloads == 1);
    CHECK(p.audio.lateCallbacks == 2);
    CHECK(p.audio.driverCuts == 1);
    CHECK(p.audio.startupXruns == 3);
    CHECK(p.audio.interruptions == 1);
    CHECK(p.audio.overruns == 2); // los de siempre siguen llegando en bruto
}
