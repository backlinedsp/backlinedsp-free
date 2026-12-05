// Tests del control externo dentro del motor (WS-018): MIDI simulado (se inyecta en la bandeja, sin hardware) y OSC
// real por loopback aplican acciones por el mismo camino que los comandos del protocolo, con `cause.source` en el
// delta.

#include "../protocol/ProtocolTestSupport.h"
#include "audio/JuceRuntime.h"
#include "backlinedsp/session/SessionIo.h"
#include "protocol/EngineClient.h"

#include <juce_osc/juce_osc.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>

using namespace backlinedsp;
using namespace std::chrono_literals;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{
/// Sesion de prueba: la del fixture de ADR-0004 (sn1 con trigger PC 1/0) mas sn2 y un mapa de control.
SessionModel controlSession(const std::string& midiDevice = {})
{
    auto loaded = loadSessionFile(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline");
    REQUIRE(loaded.session.has_value());
    auto session = std::move(*loaded.session);

    Snapshot second = session.snapshots.at(0);
    second.id = SnapshotId{2};
    second.name = "Cancion 2";
    second.trigger.reset();
    for (auto& channel : second.channels)
        if (channel.channel == ChannelId{1})
            channel.gainDb = -6.0f;
    session.snapshots.push_back(second);
    session.nextId.sn = 3;

    ControlAction recall;
    recall.snapshot = SnapshotId{2};
    ControlAction param;
    param.kind = ControlActionKind::SetParam;
    param.param = {PluginId{2}, ParamId{1001}};
    param.min = 0.2f;
    param.max = 0.8f;
    ControlAction mute;
    mute.kind = ControlActionKind::SetMute;
    mute.channel = ChannelId{1};
    ControlAction step;
    step.kind = ControlActionKind::StepSnapshot;
    step.step = -1;

    auto& control = session.control;
    control.midiDevice = midiDevice;
    control.bindings = {{1, *parseMidiSource("pc:1:7"), recall, "Cancion 2"},
                        {2, *parseMidiSource("cc:*:7"), param, "Threshold"},
                        {3, *parseMidiSource("note:1:36"), mute, "Mute voz"},
                        {4, *parseMidiSource("note:1:37"), step, "Anterior"}};
    control.nextBindingId = 5;
    control.osc.enabled = true;
    control.osc.inPort = 0; // efimero: el puerto real sale en state.control.oscPort
    return session;
}

struct ControlEngine
{
    explicit ControlEngine(const SessionModel& session)
    {
        const auto file = dataDir.path / "control.wstage";
        REQUIRE(saveSessionFile(file, session, false).ok);
        inbox = std::make_shared<MidiInbox>(256);

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.midiInbox = inbox;
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        pumper = std::make_unique<testing::PumpThread>([this] { engine->pump(); });
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
    }

    ~ControlEngine()
    {
        pumper.reset();
        engine->stop();
    }

    EngineClient::Options clientOptions() const
    {
        EngineClient::Options options;
        options.port = started.port;
        options.token = discovery->token;
        return options;
    }

    testing::DataDirGuard dataDir;
    std::shared_ptr<MidiInbox> inbox;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    std::unique_ptr<testing::PumpThread> pumper;
};

/// Espera el siguiente delta cuya causa sea `source`.
std::optional<Delta> waitForDelta(EngineClient& client, const std::string& source)
{
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (std::chrono::steady_clock::now() < deadline)
    {
        const auto message = client.receive(500ms);
        if (!message)
            continue;
        if (const auto* delta = std::get_if<Delta>(&*message); delta && delta->cause && delta->cause->source == source)
        {
            // Evidencia de WS-018: con WS_CONTROL_TRACE muestra el delta tal como viaja por el WebSocket.
            if (std::getenv("WS_CONTROL_TRACE"))
                std::printf("delta %s\n", serialize(*message).c_str());
            return *delta;
        }
    }
    return std::nullopt;
}

const DeltaOp* findOp(const Delta& delta, const std::string& path)
{
    for (const auto& op : delta.ops)
        if (op.path == path)
            return &op;
    return nullptr;
}

json currentState(EngineClient& client)
{
    const auto id = client.sendCommand(StateGet{});
    std::vector<ServerMessage> seen;
    REQUIRE(client.waitForResult(id, &seen).has_value());
    for (const auto& message : seen)
        if (const auto* full = std::get_if<StateFull>(&message))
            return json::parse(full->state);
    FAIL("state.get no devolvio state.full");
    return {};
}
} // namespace

TEST_CASE("engine: simulated MIDI applies bindings with cause source midi", "[control][engine]")
{
    ControlEngine e(controlSession());
    EngineClient client;
    REQUIRE(client.connect(e.clientOptions()));

    const auto initial = json::parse(client.lastStateFull()->state);
    CHECK(initial.at("activeSnapshot") == "sn1");
    CHECK(initial.at("control").at("map").at("bindingOrder").size() == 4);
    CHECK(initial.at("control").at("map").at("bindings").at("bd1").at("source") == "pc:1:7");
    CHECK(initial.at("control").at("learn").at("armed") == false);
    CHECK(initial.at("control").at("midiOpen") == false);

    // PC 7 -> binding explicito bd1 -> recall de sn2.
    REQUIRE(e.inbox->push({MidiKind::ProgramChange, 1, 7, 0}));
    auto delta = waitForDelta(client, "midi");
    REQUIRE(delta.has_value());
    CHECK(delta->cause->clientId == 0);
    const auto* active = findOp(*delta, "/activeSnapshot");
    REQUIRE(active != nullptr);
    CHECK(json::parse(active->value) == "sn2");
    CHECK(findOp(*delta, "/channels/ch1/gainDb") != nullptr);

    // PC 0 -> trigger implicito de sn1 (no esta en control.bindings).
    REQUIRE(e.inbox->push({MidiKind::ProgramChange, 1, 0, 0}));
    delta = waitForDelta(client, "midi");
    REQUIRE(delta.has_value());
    REQUIRE(findOp(*delta, "/activeSnapshot") != nullptr);
    CHECK(json::parse(findOp(*delta, "/activeSnapshot")->value) == "sn1");

    // CC 7 a tope -> parametro en el maximo del rango (0.8).
    REQUIRE(e.inbox->push({MidiKind::ControlChange, 3, 7, 127}));
    delta = waitForDelta(client, "midi");
    REQUIRE(delta.has_value());
    const auto* value = findOp(*delta, "/plugins/pl2/params/1001/value");
    REQUIRE(value != nullptr);
    CHECK_THAT(json::parse(value->value).get<double>(), Catch::Matchers::WithinAbs(0.8, 1e-6));

    // Nota 36 alterna el mute de ch1 (en el fixture estaba sin mute).
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 36, 100}));
    delta = waitForDelta(client, "midi");
    REQUIRE(delta.has_value());
    REQUIRE(findOp(*delta, "/channels/ch1/mute") != nullptr);
    CHECK(json::parse(findOp(*delta, "/channels/ch1/mute")->value) == true);

    // Nota 37 = snapshot anterior; con sn1 activo (el primero) da la vuelta al ultimo, sn2 (WS-025: con envoltura).
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 37, 100}));
    delta = waitForDelta(client, "midi");
    REQUIRE(delta.has_value());
    REQUIRE(findOp(*delta, "/activeSnapshot") != nullptr);
    CHECK(json::parse(findOp(*delta, "/activeSnapshot")->value) == "sn2");

    const auto state = currentState(client);
    CHECK(state.at("activeSnapshot") == "sn2");
    CHECK(state.at("session").at("dirty") == true);
    CHECK(state.at("control").at("lastError").is_null());
    CHECK(state.at("control").at("dropped") == 0);
}

TEST_CASE("engine: real OSC over loopback applies actions with cause source osc", "[control][engine]")
{
    ControlEngine e(controlSession());
    EngineClient client;
    REQUIRE(client.connect(e.clientOptions()));

    const auto initial = json::parse(client.lastStateFull()->state);
    REQUIRE(initial.at("control").at("oscOpen") == true);
    const auto port = initial.at("control").at("oscPort").get<int>();
    REQUIRE(port > 0);

    juce::OSCSender sender;
    REQUIRE(sender.connect("127.0.0.1", port));
    REQUIRE(sender.send(juce::OSCMessage("/ws/snapshot/recall", 2)));
    auto delta = waitForDelta(client, "osc");
    REQUIRE(delta.has_value());
    REQUIRE(findOp(*delta, "/activeSnapshot") != nullptr);
    CHECK(json::parse(findOp(*delta, "/activeSnapshot")->value) == "sn2");

    REQUIRE(sender.send(juce::OSCMessage("/ws/param/pl2/1001", 0.25f)));
    delta = waitForDelta(client, "osc");
    REQUIRE(delta.has_value());
    const auto* value = findOp(*delta, "/plugins/pl2/params/1001/value");
    REQUIRE(value != nullptr);
    CHECK_THAT(json::parse(value->value).get<double>(), Catch::Matchers::WithinAbs(0.25, 1e-6));

    // Un snapshot que no existe no tumba nada: queda anotado en control.lastError.
    REQUIRE(sender.send(juce::OSCMessage("/ws/snapshot/recall", 99)));
    std::this_thread::sleep_for(300ms);
    const auto state = currentState(client);
    CHECK(state.at("control").at("lastError").is_string());
    CHECK(state.at("activeSnapshot") == "sn2");
}

TEST_CASE("engine: a missing MIDI device is reported and the engine keeps running", "[control][engine]")
{
    audio_detail::ScopedJuceRuntime runtime; // la enumeracion de dispositivos MIDI lo necesita (no se abre ninguno)
    ControlEngine e(controlSession("dispositivo-que-no-existe-ws018"));
    EngineClient client;
    REQUIRE(client.connect(e.clientOptions()));
    const auto state = json::parse(client.lastStateFull()->state);
    CHECK(state.at("control").at("midiOpen") == false);
    REQUIRE(state.at("control").at("lastError").is_string());
    CHECK(state.at("control").at("lastError").get<std::string>().find("dispositivo-que-no-existe-ws018") !=
          std::string::npos);

    // El motor sigue sirviendo: MIDI simulado y comandos normales funcionan.
    REQUIRE(e.inbox->push({MidiKind::ProgramChange, 1, 7, 0}));
    CHECK(waitForDelta(client, "midi").has_value());
}
