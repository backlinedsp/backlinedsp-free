#pragma once

// Ayudas de los tests de WS-025: un motor real en un hilo con sesion propia, un cliente conectado y la lista de un
// comando de cada tipo nuevo. Sin dispositivos MIDI ni de audio reales: el control se inyecta por `midiInbox`.

#include "ProtocolTestSupport.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/SessionIo.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <functional>
#include <memory>
#include <vector>

namespace backlinedsp::testing
{
using json = nlohmann::json;

/// Sesion de prueba: la del fixture de ADR-0004 (ch1 con pl1 y pl2, ch2, ch3, ch4, sn1) mas un bus ch5 de dos lineas.
inline SessionModel routingSession()
{
    auto loaded = loadSessionFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline");
    REQUIRE(loaded.session.has_value());
    auto session = std::move(*loaded.session);
    ChannelModel bus;
    bus.id = ChannelId{5};
    bus.name = "Bus reverb";
    bus.color = "#A060E0";
    bus.kind = ChannelKind::Bus;
    bus.busWidth = 2;
    bus.out = {5, 6};
    session.channels.push_back(bus);
    session.nextId.ch = 6;
    return session;
}

/// Motor (hilo de pump propio) + cliente conectado. `before` recibe la carpeta de datos antes de arrancar.
struct TestEngine
{
    explicit TestEngine(const SessionModel& session, const std::function<void(EngineOptions&)>& tweak = {},
                        const std::function<void(const std::filesystem::path&)>& before = {})
    {
        if (before)
            before(dataDir.path);
        const auto file = dataDir.path / "ws025.wstage";
        REQUIRE(saveSessionFile(file, session, false).ok);
        inbox = std::make_shared<MidiInbox>(256);

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.midiInbox = inbox;
        options.limits = EditionLimits{}; // sin limites: los de Free ya se prueban en otras tareas
        if (tweak)
            tweak(options);
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        pumper = std::make_unique<PumpThread>([this] { engine->pump(); });
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());

        EngineClient::Options clientOptions;
        clientOptions.port = started.port;
        clientOptions.token = discovery->token;
        REQUIRE(client.connect(clientOptions));
    }

    ~TestEngine()
    {
        client.close();
        pumper.reset();
        engine->stop();
    }

    TestEngine(const TestEngine&) = delete;
    TestEngine& operator=(const TestEngine&) = delete;

    /// Envia el comando y espera su `result`; los deltas anteriores van a `seen`.
    Result call(const Command& command, std::vector<ServerMessage>* seen = nullptr)
    {
        const auto id = client.sendCommand(command);
        const auto result = client.waitForResult(id, seen);
        REQUIRE(result.has_value());
        return *result;
    }

    /// Documento de estado actual (state.get).
    json state()
    {
        std::vector<ServerMessage> seen;
        call(StateGet{}, &seen);
        for (const auto& message : seen)
            if (const auto* full = std::get_if<StateFull>(&message))
                return json::parse(full->state);
        FAIL("state.get no devolvio state.full");
        return {};
    }

    /// Espera el siguiente delta con `cause.source` = `source`.
    std::optional<Delta> waitForDelta(const std::string& source,
                                      std::chrono::milliseconds timeout = std::chrono::seconds(5))
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline)
        {
            const auto message = client.receive(std::chrono::milliseconds(300));
            if (!message)
                continue;
            if (const auto* delta = std::get_if<Delta>(&*message);
                delta && delta->cause && delta->cause->source == source)
                return *delta;
        }
        return std::nullopt;
    }

    DataDirGuard dataDir;
    std::shared_ptr<MidiInbox> inbox;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    std::unique_ptr<PumpThread> pumper;
    EngineClient client;
};

/// Texto del codigo de error de un resultado ("" si ok).
inline std::string errorCodeOf(const Result& result)
{
    return result.error ? std::string(toString(result.error->code)) : std::string{};
}

/// Operacion de un delta por ruta, o nullptr.
inline const DeltaOp* findOp(const Delta& delta, const std::string& path)
{
    for (const auto& op : delta.ops)
        if (op.path == path)
            return &op;
    return nullptr;
}

/// Un comando de cada tipo que anade WS-025 (para las pruebas del codec).
inline std::vector<Command> ws025Commands()
{
    ControlAction recall;
    recall.snapshot = SnapshotId{2};
    ControlAction param;
    param.kind = ControlActionKind::SetParam;
    param.param = {PluginId{2}, ParamId{1001}};
    param.min = 0.25f;
    param.max = 0.75f;
    param.inverted = true;

    SendAdd toBus;
    toBus.channelId = ChannelId{1};
    toBus.toBus = ChannelId{5};
    toBus.pre = true;
    SendAdd toKey;
    toKey.channelId = ChannelId{2};
    toKey.toSidechain = PluginId{2};
    SendSet sendSet;
    sendSet.channelId = ChannelId{1};
    sendSet.nodeId = makeNodeId(NodeSpace::Host, 1);
    sendSet.gainDb = -6.0f;
    sendSet.mute = true;
    sendSet.pre = false;
    ControlSetOsc osc;
    osc.osc = {true, 9000, "192.168.1.20", 9001};
    ControlBindingUpdate update;
    update.bindingId = 3;
    update.source = MidiSource{MidiSourceKind::ControlChange, 0, 7, std::nullopt};
    update.action = param;
    update.label = "Umbral";

    return {
        RoutingConnect{ChannelId{1}, {EndpointKind::In, 0}, {EndpointKind::Plugin, 2}, InputPort::Main},
        RoutingDisconnect{ChannelId{1}, {EndpointKind::OtherIn, 2}, {EndpointKind::Plugin, 2}, InputPort::Sidechain},
        RoutingAddNode{ChannelId{1}, HostNodeKind::Sum},
        RoutingRemoveNode{ChannelId{1}, makeNodeId(NodeSpace::Host, 5)},
        toBus,
        toKey,
        SendRemove{ChannelId{1}, makeNodeId(NodeSpace::Host, 7)},
        sendSet,
        ChannelAddBus{"Bus FX", 2, {5, 6}},
        RoutingToLinear{ChannelId{1}},
        ShowSet{true},
        ControlDevices{},
        ControlSetDevice{"Mi Controlador"},
        osc,
        ControlLearnStart{param, "Umbral"},
        ControlLearnCancel{},
        ControlBindingAdd{*parseMidiSource("pc:1:5:b129"), recall, "Cancion 2"},
        update,
        ControlBindingRemove{3},
        ScannerBlacklist{},
        ScannerUnblacklist{"C:/Plugins/malo.vst3"}};
}
} // namespace backlinedsp::testing
