// Tests del motor (WS-017): sesion del fixture de ADR-0004 servida por el protocolo, deltas, limites, engine.json y
// lock.

#include "ProtocolTestSupport.h"
#include "backlinedsp/session/SessionIo.h"
#include "engine/NetworkInfo.h" // WS-037
#include "engine/StateDocument.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <fstream>

using namespace backlinedsp;
using namespace std::chrono_literals;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{
fs::path fixturePath()
{
    return fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline";
}

/// Copia del fixture en la carpeta temporal, para tests que guardan la sesion.
fs::path copyFixture(const fs::path& dir)
{
    const auto target = dir / "session.wstage";
    fs::copy_file(fixturePath(), target, fs::copy_options::overwrite_existing);
    return target;
}

struct RunningEngine
{
    explicit RunningEngine(fs::path session = fixturePath(), EditionLimits limits = kReferenceLimits)
    {
        EngineOptions options;
        options.limits = limits;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = std::move(session);
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        pumper = std::make_unique<testing::PumpThread>([this] { engine->pump(); });
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
    }

    ~RunningEngine()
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
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    std::unique_ptr<testing::PumpThread> pumper;
};

json applyDelta(json state, const Delta& delta)
{
    json patch = json::array();
    for (const auto& op : delta.ops)
    {
        json entry{{"op", op.op == DeltaOpKind::Add      ? "add"
                          : op.op == DeltaOpKind::Remove ? "remove"
                                                         : "replace"},
                   {"path", op.path}};
        if (op.op != DeltaOpKind::Remove)
            entry["value"] = json::parse(op.value);
        patch.push_back(std::move(entry));
    }
    return state.patch(patch);
}

json stateOf(const StateFull& full)
{
    return json::parse(full.state);
}

/// Ruta de un parametro del fixture: pl2 / 1001 es "Band 1 Threshold" con valor 0.62.
Command setThreshold(float value)
{
    return ParamSet{PluginId{2}, ParamId{1001}, value};
}
} // namespace

TEST_CASE("Engine: state.full equals the document built from the session model", "[engine]")
{
    RunningEngine e;
    EngineClient client;
    REQUIRE(client.connect(e.clientOptions()));

    const auto loaded = loadSessionFile(fixturePath());
    REQUIRE(loaded.session.has_value());
    ClientInfo self;
    self.clientId = client.clientId();
    self.kind = ClientKind::Cli;
    self.name = "backlinedsp-cli";
    self.localUi = true;
    StateInputs inputs{*loaded.session, kReferenceLimits, fixturePath().generic_string(), false, false, {self}, {}};
    inputs.network = {false, e.started.port, listLanAddresses()}; // WS-037: LAN cerrada por defecto
    // WS-249 (a): el nombre es el del archivo y la sesión de arranque ya figura en las recientes
    inputs.sessionName = "session-v1-example";
    const auto actual = stateOf(*client.lastStateFull());
    // la fecha de uso (WS-249 a, ronda 3) es la del momento de abrir: se toma del propio estado y se comprueba su forma
    REQUIRE(actual.at("session").at("recent").size() == 1);
    const auto usedAt = actual.at("session").at("recent")[0].at("usedAt").get<std::string>();
    CHECK(usedAt.size() == 20);
    CHECK(usedAt.back() == 'Z');
    inputs.recent = {{fixturePath().generic_string(), "session-v1-example", true, usedAt}};
    // WS-089: las carpetas estándar dependen de la máquina; se toman del propio estado y se comprueban aparte.
    REQUIRE(actual.at("scanner").at("roots").is_array());
    CHECK_FALSE(actual.at("scanner").at("roots").empty());
    inputs.scanner.roots = actual.at("scanner").at("roots");
    const auto expected = buildStateDocument(inputs);
    CHECK(actual == expected);
    CHECK(actual.at("session").at("name") == "session-v1-example"); // WS-249: el nombre del archivo
    CHECK(actual.at("channelOrder").size() == 4);
    CHECK(actual.at("plugins").at("pl2").at("params").at("1001").at("value") == 0.62);
    CHECK(actual.at("limits").at("channels").at("max") == 4);
    CHECK(client.welcome()->product == "BacklineDSP Test");
    CHECK(client.welcome()->limits == kReferenceLimits);
}

TEST_CASE("Engine: param.set is confirmed with a delta that reproduces the state", "[engine]")
{
    RunningEngine e;
    EngineClient client;
    REQUIRE(client.connect(e.clientOptions()));
    const auto before = stateOf(*client.lastStateFull());
    const auto baseRevision = client.lastStateFull()->revision;

    const auto id = client.sendCommand(setThreshold(0.25f));
    std::vector<ServerMessage> seen;
    const auto result = client.waitForResult(id, &seen);
    REQUIRE(result.has_value());
    CHECK(result->ok);
    CHECK(result->revision == baseRevision + 1);

    // El delta llega antes que el result y trae la causa.
    REQUIRE(seen.size() == 1);
    const auto* delta = std::get_if<Delta>(&seen[0]);
    REQUIRE(delta != nullptr);
    CHECK(delta->revision == baseRevision + 1);
    REQUIRE(delta->cause.has_value());
    CHECK(delta->cause->requestId == id);
    CHECK(delta->cause->clientId == client.clientId());

    // Aplicar el delta al estado anterior da exactamente el estado actual del motor.
    const auto patched = applyDelta(before, *delta);
    const auto stateId = client.sendCommand(StateGet{});
    std::vector<ServerMessage> afterMessages;
    REQUIRE(client.waitForResult(stateId, &afterMessages).has_value());
    REQUIRE(!afterMessages.empty());
    const auto now = stateOf(std::get<StateFull>(afterMessages[0]));
    CHECK(patched == now);
    CHECK(now.at("plugins").at("pl2").at("params").at("1001").at("value") == 0.25);
    CHECK(now.at("session").at("dirty") == true);
}

TEST_CASE("Engine: other clients see the delta without a cause match", "[engine]")
{
    RunningEngine e;
    EngineClient a;
    EngineClient b;
    REQUIRE(a.connect(e.clientOptions()));
    REQUIRE(b.connect(e.clientOptions()));
    // `a` se entera de que `b` se conecto (lista de clientes), no hace falta para este test: vaciar su cola.
    while (a.receive(100ms))
    {
    }

    const auto id = b.sendCommand(
        ChannelSet{ChannelId{1}, -6.0f, std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt});
    REQUIRE(b.waitForResult(id).has_value());

    const auto message = a.receive(3s);
    REQUIRE(message.has_value());
    const auto* delta = std::get_if<Delta>(&*message);
    REQUIRE(delta != nullptr);
    REQUIRE(delta->cause.has_value());
    CHECK(delta->cause->clientId == b.clientId());
    CHECK(delta->cause->clientId != a.clientId());
    REQUIRE(!delta->ops.empty());
    CHECK(delta->ops[0].path.find("/channels/ch1/gainDb") != std::string::npos);
}

TEST_CASE("Engine: invalid commands return typed errors and change nothing", "[engine]")
{
    RunningEngine e;
    EngineClient client;
    REQUIRE(client.connect(e.clientOptions()));
    const auto revision = client.lastStateFull()->revision;

    const auto expectError = [&](const Command& command, ErrorCode code)
    {
        const auto id = client.sendCommand(command);
        std::vector<ServerMessage> seen;
        const auto result = client.waitForResult(id, &seen);
        REQUIRE(result.has_value());
        CHECK_FALSE(result->ok);
        REQUIRE(result->error.has_value());
        CHECK(result->error->code == code);
        CHECK(seen.empty()); // un comando rechazado no emite delta
        CHECK(result->revision == revision);
    };
    expectError(ParamSet{PluginId{9}, ParamId{1001}, 0.5f}, ErrorCode::NotFoundNode);
    expectError(ParamSet{PluginId{2}, ParamId{4242}, 0.5f}, ErrorCode::NotFoundParam);
    expectError(setThreshold(1.5f), ErrorCode::ProtocolBadMessage);
    expectError(ChannelRemove{ChannelId{99}}, ErrorCode::NotFoundChannel);
    expectError(SnapshotRecall{SnapshotId{9}}, ErrorCode::NotFoundSnapshot);
    expectError(EditorOpen{PluginId{2}, {}, {}}, ErrorCode::PluginNoEditor);
    expectError(PluginMove{PluginId{2}, ChannelId{1}, 7}, ErrorCode::ProtocolBadMessage);
}

TEST_CASE("Engine: plugin 6 and channel 5 are rejected with limit errors under Free", "[engine]")
{
    RunningEngine e;
    EngineClient client;
    REQUIRE(client.connect(e.clientOptions()));

    PluginLoad load;
    load.channelId = ChannelId{2};
    load.ref.format = PluginFormatId::Vst3;
    load.ref.uid = "ABCDEF";
    load.ref.name = "Test FX";
    for (int i = 0; i < 3; ++i) // el fixture trae 2: llegamos a 5
    {
        const auto id = client.sendCommand(load);
        const auto result = client.waitForResult(id);
        REQUIRE(result.has_value());
        CHECK(result->ok);
        CHECK(json::parse(result->data).at("nodeId") == "pl" + std::to_string(3 + i));
    }

    const auto id = client.sendCommand(load);
    const auto result = client.waitForResult(id);
    REQUIRE(result.has_value());
    CHECK_FALSE(result->ok);
    REQUIRE(result->error.has_value());
    CHECK(result->error->code == ErrorCode::LimitPluginInstances);
    const auto details = json::parse(result->error->details);
    CHECK(details.at("used") == 5);
    CHECK(details.at("max") == 5);

    const auto channelId = client.sendCommand(ChannelAdd{"Quinto", {9}, {9}});
    const auto channelResult = client.waitForResult(channelId);
    REQUIRE(channelResult.has_value());
    REQUIRE(channelResult->error.has_value());
    CHECK(channelResult->error->code == ErrorCode::LimitChannels);
}

TEST_CASE("Engine: Pro session with 8 channels loads as out of edition under Free and saves without loss", "[engine]")
{
    RunningEngine e;
    // Sesion de 8 canales escrita por el test, como la guardaria Pro.
    auto loaded = loadSessionFile(fixturePath());
    REQUIRE(loaded.session.has_value());
    auto pro = *loaded.session;
    for (std::uint32_t n = 5; n <= 8; ++n)
    {
        ChannelModel extra;
        extra.id = ChannelId{n};
        extra.name = "Extra " + std::to_string(n);
        extra.color = "#102030";
        extra.in = {static_cast<int>(n)};
        extra.out = {static_cast<int>(n)};
        pro.channels.push_back(extra);
    }
    pro.nextId.ch = 9;
    const auto proFile = e.dataDir.path / "pro8.wstage";
    REQUIRE(saveSessionFile(proFile, pro, false).ok);

    EngineClient client;
    REQUIRE(client.connect(e.clientOptions()));
    auto id = client.sendCommand(SessionLoad{proFile.generic_string()});
    REQUIRE(client.waitForResult(id)->ok);

    id = client.sendCommand(StateGet{});
    std::vector<ServerMessage> seen;
    REQUIRE(client.waitForResult(id, &seen).has_value());
    const auto state = stateOf(std::get<StateFull>(seen.back()));
    CHECK(state.at("channelOrder").size() == 8);
    CHECK(state.at("channels").at("ch4").at("active") == true);
    CHECK(state.at("channels").at("ch5").at("active") == false);
    CHECK(state.at("channels").at("ch8").at("active") == false);
    CHECK(state.at("limits").at("channels").at("used") == 4);

    // Guardar desde Free conserva los 8 canales.
    const auto copy = e.dataDir.path / "saved-from-free.wstage";
    id = client.sendCommand(SessionSave{copy.generic_string()});
    REQUIRE(client.waitForResult(id)->ok);
    const auto reloaded = loadSessionFile(copy);
    REQUIRE(reloaded.session.has_value());
    CHECK(reloaded.session->channels.size() == 8);
    CHECK(reloaded.session->channels[7].name == "Extra 8");
}

TEST_CASE("Engine: engine.shutdown with save writes the session and requests exit", "[engine]")
{
    testing::DataDirGuard keep; // carpeta propia para la copia del fixture (el motor usa la suya al arrancar)
    const auto sessionFile = copyFixture(keep.path);
    RunningEngine e(sessionFile);
    EngineClient client;
    REQUIRE(client.connect(e.clientOptions()));

    REQUIRE(client.waitForResult(client.sendCommand(setThreshold(0.25f)))->ok);
    const auto result = client.waitForResult(client.sendCommand(EngineShutdown{true}));
    REQUIRE(result.has_value());
    CHECK(result->ok);

    const auto end = std::chrono::steady_clock::now() + 3s;
    while (!e.engine->shutdownRequested() && std::chrono::steady_clock::now() < end)
        std::this_thread::sleep_for(5ms);
    CHECK(e.engine->shutdownRequested());

    const auto saved = loadSessionFile(sessionFile);
    REQUIRE(saved.session.has_value());
    const auto& params = saved.session->plugins[1].params;
    CHECK(params[0].value == 0.25f);
}

TEST_CASE("Engine: stopping right after engine.shutdown still delivers the result", "[engine]")
{
    RunningEngine e;
    EngineClient client;
    REQUIRE(client.connect(e.clientOptions()));
    const auto id = client.sendCommand(EngineShutdown{false});
    const auto end = std::chrono::steady_clock::now() + 3s;
    while (!e.engine->shutdownRequested() && std::chrono::steady_clock::now() < end)
        std::this_thread::sleep_for(1ms);
    REQUIRE(e.engine->shutdownRequested());
    e.pumper.reset();
    e.engine->stop(); // como hace el runner: stop() inmediatamente tras shutdownRequested()
    const auto result = client.waitForResult(id);
    REQUIRE(result.has_value());
    CHECK(result->ok);
}

TEST_CASE("Engine: snapshot save and recall restore parameter values", "[engine]")
{
    RunningEngine e;
    EngineClient client;
    REQUIRE(client.connect(e.clientOptions()));

    auto result = client.waitForResult(client.sendCommand(SnapshotSave{"Prueba"}));
    REQUIRE(result.has_value());
    REQUIRE(result->ok);
    const auto snapshotId = json::parse(result->data).at("snapshotId").get<std::string>();
    REQUIRE(client.waitForResult(client.sendCommand(setThreshold(0.1f)))->ok);

    result = client.waitForResult(client.sendCommand(SnapshotRecall{*parseSnapshotId(snapshotId)}));
    REQUIRE(result.has_value());
    CHECK(result->ok);

    std::vector<ServerMessage> seen;
    REQUIRE(client.waitForResult(client.sendCommand(StateGet{}), &seen).has_value());
    const auto state = stateOf(std::get<StateFull>(seen.back()));
    CHECK(state.at("plugins").at("pl2").at("params").at("1001").at("value") == 0.62);
    CHECK(state.at("activeSnapshot") == snapshotId);
}

TEST_CASE("Engine: engine.json is published and removed, and the lock excludes a second engine", "[engine]")
{
    RunningEngine e;
    const auto info = readDiscoveryFile();
    REQUIRE(info.has_value());
    CHECK(info->port == e.started.port);
    CHECK(info->httpPort == e.started.httpPort);
    CHECK(info->token.size() == 32);
    CHECK(info->pid > 0);
    CHECK_FALSE(info->instanceId.empty());
    CHECK(isEngineLockHeld());

    // Un segundo motor sobre la misma carpeta de datos no arranca.
    EngineOptions second;
    second.firstPort = static_cast<std::uint16_t>(e.started.port + 20);
    second.lastPort = static_cast<std::uint16_t>(second.firstPort + 2);
    second.recoverAutosave = false;
    auto other = createEngine(second);
    const auto result = other->start();
    CHECK_FALSE(result.ok);
    CHECK(result.error.find("engine.lock") != std::string::npos);
    // El fallo no debe borrar el engine.json del primero.
    CHECK(readDiscoveryFile().has_value());

    e.pumper.reset();
    e.engine->stop();
    CHECK_FALSE(readDiscoveryFile().has_value());
    CHECK_FALSE(isEngineLockHeld());
}

TEST_CASE("Engine: health on the discovered http port identifies the instance", "[engine]")
{
    RunningEngine e;
    const auto health = httpGet("127.0.0.1", e.discovery->httpPort, "/api/health");
    REQUIRE(health.status == 200);
    const auto body = json::parse(health.body);
    CHECK(body.at("ok") == true);
    CHECK(body.at("instanceId") == e.discovery->instanceId);
    CHECK(body.at("engineVersion") == "0.0.1");
}
