// Tests de WS-025 (entrega b de WS-018): comandos control.*, rafagas de CC, step con envoltura y lista negra del
// escaner. MIDI simulado por la bandeja `midiInbox` (sin dispositivos), lista de dispositivos inyectada y OSC sobre
// puertos efimeros en loopback. ASCII en los nombres (ctest/Windows).

#include "../protocol/Ws025Support.h"
#include "PortBlocker.h"
#include "audio/JuceRuntime.h"

#include <juce_osc/juce_osc.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <fstream>
#include <set>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace std::chrono_literals;

namespace
{
/// routingSession() con un segundo snapshot (sn2): hace falta para probar el paso con envoltura.
SessionModel controlSession()
{
    auto session = routingSession();
    Snapshot second = session.snapshots.at(0);
    second.id = SnapshotId{2};
    second.name = "Cancion 2";
    second.trigger.reset();
    session.snapshots.push_back(second);
    session.nextId.sn = 3;
    return session;
}

std::vector<MidiDeviceInfo> twoDevices()
{
    return {{"dev-1", "Mi Controlador"}, {"dev-2", "Launchpad"}};
}

void useFakeDevices(EngineOptions& options)
{
    options.midiDeviceLister = twoDevices;
}

ControlAction setParamAction()
{
    ControlAction action;
    action.kind = ControlActionKind::SetParam;
    action.param = {PluginId{2}, ParamId{1001}};
    action.min = 0.2f;
    action.max = 0.8f;
    return action;
}

ControlAction stepAction(int step)
{
    ControlAction action;
    action.kind = ControlActionKind::StepSnapshot;
    action.step = step;
    return action;
}

std::string addBinding(TestEngine& e, const char* source, const ControlAction& action)
{
    const auto result = e.call(ControlBindingAdd{*parseMidiSource(source), action, ""});
    REQUIRE(result.ok);
    return json::parse(result.data).at("bindingId").get<std::string>();
}

/// Cuenta los deltas con `cause.source` = midi que llegan en `window`, y devuelve el ultimo.
int countMidiDeltas(TestEngine& e, std::chrono::milliseconds window, std::optional<Delta>& last)
{
    int count = 0;
    const auto deadline = std::chrono::steady_clock::now() + window;
    while (std::chrono::steady_clock::now() < deadline)
    {
        const auto message = e.client.receive(100ms);
        if (!message)
            continue;
        if (const auto* delta = std::get_if<Delta>(&*message); delta && delta->cause && delta->cause->source == "midi")
        {
            ++count;
            last = *delta;
        }
    }
    return count;
}
} // namespace

TEST_CASE("ws025 control.devices lists the injected MIDI devices", "[control][ws025]")
{
    TestEngine e(controlSession(), useFakeDevices);
    const auto result = e.call(ControlDevices{});
    REQUIRE(result.ok);
    const auto data = json::parse(result.data);
    REQUIRE(data.at("devices").size() == 2);
    CHECK(data.at("devices")[0].at("id") == "dev-1");
    CHECK(data.at("devices")[0].at("name") == "Mi Controlador");
    CHECK(data.at("devices")[1].at("name") == "Launchpad");
}

TEST_CASE("ws025 control.setDevice validates against the device list", "[control][ws025]")
{
    audio_detail::ScopedJuceRuntime
        runtime; // abrir un dispositivo MIDI inexistente consulta a JUCE (no se abre ninguno)
    TestEngine e(controlSession(), useFakeDevices);

    CHECK(errorCodeOf(e.call(ControlSetDevice{"no-existe"})) == "control.deviceNotFound");
    CHECK(e.state().at("control").at("map").at("midiDevice") == "");

    REQUIRE(e.call(ControlSetDevice{"Launchpad"}).ok); // por nombre: se guarda el id estable
    CHECK(e.state().at("control").at("map").at("midiDevice") == "dev-2");
    REQUIRE(e.call(ControlSetDevice{"dev-1"}).ok); // por id
    CHECK(e.state().at("control").at("map").at("midiDevice") == "dev-1");
    REQUIRE(e.call(ControlSetDevice{""}).ok); // ninguno
    const auto state = e.state();
    CHECK(state.at("control").at("map").at("midiDevice") == "");
    CHECK(state.at("session").at("dirty") == true);
}

TEST_CASE("ws025 control.learn.start captures the next MIDI message as a binding", "[control][ws025]")
{
    TestEngine e(controlSession());
    ControlAction mute;
    mute.kind = ControlActionKind::SetMute;
    mute.channel = ChannelId{1};

    std::vector<ServerMessage> seen;
    REQUIRE(e.call(ControlLearnStart{mute, "Mute voz"}, &seen).ok);
    CHECK(e.state().at("control").at("learn").at("armed") == true);

    REQUIRE(e.inbox->push({MidiKind::ControlChange, 1, 20, 100}));
    const auto delta = e.waitForDelta("midi");
    REQUIRE(delta.has_value());

    const auto state = e.state();
    CHECK(state.at("control").at("learn").at("armed") == false);
    const auto& map = state.at("control").at("map");
    REQUIRE(map.at("bindingOrder").size() == 1);
    const auto id = map.at("bindingOrder")[0].get<std::string>();
    CHECK(map.at("bindings").at(id).at("source") == "cc:1:20");
    CHECK(map.at("bindings").at(id).at("label") == "Mute voz");
    CHECK(map.at("bindings").at(id).at("action").at("kind") == "setMute");
    CHECK(map.at("bindings").at(id).at("action").at("channel") == "ch1");
}

TEST_CASE("ws025 control.learn.cancel disarms and bad targets are refused", "[control][ws025]")
{
    TestEngine e(controlSession());
    ControlAction recall;
    recall.snapshot = SnapshotId{9};
    CHECK(errorCodeOf(e.call(ControlLearnStart{recall, ""})) == "notFound.snapshot");
    CHECK(e.state().at("control").at("learn").at("armed") == false);

    recall.snapshot = SnapshotId{2};
    REQUIRE(e.call(ControlLearnStart{recall, ""}).ok);
    CHECK(e.state().at("control").at("learn").at("armed") == true);
    REQUIRE(e.call(ControlLearnCancel{}).ok);
    CHECK(e.state().at("control").at("learn").at("armed") == false);

    // Con el learn cancelado un CC ya no crea nada.
    REQUIRE(e.inbox->push({MidiKind::ControlChange, 1, 20, 100}));
    std::this_thread::sleep_for(150ms);
    CHECK(e.state().at("control").at("map").at("bindingOrder").empty());
}

TEST_CASE("ws025 control.binding add update remove through the engine", "[control][ws025]")
{
    TestEngine e(controlSession());
    ControlAction recall;
    recall.snapshot = SnapshotId{2};

    std::vector<ServerMessage> seen;
    const auto added = e.call(ControlBindingAdd{*parseMidiSource("pc:1:7"), recall, "Cancion 2"}, &seen);
    REQUIRE(added.ok);
    const auto id = json::parse(added.data).at("bindingId").get<std::string>();
    CHECK(id == "bd1");
    bool sawBinding = false;
    for (const auto& message : seen)
        if (const auto* delta = std::get_if<Delta>(&message))
            sawBinding = sawBinding || findOp(*delta, "/control/map/bindings/bd1") != nullptr;
    CHECK(sawBinding);

    // El binding funciona: PC 7 recuerda sn2.
    REQUIRE(e.inbox->push({MidiKind::ProgramChange, 1, 7, 0}));
    const auto delta = e.waitForDelta("midi");
    REQUIRE(delta.has_value());
    REQUIRE(findOp(*delta, "/activeSnapshot") != nullptr);
    CHECK(json::parse(findOp(*delta, "/activeSnapshot")->value) == "sn2");

    ControlBindingUpdate update;
    update.bindingId = 1;
    update.source = *parseMidiSource("pc:2:9");
    update.label = "Balada";
    REQUIRE(e.call(update).ok);
    auto binding = e.state().at("control").at("map").at("bindings").at("bd1");
    CHECK(binding.at("source") == "pc:2:9");
    CHECK(binding.at("label") == "Balada");

    update.bindingId = 7;
    CHECK(errorCodeOf(e.call(update)) == "control.notFoundBinding");
    CHECK(errorCodeOf(e.call(ControlBindingRemove{7})) == "control.notFoundBinding");
    ControlAction missing;
    missing.snapshot = SnapshotId{9};
    CHECK(errorCodeOf(e.call(ControlBindingAdd{*parseMidiSource("pc:1:8"), missing, ""})) == "notFound.snapshot");

    REQUIRE(e.call(ControlBindingRemove{1}).ok);
    CHECK(e.state().at("control").at("map").at("bindingOrder").empty());
}

TEST_CASE("ws025 control.setOsc applies a new configuration and keeps the old one when the port is busy",
          "[control][ws025]")
{
    TestEngine e(controlSession());
    ControlSetOsc osc;
    osc.osc = {true, 0, "", 9001}; // puerto efimero, solo loopback
    REQUIRE(e.call(osc).ok);
    auto state = e.state();
    CHECK(state.at("control").at("oscOpen") == true);
    CHECK(state.at("control").at("oscPort").get<int>() > 0);
    CHECK(state.at("control").at("map").at("osc").at("enabled") == true);

    // Otro socket UDP ocupa un puerto en exclusiva: setOsc a ese puerto falla y se conserva la configuracion anterior.
    UdpPortBlocker blocker;
    REQUIRE(blocker.port() != 0);
    const auto busy = blocker.port();
    osc.osc = {true, busy, "", 9001};
    const auto refused = e.call(osc);
    REQUIRE_FALSE(refused.ok);
    CHECK(errorCodeOf(refused) == "control.oscPortBusy");
    CHECK(refused.error->message.find(std::to_string(busy)) != std::string::npos);
    state = e.state();
    CHECK(state.at("control").at("oscOpen") == true); // se restauro la configuracion anterior (otro puerto efimero)
    CHECK(state.at("control").at("oscPort").get<int>() > 0);
    CHECK(state.at("control").at("oscPort").get<int>() != static_cast<int>(busy));
    CHECK(state.at("control").at("map").at("osc").at("inPort") == 0);

    osc.osc = {false, 0, "", 9001};
    REQUIRE(e.call(osc).ok);
    CHECK(e.state().at("control").at("oscOpen") == false);
}

TEST_CASE("ws025 a burst of 50 CC for one binding publishes a single delta", "[control][ws025]")
{
    TestEngine e(controlSession());
    addBinding(e, "cc:*:7", setParamAction());
    ControlAction mute;
    mute.kind = ControlActionKind::SetMute;
    mute.channel = ChannelId{1};
    addBinding(e, "note:1:36", mute);

    e.pumper.reset(); // el pump lo hace el test: asi toda la rafaga cae en un unico pump()
    for (int cc = 0; cc < 50; ++cc)
        REQUIRE(e.inbox->push({MidiKind::ControlChange, 1, 7, static_cast<std::uint8_t>(cc)}));
    e.engine->pump();

    std::optional<Delta> last;
    CHECK(countMidiDeltas(e, 800ms, last) == 1);
    REQUIRE(last.has_value());
    const auto* value = findOp(*last, "/plugins/pl2/params/1001/value");
    REQUIRE(value != nullptr);
    const double expected = 0.2 + 0.6 * (49.0 / 127.0); // el ultimo CC de la rafaga manda
    CHECK_THAT(json::parse(value->value).get<double>(), Catch::Matchers::WithinAbs(expected, 1e-4));
    CHECK(e.engine->shutdownRequested() == false);

    // Un binding distinto corta la rafaga: dos grupos = dos deltas.
    for (int cc = 0; cc < 3; ++cc)
        REQUIRE(e.inbox->push({MidiKind::ControlChange, 1, 7, static_cast<std::uint8_t>(100 + cc)}));
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 36, 100}));
    e.engine->pump();
    CHECK(countMidiDeltas(e, 800ms, last) == 2);
}

TEST_CASE("ws025 stepSnapshot wraps around at both ends", "[control][ws025]")
{
    TestEngine e(controlSession());
    addBinding(e, "note:1:40", stepAction(1));
    addBinding(e, "note:1:41", stepAction(-1));
    REQUIRE(e.state().at("activeSnapshot") == "sn1");

    const auto step = [&](std::uint8_t note)
    {
        REQUIRE(e.inbox->push({MidiKind::Note, 1, note, 100}));
        const auto delta = e.waitForDelta("midi");
        REQUIRE(delta.has_value());
        REQUIRE(findOp(*delta, "/activeSnapshot") != nullptr);
        return json::parse(findOp(*delta, "/activeSnapshot")->value).get<std::string>();
    };
    CHECK(step(41) == "sn2"); // anterior desde el primero: da la vuelta al ultimo
    CHECK(step(40) == "sn1"); // siguiente desde el ultimo: vuelve al primero
    CHECK(step(40) == "sn2");
    CHECK(step(41) == "sn1");
}

TEST_CASE("ws025 scanner.blacklist lists entries and scanner.unblacklist removes them", "[control][scanner][ws025]")
{
    TestEngine e(controlSession(), {},
                 [](const std::filesystem::path& dataDir)
                 {
                     std::filesystem::create_directories(dataDir / "plugins");
                     std::ofstream out(dataDir / "plugins" / "blacklist.json", std::ios::binary);
                     out << R"({"version":1,"entries":[)"
                         << R"({"path":"C:/Plugins/malo.vst3","reason":"crashed","when":"2026-10-28T10:00:00Z"},)"
                         << R"({"path":"C:/Plugins/lento.vst3","reason":"timedOut","when":"2026-10-28T10:05:00Z"}]})";
                 });

    const auto listed = e.call(ScannerBlacklist{});
    REQUIRE(listed.ok);
    auto files = json::parse(listed.data).at("files");
    REQUIRE(files.size() == 2);
    std::set<std::string> reasons;
    for (const auto& file : files)
    {
        reasons.insert(file.at("reason").get<std::string>());
        CHECK(file.at("when").is_string());
    }
    CHECK(reasons == std::set<std::string>{"crashed", "timedOut"});

    const auto removed = e.call(ScannerUnblacklist{"C:/Plugins/malo.vst3"});
    REQUIRE(removed.ok);
    CHECK(json::parse(removed.data).at("removed") == true);
    // WS-025 (b): quitar lo que no esta en la lista es un error explicito, no `removed: false`.
    const auto again = e.call(ScannerUnblacklist{"C:/Plugins/malo.vst3"});
    CHECK_FALSE(again.ok);
    CHECK(errorCodeOf(again) == "notFound.blacklist");
    CHECK(json::parse(e.call(ScannerBlacklist{}).data).at("files").size() == 1);
}
