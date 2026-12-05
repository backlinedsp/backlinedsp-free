// WS-198 (a): el motor real en proceso con un vigilante de procesos y un lanzador FALSOS. Rol en engine.json y en el
// estado, `hello.pid`, `engine.shutdown {onlyIfLastUi}`, y la secuencia muerte de la interfaz -> `engine.uiLoss` ->
// relanzamiento. Ningún test lanza ni mata un proceso real: los «procesos» son números que el test hace «morir» en el
// vigilante falso, y el «lanzador» sólo cuenta llamadas. Puertos de testPort() (≥ 29470), carpeta de datos temporal,
// audio simulado (sin hardware). El hilo del test bombea el motor y hace de hilo de mensajes de JUCE, como en la app.
// Nombres de TEST_CASE en ASCII (ctest en Windows).

#include "../protocol/ProtocolTestSupport.h"
#include "../support/ScopedTestThread.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/SessionIo.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

namespace
{
constexpr std::uint32_t kFastFail = 0xC0000409u;

/// Lo que el vigilante falso sabe y lo que el test le manda: pids vigilados y salidas pendientes de entregar.
struct FakeWatchState
{
    std::mutex mutex;
    std::vector<std::int64_t> watched;
    std::vector<ProcessExit> pendingExits;
    std::vector<std::int64_t> unwatchable; ///< `watch()` devuelve false para estos

    void die(std::int64_t pid, std::optional<std::uint32_t> code)
    {
        std::lock_guard lock(mutex);
        pendingExits.push_back({pid, code});
    }
    bool isWatched(std::int64_t pid)
    {
        std::lock_guard lock(mutex);
        return std::find(watched.begin(), watched.end(), pid) != watched.end();
    }
    std::size_t watchedCount()
    {
        std::lock_guard lock(mutex);
        return watched.size();
    }
};

class FakeWatch final : public ProcessWatch
{
public:
    explicit FakeWatch(std::shared_ptr<FakeWatchState> state) : state_(std::move(state))
    {
    }
    bool watch(std::int64_t pid) override
    {
        std::lock_guard lock(state_->mutex);
        if (std::find(state_->unwatchable.begin(), state_->unwatchable.end(), pid) != state_->unwatchable.end())
            return false;
        state_->watched.push_back(pid);
        return true;
    }
    std::vector<ProcessExit> poll() override
    {
        std::lock_guard lock(state_->mutex);
        return std::exchange(state_->pendingExits, {});
    }

private:
    std::shared_ptr<FakeWatchState> state_;
};

struct FakeLauncherState
{
    std::atomic<int> calls{0};
    std::atomic<bool> fail{false}; ///< launch() devuelve nullopt
};

class FakeLauncher final : public UiLauncher
{
public:
    explicit FakeLauncher(std::shared_ptr<FakeLauncherState> state) : state_(std::move(state))
    {
    }
    std::optional<std::int64_t> launch() override
    {
        const int n = ++state_->calls;
        if (state_->fail)
            return std::nullopt;
        return 9000 + n;
    }

private:
    std::shared_ptr<FakeLauncherState> state_;
};

SessionModel oneChannelSession()
{
    SessionModel s;
    s.id = "ws198a";
    s.name = "WS-198 a";
    s.audio.sampleRate = 48000.0;
    s.audio.bufferSize = 64;
    s.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    s.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    ChannelModel ch1;
    ch1.id = ChannelId{1};
    ch1.name = "Voz";
    ch1.color = "#E0A030";
    ch1.in = {1};
    ch1.out = {1};
    s.channels = {ch1};
    s.nextId = {2, 1, 1, 1};
    return s;
}

struct Options198
{
    EngineRole role = EngineRole::Engine;
    UiRelaunchMode relaunch = UiRelaunchMode::On;
    std::int64_t uiPid = 0;
    bool audio = false;
};

/// Motor real en proceso con vigilante y lanzador falsos. El hilo del test lo bombea.
class Rig
{
public:
    explicit Rig(const Options198& o = {})
    {
        const auto file = dataDir.path / "ws198a.wstage";
        REQUIRE(saveSessionFile(file, oneChannelSession(), false).ok);
        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = std::filesystem::path{};
        options.role = o.role;
        options.uiRelaunch = o.relaunch;
        options.uiPid = o.uiPid;
        if (o.audio)
        {
            options.audio = EngineAudioMode::Device;
            options.audioEngineFactory = []
            {
                audio_detail::SimulatedAudioOptions simulated;
                return audio_detail::createSimulatedAudioEngine(simulated);
            };
            options.pluginFormats = [] { return std::vector<std::unique_ptr<PluginFormat>>{}; };
        }
        options.processWatchFactory = [state = watch] { return std::make_unique<FakeWatch>(state); };
        options.uiLauncherFactory = [state = launcher] { return std::make_unique<FakeLauncher>(state); };
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
    }

    ~Rig()
    {
        for (auto& client : clients)
            client->close();
        if (engine)
            engine->stop();
        engine.reset();
    }

    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    void pumpOnce()
    {
        engine->pump();
        juce.runFor(1);
    }

    void pumpFor(std::chrono::milliseconds duration)
    {
        const auto deadline = Clock::now() + duration;
        while (Clock::now() < deadline)
            pumpOnce();
    }

    /// Bombea hasta que `done()` o `timeout`; devuelve si se cumplió.
    bool pumpUntil(const std::function<bool()>& done, std::chrono::milliseconds timeout)
    {
        const auto deadline = Clock::now() + timeout;
        while (Clock::now() < deadline)
        {
            if (done())
                return true;
            pumpOnce();
        }
        return done();
    }

    /// Conecta un cliente (el handshake necesita pump() mientras tanto). nullptr si no conectó.
    EngineClient* connect(ClientKind kind, std::int64_t pid = 0, const std::string& name = "ws198a")
    {
        auto client = std::make_unique<EngineClient>();
        EngineClient::Options options;
        options.port = started.port;
        options.token = discovery->token;
        options.kind = kind;
        options.name = name;
        options.processId = pid;
        std::atomic<bool> done{false};
        bool connected = false;
        {
            test::ScopedTestThread connector(
                [&]
                {
                    connected = client->connect(options, 5s);
                    done = true;
                });
            while (!done)
                pumpOnce();
            connector.join();
        }
        if (!connected)
            return nullptr;
        clients.push_back(std::move(client));
        return clients.back().get();
    }

    /// Envía el comando y bombea hasta su `result`; los mensajes anteriores van a `seen` si se pide.
    Result call(EngineClient& client, const Command& command, std::vector<ServerMessage>* seen = nullptr)
    {
        const auto id = client.sendCommand(command);
        const auto deadline = Clock::now() + 10s;
        while (Clock::now() < deadline)
        {
            pumpOnce();
            while (auto message = client.receive(0ms))
            {
                if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                    return *result;
                if (seen)
                    seen->push_back(std::move(*message));
            }
        }
        FAIL("sin result para el comando");
        return {};
    }

    json state(EngineClient& client)
    {
        std::vector<ServerMessage> seen;
        call(client, StateGet{}, &seen);
        for (auto it = seen.rbegin(); it != seen.rend(); ++it)
            if (const auto* full = std::get_if<StateFull>(&*it))
                return json::parse(full->state);
        FAIL("state.get no devolvio state.full");
        return {};
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el último en destruirse
    testing::DataDirGuard dataDir;
    std::shared_ptr<FakeWatchState> watch = std::make_shared<FakeWatchState>();
    std::shared_ptr<FakeLauncherState> launcher = std::make_shared<FakeLauncherState>();
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    std::vector<std::unique_ptr<EngineClient>> clients;
};

/// Operación del delta con esa ruta (nullptr si no está).
const DeltaOp* findOp(const std::vector<ServerMessage>& messages, const std::string& path)
{
    for (const auto& message : messages)
        if (const auto* delta = std::get_if<Delta>(&message))
            for (const auto& op : delta->ops)
                if (op.path == path)
                    return &op;
    return nullptr;
}

/// Lo que el cliente haya recibido hasta ahora (sin esperar).
void drain(EngineClient& client, std::vector<ServerMessage>& into)
{
    while (auto message = client.receive(0ms))
        into.push_back(std::move(*message));
}

/// Cierra el socket de `client` sin despedirse (la caída de una interfaz) o con `bye`.
void goAway(Rig& rig, EngineClient& client, bool withBye)
{
    if (withBye)
        client.send(ClientMessage{Bye{"ui-closed"}});
    rig.pumpFor(50ms);
    client.close();
    rig.pumpFor(100ms);
}
} // namespace

TEST_CASE("ws198a engine: engine.json and engine.role follow the role and uiLoss starts null", "[ws198a][engine]")
{
    for (const auto role : {EngineRole::Engine, EngineRole::Headless})
    {
        Options198 o;
        o.role = role;
        Rig rig(o);
        const std::string expected = role == EngineRole::Engine ? "engine" : "headless";
        REQUIRE(rig.discovery->role.has_value());
        CHECK(*rig.discovery->role == expected);
        auto* cli = rig.connect(ClientKind::Cli);
        REQUIRE(cli != nullptr);
        const auto state = rig.state(*cli);
        CHECK(state["engine"]["role"] == expected);
        REQUIRE(state["engine"].contains("uiLoss"));
        CHECK(state["engine"]["uiLoss"].is_null());
    }
}

TEST_CASE("ws198a engine: --ui-pid and hello.pid are watched, but only from a local desktop UI", "[ws198a][engine]")
{
    Options198 o;
    o.uiPid = 6001;
    Rig rig(o);
    CHECK(rig.watch->isWatched(6001)); // `--ui-pid` se vigila desde el arranque

    REQUIRE(rig.connect(ClientKind::DesktopUi, 7001) != nullptr);
    CHECK(rig.watch->isWatched(7001));
    // un CLI y un remoto con el token local declaran un pid que se ignora
    REQUIRE(rig.connect(ClientKind::Cli, 7002) != nullptr);
    REQUIRE(rig.connect(ClientKind::Remote, 7003) != nullptr);
    CHECK_FALSE(rig.watch->isWatched(7002));
    CHECK_FALSE(rig.watch->isWatched(7003));
    // una interfaz sin pid conecta sin más
    REQUIRE(rig.connect(ClientKind::DesktopUi, 0) != nullptr);
    CHECK(rig.watch->watchedCount() == 2);

    // un pid que el vigilante no puede seguir (ya no existe) no rompe el handshake ni se vigila
    rig.watch->unwatchable.push_back(7004);
    REQUIRE(rig.connect(ClientKind::DesktopUi, 7004) != nullptr);
    CHECK_FALSE(rig.watch->isWatched(7004));
}

TEST_CASE("ws198a engine: a crash without bye relaunches once, publishes uiLoss and the audio keeps running",
          "[ws198a][engine][audio]")
{
    Options198 o;
    o.audio = true;
    Rig rig(o);
    auto* ui = rig.connect(ClientKind::DesktopUi, 7001, "ui");
    auto* cli = rig.connect(ClientKind::Cli, 0, "observer");
    REQUIRE((ui != nullptr && cli != nullptr));
    REQUIRE(rig.pumpUntil([&] { return rig.state(*cli)["engine"]["audio"]["state"] == "running"; }, 10s));
    REQUIRE(rig.call(*cli, MetersSubscribe{}).ok);

    // El audio pasa antes de la caída: llegan medidores.
    std::vector<ServerMessage> seen;
    rig.pumpFor(400ms);
    drain(*cli, seen);
    const auto meterFrames = [](const std::vector<ServerMessage>& messages)
    {
        return std::count_if(messages.begin(), messages.end(),
                             [](const ServerMessage& m) { return std::holds_alternative<MetersFrame>(m); });
    };
    CHECK(meterFrames(seen) >= 3);

    // La interfaz cae: el socket se cierra sin `bye` y su proceso muere con un fallo rápido (0xC0000409).
    seen.clear();
    goAway(rig, *ui, false);
    rig.watch->die(7001, kFastFail);
    CHECK(rig.launcher->calls == 0);
    REQUIRE(rig.pumpUntil([&] { return rig.launcher->calls == 1; }, 5s));
    rig.pumpFor(300ms);
    CHECK(rig.launcher->calls == 1);   // una vez, no más
    CHECK(rig.watch->isWatched(9001)); // el relanzado queda vigilado

    drain(*cli, seen);
    const auto* op = findOp(seen, "/engine/uiLoss");
    REQUIRE(op != nullptr);
    const auto published = json::parse(op->value);
    CHECK(published["id"] == 1);
    CHECK(published["cause"] == "crash");
    CHECK(published["relaunches"] == 1);
    CHECK(published["gaveUp"] == false);
    CHECK(published["wallTime"].get<std::int64_t>() > 1'600'000'000'000);
    CHECK(published["at"].get<std::int64_t>() >= 0);

    const auto state = rig.state(*cli); // y state.full lo trae para quien conecte después
    CHECK(state["engine"]["uiLoss"] == published);
    CHECK(state["engine"]["audio"]["state"] == "running");

    // el audio no se detuvo: siguen llegando medidores y el motor sigue contestando
    seen.clear();
    rig.pumpFor(400ms);
    drain(*cli, seen);
    CHECK(meterFrames(seen) >= 3);
    CHECK_FALSE(rig.engine->shutdownRequested());
}

TEST_CASE("ws198a engine: a farewell with bye never relaunches and leaves uiLoss null", "[ws198a][engine]")
{
    Rig rig;
    auto* ui = rig.connect(ClientKind::DesktopUi, 7001);
    auto* cli = rig.connect(ClientKind::Cli);
    REQUIRE((ui != nullptr && cli != nullptr));
    goAway(rig, *ui, true);
    rig.watch->die(7001, kFastFail); // incluso si el proceso cae al cerrar
    rig.pumpFor(2500ms);
    CHECK(rig.launcher->calls == 0);
    CHECK(rig.state(*cli)["engine"]["uiLoss"].is_null());

    // y una salida normal (código 0) sin despedida tampoco
    auto* second = rig.connect(ClientKind::DesktopUi, 7005);
    REQUIRE(second != nullptr);
    goAway(rig, *second, false);
    rig.watch->die(7005, 0u);
    rig.pumpFor(2500ms);
    CHECK(rig.launcher->calls == 0);
    CHECK(rig.state(*cli)["engine"]["uiLoss"].is_null());
}

TEST_CASE("ws198a engine: log mode counts the relaunch without calling the launcher", "[ws198a][engine]")
{
    Options198 o;
    o.relaunch = UiRelaunchMode::Log;
    Rig rig(o);
    auto* ui = rig.connect(ClientKind::DesktopUi, 7001);
    auto* cli = rig.connect(ClientKind::Cli);
    REQUIRE((ui != nullptr && cli != nullptr));
    goAway(rig, *ui, false);
    rig.watch->die(7001, kFastFail);
    REQUIRE(rig.pumpUntil([&] { return !rig.state(*cli)["engine"]["uiLoss"].is_null(); }, 5s));
    const auto state = rig.state(*cli);
    CHECK(state["engine"]["uiLoss"]["relaunches"] == 1);
    CHECK(state["engine"]["uiLoss"]["cause"] == "crash");
    rig.pumpFor(500ms);
    CHECK(rig.launcher->calls == 0);
}

TEST_CASE("ws198a engine: a headless engine never relaunches, even if asked to", "[ws198a][engine]")
{
    Options198 o;
    o.role = EngineRole::Headless;
    o.relaunch = UiRelaunchMode::On; // lo que pida la opción no importa: sólo `--engine` relanza
    Rig rig(o);
    auto* ui = rig.connect(ClientKind::DesktopUi, 7001);
    auto* cli = rig.connect(ClientKind::Cli);
    REQUIRE((ui != nullptr && cli != nullptr));
    goAway(rig, *ui, false);
    rig.watch->die(7001, kFastFail);
    REQUIRE(rig.pumpUntil([&] { return !rig.state(*cli)["engine"]["uiLoss"].is_null(); }, 5s));
    CHECK(rig.state(*cli)["engine"]["uiLoss"]["relaunches"] == 0);
    rig.pumpFor(1500ms);
    CHECK(rig.launcher->calls == 0);
}

TEST_CASE("ws198a engine: only a desktop UI counts; a CLI and a remote left connected do not stop the relaunch",
          "[ws198a][engine]")
{
    Rig rig;
    auto* ui = rig.connect(ClientKind::DesktopUi, 7001);
    auto* cli = rig.connect(ClientKind::Cli);
    auto* remote = rig.connect(ClientKind::Remote);
    REQUIRE((ui != nullptr && cli != nullptr && remote != nullptr));
    goAway(rig, *ui, false);
    rig.watch->die(7001, kFastFail);
    CHECK(rig.pumpUntil([&] { return rig.launcher->calls == 1; }, 5s));
}

TEST_CASE("ws198a engine: another desktop UI alive cancels the relaunch", "[ws198a][engine]")
{
    Rig rig;
    auto* first = rig.connect(ClientKind::DesktopUi, 7001);
    auto* second = rig.connect(ClientKind::DesktopUi, 7002);
    auto* cli = rig.connect(ClientKind::Cli);
    REQUIRE((first != nullptr && second != nullptr && cli != nullptr));
    goAway(rig, *first, false);
    rig.watch->die(7001, kFastFail);
    REQUIRE(rig.pumpUntil([&] { return !rig.state(*cli)["engine"]["uiLoss"].is_null(); }, 5s));
    CHECK(rig.state(*cli)["engine"]["uiLoss"]["relaunches"] == 0);
    rig.pumpFor(1500ms);
    CHECK(rig.launcher->calls == 0);
}

TEST_CASE("ws198a engine: a launcher that cannot create the process still counts the attempt", "[ws198a][engine]")
{
    Rig rig;
    rig.launcher->fail = true; // el lanzador no logra crear el proceso
    auto* ui = rig.connect(ClientKind::DesktopUi, 7001);
    auto* cli = rig.connect(ClientKind::Cli);
    REQUIRE((ui != nullptr && cli != nullptr));
    goAway(rig, *ui, false);
    rig.watch->die(7001, kFastFail);
    // intento 1 a ~1 s; el siguiente tardaría kUiConnectTimeoutMs (20 s, reloj real): se comprueba el primero y que no
    // hay otro en los segundos siguientes (la cuenta completa hasta `gaveUp` está en los tests puros del supervisor)
    REQUIRE(rig.pumpUntil([&] { return rig.launcher->calls == 1; }, 5s));
    rig.pumpFor(2s);
    CHECK(rig.launcher->calls == 1);
    CHECK(rig.state(*cli)["engine"]["uiLoss"]["relaunches"] == 1);
}

TEST_CASE("ws198a engine: engine.shutdown onlyIfLastUi keeps the engine while another desktop UI is connected",
          "[ws198a][engine][shutdown]")
{
    Rig rig;
    auto* first = rig.connect(ClientKind::DesktopUi, 7001);
    auto* second = rig.connect(ClientKind::DesktopUi, 7002);
    auto* cli = rig.connect(ClientKind::Cli);
    REQUIRE((first != nullptr && second != nullptr && cli != nullptr));

    // dos ventanas: la primera se va y el motor sigue
    const auto kept = rig.call(*first, EngineShutdown{false, true});
    REQUIRE(kept.ok);
    REQUIRE_FALSE(kept.data.empty());
    CHECK(json::parse(kept.data)["kept"] == true);
    rig.pumpFor(2s);
    CHECK_FALSE(rig.engine->shutdownRequested());
    CHECK(rig.state(*cli)["engine"]["role"] == "engine"); // contesta 2 s después
    goAway(rig, *first, true);

    // la segunda es la última (el CLI no cuenta): para el motor
    const auto last = rig.call(*second, EngineShutdown{false, true});
    CHECK(last.ok);
    CHECK_FALSE(last.data.find("kept") != std::string::npos);
    CHECK(rig.pumpUntil([&] { return rig.engine->shutdownRequested(); }, 3s));
}

TEST_CASE("ws198a engine: engine.shutdown without onlyIfLastUi stops as before", "[ws198a][engine][shutdown]")
{
    Rig rig;
    auto* first = rig.connect(ClientKind::DesktopUi, 7001);
    auto* second = rig.connect(ClientKind::DesktopUi, 7002);
    REQUIRE((first != nullptr && second != nullptr));
    CHECK(rig.call(*first, EngineShutdown{false}).ok);
    CHECK(rig.pumpUntil([&] { return rig.engine->shutdownRequested(); }, 3s));
}

TEST_CASE("ws198a engine: stopping the engine never relaunches the UI", "[ws198a][engine]")
{
    Rig rig;
    auto* ui = rig.connect(ClientKind::DesktopUi, 7001);
    REQUIRE(ui != nullptr);
    goAway(rig, *ui, false);
    rig.watch->die(7001, kFastFail);
    rig.pumpFor(400ms); // el vigilante entrega la muerte; aún en gracia
    rig.engine->stop();
    std::this_thread::sleep_for(1500ms); // pasada la gracia nadie llama al lanzador
    rig.engine->pump();                  // tras stop() no hace nada
    CHECK(rig.launcher->calls == 0);
}
