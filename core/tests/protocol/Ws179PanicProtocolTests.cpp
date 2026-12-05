// WS-179 (c): `panic.set` con prioridad en el servidor del protocolo y en el motor real.
//  - Servidor (handler de mentira, como WS-112): `panic.set` no ocupa hueco en la cola ni recibe su `engine.busy`; se
//    despacha en el primer pump() antes que los `ping` y que el resto de órdenes, en su orden de llegada; `on: true` de
//    un cliente listo llama a ServerConfig::urgentPanic() en el hilo de red, sin main (también con main ocupado en una
//    operación declarada con setMainBusy), y urgentPanicDone() en main después de pasar por el handler; `off` y un
//    cliente sin `welcome` no usan el atajo. Ronda 2: contado => aplicado también con el cliente desconectado, al
//    parar (stop() aplica lo urgente) y sin `server` tras un setAllowLan() fallido (H1); dos clientes; tope de 16 por
//    cliente con `panicQueueFull` ante una inundación de 10 000 (H3); guarda RAII si el handler lanza (H-c1). Ronda 3:
//    un cliente cuyo socket se atascó sigue siendo leído (parche de ixwebsocket en Windows, causa del fallo
//    intermitente de la inundación).
//  - Motor real (EngineImpl con el dispositivo simulado en modo manual, TestPlugin a -60 dB y entrada 0,5): con la cola
//    llena y main sin bombear, el audio pasa al seco sin un solo pump() y el primer pump() publica `panic.on` antes que
//    el resto de la cola; `off` espera a main; on y off a la vez; el pedal MIDI (Note y PC), su binding quitado antes
//    de que main drene (H2: se aplica y publica igual) y el learn armado. Ronda 3: stop() con un urgente sin despachar
//    (R3) y un UrgentPanic nuevo al volver a arrancar (R2).
// Sin hardware ni ventanas; el hilo del test es main (y hace de audio con renderBlocks). Nombres de TEST_CASE en ASCII.

#include "../plugins/TestPlugin.h"
#include "../support/ScopedTestThread.h"
#include "ProtocolTestSupport.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/audio/UrgentPanic.h"
#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/control/MidiInput.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/SessionIo.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"
#include "protocol/EngineClient.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace std::chrono_literals;
using json = nlohmann::json;

namespace
{
using Clock = std::chrono::steady_clock;

constexpr const char* kToken = "tok-ws179-c-0123456789";
constexpr std::uint32_t kBusyNode = 77; ///< param.set a este nodo: main "carga un plugin" declarándolo (setMainBusy)

void spinFor(std::chrono::microseconds duration)
{
    const auto end = Clock::now() + duration;
    while (Clock::now() < end)
    {
    }
}

bool waitFor(const std::function<bool()>& done, std::chrono::milliseconds timeout = 3s)
{
    const auto deadline = Clock::now() + timeout;
    while (!done())
    {
        if (Clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

bool isQueueFull(const Result& result)
{
    return !result.ok && result.error && result.error->code == ErrorCode::EngineBusy;
}

// =====================================================================================================================
// Servidor

class RecordingHandler : public CommandHandler
{
public:
    std::variant<Welcome, ErrorInfo> onHello(const ClientInfo&, const Hello&) override
    {
        Welcome welcome;
        welcome.engineVersion = "test";
        welcome.product = "Ws179";
        welcome.instanceId = "ws179";
        welcome.limits = kReferenceLimits;
        return welcome;
    }

    Pong makePong(std::uint64_t seq) override
    {
        return Pong{seq, 40, 0, 1000};
    }

    StateFull makeStateFull() override
    {
        return StateFull{40, "{}"};
    }

    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        std::string entry = "other";
        if (const auto* set = std::get_if<ParamSet>(&envelope.command))
        {
            entry = set->nodeId == PluginId{kBusyNode} ? "busy" : "param";
            if (set->nodeId == PluginId{kBusyNode})
            {
                busyNow = true;
                server->setMainBusy(true);
                spinFor(blockFor);
                server->setMainBusy(false);
                busyNow = false;
            }
        }
        else if (const auto* panic = std::get_if<PanicSet>(&envelope.command))
        {
            entry = panic->on ? "on" : "off";
            if (panic->on && urgent->forced())
                ++onWhileForced; // la confirmación llega después de pasar por aquí
            if (throwOnPanic)
            {
                std::lock_guard lock(mutex);
                order.push_back(entry);
                throw std::runtime_error("handler que lanza (test)");
            }
        }
        {
            std::lock_guard lock(mutex);
            order.push_back(entry);
        }
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        result.revision = 40;
        reply(std::move(result));
    }

    void onDisconnected(const ClientInfo&, bool) override
    {
    }

    std::vector<std::string> takeOrder()
    {
        std::lock_guard lock(mutex);
        auto copy = order;
        order.clear();
        return copy;
    }

    ProtocolServerImpl* server = nullptr;
    std::shared_ptr<UrgentPanic> urgent;
    std::atomic<bool> busyNow{false};
    std::atomic<int> onWhileForced{0};
    std::atomic<bool> throwOnPanic{false}; ///< H-c1: el handler lanza al aplicar `panic.set`
    std::chrono::microseconds blockFor{800ms};
    std::mutex mutex;
    std::vector<std::string> order;
};

struct ServerFixture
{
    ServerFixture()
    {
        handler.server = &server;
        handler.urgent = urgent;
        ServerConfig config;
        config.firstPort = testing::testPort();
        config.lastPort = static_cast<std::uint16_t>(config.firstPort + 4);
        config.localToken = kToken;
        config.instanceId = "ws179";
        config.engineVersion = "test";
        config.urgentPanic = [urgent = urgent] { urgent->request(); };
        config.urgentPanicDone = [urgent = urgent] { urgent->acknowledge(); };
        const auto started = server.start(config, handler);
        REQUIRE(started.ok);
        port = started.port;
        startPumping();
    }

    ~ServerFixture()
    {
        pumper.reset();
        server.stop();
    }

    void startPumping()
    {
        pumper = std::make_unique<testing::PumpThread>([this] { server.pump(); });
    }

    void stopPumping()
    {
        pumper.reset();
    }

    EngineClient::Options options() const
    {
        EngineClient::Options o;
        o.port = port;
        o.token = kToken;
        o.name = "ws179";
        return o;
    }

    std::shared_ptr<UrgentPanic> urgent = std::make_shared<UrgentPanic>();
    RecordingHandler handler;
    ProtocolServerImpl server;
    std::unique_ptr<testing::PumpThread> pumper;
    std::uint16_t port = 0;
};

/// Resultados que llegan durante `duration` (o hasta `done`), en orden.
std::vector<Result> collectResults(EngineClient& client, std::chrono::milliseconds duration,
                                   const std::function<bool(const std::vector<Result>&)>& done = {})
{
    std::vector<Result> out;
    const auto end = Clock::now() + duration;
    while (Clock::now() < end)
    {
        if (auto message = client.receive(5ms))
            if (const auto* result = std::get_if<Result>(&*message))
                out.push_back(*result);
        if (done && done(out))
            break;
    }
    return out;
}

/// Ronda 3: diagnóstico para cuando una orden se queda sin respuesta: lo que el servidor leyó de ese cliente y lo que
/// tiene pendiente. Sólo se imprime si el test falla (INFO).
std::string describeConn(const char* when, const ProtocolServerImpl::ConnDebug& d)
{
    return std::string(when) + ": found=" + (d.found ? "1" : "0") + " textsRead=" + std::to_string(d.textsRead) +
           " pendingPanic=" + std::to_string(d.pendingPanic) + " pendingCommands=" + std::to_string(d.pendingCommands) +
           " outboxSize=" + std::to_string(d.outboxSize) + " outboxIdle=" + (d.outboxIdle ? "1" : "0") +
           " socketBuffered=" + std::to_string(d.socketBuffered);
}

std::string describeResults(const std::vector<Result>& results)
{
    std::size_t ok = 0;
    std::size_t busy = 0;
    for (const auto& r : results)
    {
        ok += r.ok ? 1 : 0;
        busy += isQueueFull(r) ? 1 : 0;
    }
    return "results=" + std::to_string(results.size()) + " ok=" + std::to_string(ok) + " busy=" + std::to_string(busy) +
           " lastRequestId=" + (results.empty() ? std::string("-") : std::to_string(results.back().requestId));
}

// =====================================================================================================================
// Motor real con el simulado en modo manual

constexpr float kQuiet = 0.001f;

/// EngineImpl con audio simulado manual: el test es main (pump) y hace de audio (render). Un cliente remoto conectado.
class ManualEngine
{
public:
    ManualEngine()
    {
        {
            scan_detail::CatalogImpl catalog(dataDir_.path / "plugins");
            REQUIRE(catalog.load());
            const auto file = dataDir_.path / "fake-plugins" / "WS TestPlugin.vst3";
            std::filesystem::create_directories(file.parent_path());
            std::ofstream(file) << "ws179";
            catalog.store(file, scan_detail::fileSignature(file), {test::testPluginDescription()});
            REQUIRE(catalog.save());
        }
        SessionModel session;
        session.id = "ws179-c";
        session.name = "WS-179";
        session.audio.sampleRate = 48000.0;
        session.audio.bufferSize = 64;
        session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
        session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
        ChannelModel ch;
        ch.id = ChannelId{1};
        ch.name = "Canal 1";
        ch.color = "#E0A030";
        ch.in = {1};
        ch.out = {1};
        session.channels = {ch};
        session.nextId = {2, 1, 1, 1};
        const auto file = dataDir_.path / "ws179.wstage";
        REQUIRE(saveSessionFile(file, session, false).ok);

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.midiInbox = inbox;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = std::filesystem::path{};
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = [this]
        {
            audio_detail::SimulatedAudioOptions o;
            o.inputs = 2;
            o.outputs = 2;
            o.realtime = false;
            o.input = [](int, std::int64_t) { return 0.5f; };
            auto engine = std::make_unique<audio_detail::SimulatedAudioEngine>(o);
            sim = engine.get();
            return engine;
        };
        options.pluginFormats = []
        {
            std::vector<std::unique_ptr<PluginFormat>> formats;
            formats.push_back(
                std::make_unique<test::TestPluginFormat>(PluginFormatId::Vst3, test::TestPlugin::Options{}));
            return formats;
        };
        engine = createEngine(options);
        const auto started = engine->start();
        REQUIRE(started.ok);
        const auto discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());

        // El dispositivo abre en el hilo de dispositivos: main bombea hasta que el simulado entrega bloques.
        REQUIRE(pumpUntil([&] { return sim != nullptr && sim->renderBlocks(1) == 1; }, 10s));

        std::atomic<bool> done{false};
        bool connected = false;
        {
            test::ScopedTestThread connecting(
                [&]
                {
                    EngineClient::Options o;
                    o.port = started.port;
                    o.token = discovery->token;
                    o.kind = ClientKind::Remote;
                    o.name = "ws179-c";
                    connected = client.connect(o, 5s);
                    done = true;
                });
            (void)pumpUntil([&] { return done.load(); }, 10s);
        }
        REQUIRE(connected);

        // ch1 con el TestPlugin a -60 dB.
        const auto loaded = call(PluginLoad{ChannelId{1}, std::nullopt, test::testPluginDescription().ref});
        REQUIRE(loaded.has_value());
        REQUIRE(loaded->ok);
        const auto gain = call(ParamSet{PluginId{1}, ParamId{1001}, 0.0f});
        REQUIRE(gain.has_value());
        REQUIRE(gain->ok);
        REQUIRE(render(20).back() < kQuiet);
    }

    ~ManualEngine()
    {
        client.close();
        if (engine)
            engine->stop();
    }

    ManualEngine(const ManualEngine&) = delete;
    ManualEngine& operator=(const ManualEngine&) = delete;

    void pumpOnce()
    {
        engine->pump();
        juce.runFor(1);
    }

    /// call() que debe responder `ok`.
    void callOk(const Command& command)
    {
        const auto result = call(command);
        REQUIRE(result.has_value());
        REQUIRE(result->ok);
    }

    bool pumpUntil(const std::function<bool()>& done, std::chrono::milliseconds timeout = 5s)
    {
        const auto deadline = Clock::now() + timeout;
        while (Clock::now() < deadline)
        {
            engine->pump();
            juce.runFor(1);
            if (done())
                return true;
        }
        return false;
    }

    /// Recibe sin bombear (lo que manda el hilo de red o lo ya encolado por main).
    void receiveFor(std::chrono::milliseconds duration)
    {
        const auto end = Clock::now() + duration;
        while (Clock::now() < end)
            if (auto message = client.receive(2ms))
                seen.push_back(std::move(*message));
    }

    /// Envía y bombea hasta su `result`.
    std::optional<Result> call(const Command& command, std::chrono::milliseconds timeout = 5s)
    {
        const auto id = client.sendCommand(command);
        std::optional<Result> out;
        (void)pumpUntil(
            [&]
            {
                while (auto message = client.receive(0ms))
                {
                    if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                        out = *result;
                    seen.push_back(std::move(*message));
                }
                return out.has_value();
            },
            timeout);
        return out;
    }

    /// `blocks` bloques del simulado (el test hace de hilo de audio) con la salida física 1 grabada.
    std::vector<float> render(int blocks)
    {
        sim->startCapture(static_cast<std::size_t>(blocks) * 64u);
        const auto rendered = sim->renderBlocks(blocks);
        auto out = sim->captured(1);
        out.resize(static_cast<std::size_t>(rendered) * 64u);
        return out;
    }

    /// Bloques de uno en uno, sin bombear, hasta que el pico de un bloque pase de `level` (o `timeout`). Devuelve el
    /// pico del último bloque.
    float renderUntilLoud(float level, std::chrono::milliseconds timeout = 2s)
    {
        float peak = 0.0f;
        const auto deadline = Clock::now() + timeout;
        while (Clock::now() < deadline)
        {
            const auto out = render(1);
            peak = 0.0f;
            for (const float sample : out)
                peak = std::max(peak, std::fabs(sample));
            if (peak > level)
                return peak;
            std::this_thread::sleep_for(1ms);
        }
        return peak;
    }

    std::optional<Result> resultFor(std::uint64_t id) const
    {
        for (const auto& message : seen)
            if (const auto* result = std::get_if<Result>(&message); result && result->requestId == id)
                return *result;
        return std::nullopt;
    }

    /// Índice en `seen` del aviso `code` a partir de `from`; npos si no está.
    std::size_t noticeAt(const std::string& code, std::size_t from = 0) const
    {
        for (std::size_t i = from; i < seen.size(); ++i)
            if (const auto* notice = std::get_if<Notice>(&seen[i]); notice && notice->code == code)
                return i;
        return std::string::npos;
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el último en destruirse

private:
    testing::DataDirGuard dataDir_;

public:
    std::shared_ptr<MidiInbox> inbox = std::make_shared<MidiInbox>(64);
    audio_detail::SimulatedAudioEngine* sim = nullptr;
    std::unique_ptr<Engine> engine;
    EngineClient client;
    std::vector<ServerMessage> seen;
};

ControlAction panicAction()
{
    ControlAction action;
    action.kind = ControlActionKind::Panic;
    return action;
}
} // namespace

// --- Servidor --------------------------------------------------------------------------------------------------------

TEST_CASE("ws179 server: panic.set skips a full queue, never gets engine.busy and goes first in the next pump",
          "[ws179][protocol][queue]")
{
    ServerFixture f;
    f.server.setCommandQueueLimitsForTests(8, 100);
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    f.stopPumping(); // main ocupado: nada se despacha

    for (int i = 0; i < 10; ++i)
        (void)client.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.5f});
    const auto rejected = collectResults(client, 3s, [](const auto& got) { return got.size() >= 2; });
    REQUIRE(rejected.size() == 2); // la cola de este cliente está llena
    CHECK(std::all_of(rejected.begin(), rejected.end(), isQueueFull));

    const auto panicId = client.sendCommand(PanicSet{true});
    // El hilo de red pide el pánico sin main...
    REQUIRE(waitFor([&] { return f.urgent->forced(); }));
    // ...y no lo rechaza: ningún `result` llega mientras main no despache.
    CHECK(collectResults(client, 300ms).empty());
    auto stats = f.server.commandQueueStats();
    CHECK(stats.pending == 8); // el pánico no ocupa hueco
    CHECK(stats.rejectedClient == 2);

    // Un solo pump(): el pánico, el primero; después la cola, en su orden.
    f.server.pump();
    const auto order = f.handler.takeOrder();
    REQUIRE(order.size() == 9);
    CHECK(order.front() == "on");
    CHECK(std::count(order.begin(), order.end(), "param") == 8);
    CHECK(f.handler.onWhileForced == 1); // main lo aplicó antes de confirmarlo
    CHECK_FALSE(f.urgent->forced());
    const auto results = collectResults(client, 3s, [](const auto& got) { return got.size() >= 9; });
    REQUIRE(results.size() == 9);
    CHECK(results.front().requestId == panicId);
    CHECK(results.front().ok);
    stats = f.server.commandQueueStats();
    CHECK(stats.pending == 0);
    CHECK(stats.rejectedClient == 2);
}

TEST_CASE("ws179 server: with main busy the network thread forces the panic and main dispatches it first",
          "[ws179][protocol][busy]")
{
    ServerFixture f;
    f.handler.blockFor = 800ms;
    EngineClient client;
    REQUIRE(client.connect(f.options()));

    (void)client.sendCommand(ParamSet{PluginId{kBusyNode}, ParamId{1}, 0.5f}); // main "carga un plugin"
    REQUIRE(waitFor([&] { return f.handler.busyNow.load(); }));
    for (int i = 0; i < 50; ++i)
        (void)client.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.5f});
    const auto sentAt = Clock::now();
    const auto panicId = client.sendCommand(PanicSet{true});
    REQUIRE(waitFor([&] { return f.urgent->forced(); }));
    const auto forcedMs = std::chrono::duration<double, std::milli>(Clock::now() - sentAt).count();
    CHECK(f.handler.busyNow.load()); // forzado con main aún dentro de la operación larga
    CHECK(forcedMs < 100.0);

    const auto results = collectResults(client, 5s, [](const auto& got) { return got.size() >= 52; });
    REQUIRE(results.size() == 52);
    CHECK(results[0].requestId != panicId); // la carga
    CHECK(results[1].requestId == panicId); // el pánico, justo al volver main y antes que las 50 órdenes
    CHECK(std::all_of(results.begin(), results.end(), [](const Result& r) { return r.ok; }));
    const auto order = f.handler.takeOrder();
    REQUIRE(order.size() == 52);
    CHECK(order[0] == "busy");
    CHECK(order[1] == "on");
    CHECK_FALSE(f.urgent->forced());
}

TEST_CASE("ws179 server: panic off and a client without welcome do not use the shortcut", "[ws179][protocol]")
{
    ServerFixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    f.stopPumping();

    // `off`: se adelanta en la cola pero nunca pasa por el atajo.
    for (int i = 0; i < 5; ++i)
        (void)client.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.5f});
    const auto offId = client.sendCommand(PanicSet{false});
    std::this_thread::sleep_for(200ms);
    CHECK(f.urgent->requested() == 0);
    f.server.pump();
    const auto order = f.handler.takeOrder();
    REQUIRE_FALSE(order.empty());
    CHECK(order.front() == "off");
    const auto results = collectResults(client, 3s, [](const auto& got) { return got.size() >= 6; });
    REQUIRE_FALSE(results.empty());
    CHECK(results.front().requestId == offId);

    // Un cliente cuyo `hello` aún no despachó main: su `panic.set` espera detrás del `hello`, sin atajo.
    EngineClient raw;
    REQUIRE(raw.open(f.options()));
    REQUIRE(raw.send(ClientMessage{Hello{kProtocolVersion, ClientKind::Cli, "ws179-raw", kToken}}));
    (void)raw.sendCommand(PanicSet{true});
    std::this_thread::sleep_for(200ms);
    CHECK(f.urgent->requested() == 0);
    f.server.pump(); // hello -> welcome; el pánico va después, en su orden
    f.server.pump();
    CHECK(f.handler.takeOrder() == std::vector<std::string>{"on"});
    CHECK_FALSE(f.urgent->forced());
}

TEST_CASE("ws179 server: on and off at once keep their order", "[ws179][protocol]")
{
    ServerFixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    f.stopPumping();

    (void)client.sendCommand(PanicSet{true});
    (void)client.sendCommand(PanicSet{false});
    (void)client.sendCommand(PanicSet{true});
    REQUIRE(waitFor([&] { return f.urgent->requested() == 2; }));
    std::this_thread::sleep_for(100ms);
    f.server.pump();
    CHECK(f.handler.takeOrder() == std::vector<std::string>{"on", "off", "on"});
    CHECK(f.handler.onWhileForced == 2);
    CHECK_FALSE(f.urgent->forced());
}

TEST_CASE("ws179 server: two clients, on from one and off from the other, in both arrival orders", "[ws179][protocol]")
{
    // Revisión, test 1: con main parado, A pide `on` (atajo) y B `off`. Gana el último en llegar; el audio no sale del
    // pánico entre medias: la petición de A sólo se confirma después de aplicar su `on`.
    for (const bool onFirst : {true, false})
    {
        ServerFixture f;
        EngineClient a;
        EngineClient b;
        REQUIRE(a.connect(f.options()));
        REQUIRE(b.connect(f.options()));
        f.stopPumping();
        if (onFirst)
        {
            (void)a.sendCommand(PanicSet{true});
            REQUIRE(waitFor([&] { return f.urgent->forced(); }));
            (void)b.sendCommand(PanicSet{false});
        }
        else
        {
            (void)b.sendCommand(PanicSet{false});
            std::this_thread::sleep_for(100ms);
            (void)a.sendCommand(PanicSet{true});
            REQUIRE(waitFor([&] { return f.urgent->forced(); }));
        }
        std::this_thread::sleep_for(100ms);
        f.server.pump();
        const auto order = f.handler.takeOrder();
        CHECK(order == (onFirst ? std::vector<std::string>{"on", "off"} : std::vector<std::string>{"off", "on"}));
        CHECK(f.handler.onWhileForced == 1); // el `on` se aplicó con la petición aún sin confirmar
        CHECK_FALSE(f.urgent->forced());
    }
}

TEST_CASE("ws179 server: an urgent panic from a client that disconnects at once is applied", "[ws179][protocol]")
{
    // Revisión, test 2: el `Close` va detrás de su `panic.set`; lo contado se aplica y sólo después se confirma.
    ServerFixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    f.stopPumping();
    (void)client.sendCommand(PanicSet{true});
    REQUIRE(waitFor([&] { return f.urgent->forced(); }));
    client.close();
    std::this_thread::sleep_for(200ms); // el cierre llega a la bandeja
    f.server.pump();
    CHECK(f.handler.takeOrder() == std::vector<std::string>{"on"});
    CHECK(f.handler.onWhileForced == 1);
    CHECK_FALSE(f.urgent->forced());
}

TEST_CASE("ws179 server: stopping the server applies the urgent panics main never dispatched", "[ws179][protocol]")
{
    // H2 en red: contado => aplicado también al parar: stop() entrega el `panic.set` urgente al handler antes de
    // descartar el resto de la cola (un `off` pendiente, que no pidió el atajo, se descarta como cualquier orden).
    ServerFixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    f.stopPumping();
    (void)client.sendCommand(PanicSet{true});
    (void)client.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.5f});
    REQUIRE(waitFor([&] { return f.urgent->forced(); }));
    std::this_thread::sleep_for(100ms);
    f.server.stop();
    CHECK(f.handler.takeOrder() == std::vector<std::string>{"on"});
    CHECK(f.handler.onWhileForced == 1);
    CHECK_FALSE(f.urgent->forced());
    CHECK(f.urgent->acknowledged() == f.urgent->requested());
}

TEST_CASE("ws179 server: an urgent panic survives a setAllowLan that cannot rebind the port", "[ws179][protocol]")
{
    // H1: setAllowLan() cierra el servidor y no puede reatar el puerto en ninguna dirección: queda sin `server`. Antes
    // pump() volvía sin despachar y el `panic.set` urgente quedaba forzado para siempre (ni el pedal lo quitaba). Ahora
    // se aplica (engine.panic de verdad) y se confirma. Sin abrir 0.0.0.0: el fallo de escucha es simulado.
    ServerFixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    f.stopPumping();
    (void)client.sendCommand(PanicSet{true});
    REQUIRE(waitFor([&] { return f.urgent->forced(); }));
    std::this_thread::sleep_for(100ms);
    f.server.failListenForTests(true);
    const auto lan = f.server.setAllowLan(true);
    CHECK_FALSE(lan.ok);
    f.server.pump();
    CHECK(f.handler.takeOrder() == std::vector<std::string>{"on"});
    CHECK(f.handler.onWhileForced == 1);
    CHECK_FALSE(f.urgent->forced());
    CHECK(f.server.clients().empty()); // y los cierres sintéticos también se despacharon
}

TEST_CASE("ws179 server: a flood of 10000 panic.set from one client is capped and the others keep their heartbeat",
          "[ws179][protocol][flood]")
{
    // H3: tope de kMaxPendingPanicPerClient por cliente; por encima, `engine.busy` con `reason: "panicQueueFull"` desde
    // el hilo de red. La memoria y el pump() quedan acotados y el `ping` de otro cliente sale en la misma vuelta.
    ServerFixture f;
    EngineClient flooder;
    EngineClient other;
    REQUIRE(flooder.connect(f.options()));
    REQUIRE(other.connect(f.options()));
    f.stopPumping();

    std::map<std::uint64_t, bool> sent; // id -> on
    for (int i = 0; i < 10000; ++i)
    {
        const bool on = i % 2 == 0;
        sent[flooder.sendCommand(PanicSet{on})] = on;
    }
    std::size_t busy = 0;
    bool reasonOk = true;
    const auto rejected = collectResults(flooder, 20s, [&](const std::vector<Result>& got)
                                         { return got.size() >= 10000 - kMaxPendingPanicPerClient; });
    for (const auto& result : rejected)
        if (isQueueFull(result))
        {
            ++busy;
            const auto details = json::parse(result.error->details);
            reasonOk = reasonOk && details.at("reason") == "panicQueueFull" &&
                       details.at("limit") == kMaxPendingPanicPerClient;
        }
    CHECK(busy == 10000 - kMaxPendingPanicPerClient);
    CHECK(reasonOk);
    CHECK(f.urgent->requested() == kMaxPendingPanicPerClient / 2); // sólo los `on` admitidos pidieron el atajo

    // Una vuelta de main: las 16 admitidas (y nada más) y el `ping` del otro cliente.
    REQUIRE(other.send(ClientMessage{Ping{5}}));
    std::this_thread::sleep_for(100ms);
    const auto t0 = Clock::now();
    f.server.pump();
    const auto pumpMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    CHECK(f.handler.takeOrder().size() == kMaxPendingPanicPerClient);
    CHECK(pumpMs < 200.0);
    bool pong = false;
    const auto deadline = Clock::now() + 3s;
    while (!pong && Clock::now() < deadline)
        if (auto message = other.receive(10ms); message && std::holds_alternative<Pong>(*message))
            pong = std::get<Pong>(*message).seq == 5;
    CHECK(pong);
    CHECK_FALSE(f.urgent->forced());
    CHECK(f.urgent->acknowledged() == f.urgent->requested());

    // Con hueco otra vez, un `panic.set` nuevo entra y usa el atajo.
    const auto before = f.server.connDebugForTests(flooder.clientId());
    const auto requestedBefore = f.urgent->requested();
    f.startPumping();
    const auto again = flooder.sendCommand(PanicSet{true});
    const auto results = collectResults(
        flooder, 5s, [&](const std::vector<Result>& got)
        { return std::any_of(got.begin(), got.end(), [&](const Result& r) { return r.requestId == again; }); });
    const auto it = std::find_if(results.begin(), results.end(), [&](const Result& r) { return r.requestId == again; });
    // Ronda 3: si falla, qué lado se quedó atrás: ¿leyó el servidor la orden (textsRead +1, requested +1)? ¿llegaron al
    // cliente los 16 `ok` de la vuelta anterior?
    INFO(describeConn("servidor antes de `again`", before));
    INFO(describeConn("servidor despues", f.server.connDebugForTests(flooder.clientId())));
    INFO("urgent requested antes/despues=" << requestedBefore << "/" << f.urgent->requested()
                                           << " acknowledged=" << f.urgent->acknowledged()
                                           << " flooder abierto=" << flooder.isOpen() << " again=" << again);
    INFO("cliente tras `again`: " << describeResults(results));
    REQUIRE(it != results.end());
    CHECK(it->ok);
}

TEST_CASE("ws179 server: a client whose socket congested is still heard right after it drains",
          "[ws179][protocol][congestion]")
{
    // Ronda 3, causa del fallo intermitente de la inundación (ixwebsocket 12.1.0 en Windows, ver
    // cmake/BacklineDSPDependencies.cmake): el servidor envía en modo bloqueante; si el socket se llena, el hilo
    // escritor espera a poder escribir con WSAEventSelect sobre el mismo socket en el que el hilo de red de ixwebsocket
    // espera para leer. WSAEventSelect es una sola asociación por socket (la última gana y al acabar se deshace): el
    // hilo de red se quedaba esperando un evento que ya no recibía nada y no leía a ese cliente hasta el siguiente
    // atasco. Aquí el atasco se fuerza (el cliente deja de leer y el servidor le envía ~2 MB) y, en cuanto se vacía,
    // una orden de ese cliente tiene que tener respuesta. Varias vueltas.
    ServerFixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    const auto id = client.clientId();
    f.stopPumping(); // los `engine.busy` (`panicQueueFull`) los contesta el hilo de red: main no hace falta
    constexpr int kCycles = 6;
    constexpr std::size_t kBurst = 8000; // ~1,7 MB de respuestas: más que los búferes del socket local
    std::size_t maxBuffered = 0;
    for (int cycle = 0; cycle < kCycles; ++cycle)
    {
        INFO("vuelta " << cycle);
        // 1. Las respuestas se acumulan en la cola de salida (escritor en pausa) mientras el servidor lee la ráfaga.
        f.server.pauseWritersForTests(true);
        const auto readStart = f.server.connDebugForTests(id).textsRead;
        for (std::size_t i = 0; i < kBurst; ++i)
            (void)client.sendCommand(PanicSet{false}); // las 16 primeras quedan en cola (main parado); el resto, busy
        REQUIRE(waitFor([&] { return f.server.connDebugForTests(id).textsRead >= readStart + kBurst; }, 20s));
        // 2. El cliente deja de leer y el escritor vuelca la cola: el socket se llena y el envío se atasca.
        client.pauseReadingForTests(true);
        f.server.pauseWritersForTests(false);
        const bool congested = waitFor(
            [&]
            {
                const auto buffered = f.server.connDebugForTests(id).socketBuffered;
                maxBuffered = std::max(maxBuffered, buffered);
                return buffered > 0;
            },
            5s);
        INFO("bytes atascados en ixwebsocket (maximo visto)=" << maxBuffered);
        REQUIRE(congested);
        std::this_thread::sleep_for(50ms); // el escritor y el hilo de red esperan a poder escribir
        // 3. El cliente vuelve a leer: se vacía todo.
        client.pauseReadingForTests(false);
        const auto drained =
            collectResults(client, 20s, [&](const std::vector<Result>& got)
                           { return got.size() >= kBurst - (cycle == 0 ? kMaxPendingPanicPerClient : 0); });
        INFO("cliente tras vaciar: " << describeResults(drained));
        REQUIRE(drained.size() == kBurst - (cycle == 0 ? kMaxPendingPanicPerClient : 0));
        REQUIRE(waitFor(
            [&]
            {
                const auto d = f.server.connDebugForTests(id);
                return d.outboxIdle && d.socketBuffered == 0;
            }));
        std::this_thread::sleep_for(30ms); // las esperas de 10 ms de ixwebsocket terminan
        // 4. Una orden nueva del mismo cliente: el servidor tiene que leerla y contestarla.
        const auto before = f.server.connDebugForTests(id);
        const auto probe = client.sendCommand(PanicSet{false});
        const auto answer = client.waitForResult(probe, nullptr, 2s);
        INFO(describeConn("servidor antes de la sonda", before));
        INFO(describeConn("servidor despues", f.server.connDebugForTests(id)));
        REQUIRE(answer);
        CHECK(isQueueFull(*answer));
    }
    // Las 16 admitidas siguen en cola; con main otra vez, se aplican y un `on` nuevo usa el atajo y se confirma.
    f.startPumping();
    REQUIRE(waitFor([&] { return f.server.connDebugForTests(id).pendingPanic == 0; }));
    const auto on = client.sendCommand(PanicSet{true});
    const auto answer = client.waitForResult(on, nullptr, 5s);
    REQUIRE(answer);
    CHECK(answer->ok);
    CHECK(f.handler.takeOrder().size() == kMaxPendingPanicPerClient + 1);
    CHECK(f.urgent->requested() == 1);
    CHECK(waitFor([&] { return f.urgent->acknowledged() == 1; }));
}

TEST_CASE("ws179 server: if the handler throws while applying an urgent panic it is still acknowledged once",
          "[ws179][protocol]")
{
    // H-c1: la confirmación va en una guarda RAII; las órdenes de pánico que faltaban vuelven a la cola, en su orden, y
    // se aplican en la vuelta siguiente.
    ServerFixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    f.stopPumping();
    (void)client.sendCommand(PanicSet{true});
    (void)client.sendCommand(PanicSet{true});
    REQUIRE(waitFor([&] { return f.urgent->requested() == 2; }));
    std::this_thread::sleep_for(100ms);
    f.handler.throwOnPanic = true;
    CHECK_THROWS_AS(f.server.pump(), std::runtime_error);
    CHECK(f.urgent->acknowledged() == 1); // la que lanzó, confirmada una vez
    CHECK(f.urgent->forced());            // la otra sigue pedida: vuelve a la cola
    f.handler.throwOnPanic = false;
    f.server.pump();
    CHECK(f.handler.takeOrder() == std::vector<std::string>{"on", "on"});
    CHECK_FALSE(f.urgent->forced());
    CHECK(f.urgent->acknowledged() == 2);
}

// --- Motor real
// --------------------------------------------------------------------------------------------------------

TEST_CASE("ws179 engine: with a full queue and main not pumping the audio goes dry and the first pump publishes it",
          "[ws179][engine][protocol]")
{
    ManualEngine e;

    // Main deja de bombear (como dentro de una carga en frío). El cliente llena su cola y pide el pánico.
    std::vector<std::uint64_t> ids;
    for (std::size_t i = 0; i < kMaxPendingCommandsPerClient + 20; ++i)
        ids.push_back(e.client.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.0f}));
    const auto panicId = e.client.sendCommand(PanicSet{true});
    e.receiveFor(300ms); // los 20 que sobran vuelven con engine.busy desde el hilo de red
    std::size_t busy = 0;
    for (const auto& message : e.seen)
        if (const auto* result = std::get_if<Result>(&message))
        {
            CHECK(result->requestId != panicId); // el pánico nunca recibe engine.busy
            if (isQueueFull(*result))
                ++busy;
        }
    CHECK(busy == 20);

    // El audio pasa al seco sin un solo pump().
    CHECK(e.renderUntilLoud(0.45f) > 0.45f);
    CHECK(e.render(4).back() == 0.5f);
    CHECK_FALSE(e.resultFor(panicId).has_value()); // main aún no lo ha visto

    // Primer pump(): el pánico sale el primero (result, aviso y estado) y después la cola.
    const auto from = e.seen.size();
    e.pumpOnce();
    e.receiveFor(500ms);
    std::size_t panicResultAt = std::string::npos;
    std::size_t firstOtherResultAt = std::string::npos;
    for (std::size_t i = from; i < e.seen.size(); ++i)
        if (const auto* result = std::get_if<Result>(&e.seen[i]))
        {
            if (result->requestId == panicId)
                panicResultAt = i;
            else if (firstOtherResultAt == std::string::npos)
                firstOtherResultAt = i;
        }
    REQUIRE(panicResultAt != std::string::npos);
    CHECK(e.resultFor(panicId)->ok);
    CHECK(e.noticeAt("panic.on", from) != std::string::npos);
    CHECK(panicResultAt < firstOtherResultAt);
    REQUIRE(e.pumpUntil(
        [&]
        {
            e.receiveFor(1ms);
            return e.resultFor(ids[kMaxPendingCommandsPerClient - 1]).has_value();
        }));
    CHECK(e.render(4).back() == 0.5f);

    // `off` no usa el atajo: sin pump() el audio sigue en el seco; con el pump(), vuelve el procesado.
    const auto offId = e.client.sendCommand(PanicSet{false});
    e.receiveFor(200ms);
    CHECK(e.render(8).back() == 0.5f);
    const auto beforeOff = e.seen.size();
    e.pumpOnce();
    e.receiveFor(300ms);
    REQUIRE(e.resultFor(offId).has_value());
    CHECK(e.noticeAt("panic.off", beforeOff) != std::string::npos);
    CHECK(e.render(8).back() < kQuiet);

    // `on` y `off` a la vez con main parado: el audio entra en pánico al recibir el `on` y main, en orden, lo apaga.
    const auto onId = e.client.sendCommand(PanicSet{true});
    const auto offAgainId = e.client.sendCommand(PanicSet{false});
    e.receiveFor(200ms);
    CHECK(e.renderUntilLoud(0.45f) > 0.45f);
    e.pumpOnce();
    e.receiveFor(300ms);
    REQUIRE(e.resultFor(onId).has_value());
    REQUIRE(e.resultFor(offAgainId).has_value());
    CHECK(e.render(8).back() < kQuiet);
}

TEST_CASE("ws179 engine: the MIDI pedal reaches the audio without main and release waits for main",
          "[ws179][engine][midi]")
{
    ManualEngine e;
    e.callOk(ControlBindingAdd{*parseMidiSource("note:1:40"), panicAction(), "Pedal"});
    e.callOk(ControlBindingAdd{*parseMidiSource("pc:2:9"), panicAction(), ""});
    (void)e.pumpUntil([] { return false; }, 50ms); // ControlService publica los disparadores en configure()/poll()

    // Note On sin pump(): el primer bloque ya cruza (push() pide el pánico en el hilo del productor).
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 40, 100}));
    auto out = e.render(1);
    REQUIRE(out.size() == 64u);
    CHECK(*std::max_element(out.begin(), out.end()) > 0.1f);
    CHECK(e.render(4).back() == 0.5f);
    auto from = e.seen.size();
    e.pumpOnce();
    e.receiveFor(300ms);
    CHECK(e.noticeAt("panic.on", from) != std::string::npos);

    // Soltar (Note Off) va por main: sin pump() sigue el seco.
    REQUIRE(e.inbox->push({MidiKind::NoteOff, 1, 40, 0}));
    CHECK(e.render(8).back() == 0.5f);
    from = e.seen.size();
    e.pumpOnce();
    e.receiveFor(300ms);
    CHECK(e.noticeAt("panic.off", from) != std::string::npos);
    CHECK(e.render(8).back() < kQuiet);

    // PC alterna: pulsar con el pánico apagado activa al instante; volver a pulsar (apagar) espera a main.
    REQUIRE(e.inbox->push({MidiKind::ProgramChange, 2, 9, 0}));
    out = e.render(1);
    REQUIRE(out.size() == 64u);
    CHECK(*std::max_element(out.begin(), out.end()) > 0.1f);
    e.pumpOnce();
    e.receiveFor(100ms);
    REQUIRE(e.inbox->push({MidiKind::ProgramChange, 2, 9, 0}));
    CHECK(e.render(8).back() == 0.5f);
    e.pumpOnce();
    CHECK(e.render(8).back() < kQuiet);

    // H2: el pedal pisado con main parado y su binding quitado antes de que main drene (como una carga de sesión con
    // otro mapa): main aplica y publica el pánico igual; no sale solo. Sólo un `off` explícito lo quita.
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 40, 100}));
    out = e.render(1);
    REQUIRE(out.size() == 64u);
    CHECK(*std::max_element(out.begin(), out.end()) > 0.1f);
    const auto removeId = e.client.sendCommand(ControlBindingRemove{1}); // bd1 = note:1:40
    e.receiveFor(100ms);
    from = e.seen.size();
    e.pumpOnce(); // el servidor aplica el remove antes de que pumpControl drene el Note On
    e.receiveFor(300ms);
    REQUIRE(e.resultFor(removeId).has_value());
    CHECK(e.resultFor(removeId)->ok);
    CHECK(e.noticeAt("panic.on", from) != std::string::npos); // aplicado y publicado
    CHECK(e.render(8).back() == 0.5f);                        // y no sale solo
    e.callOk(PanicSet{false});
    CHECK(e.render(8).back() < kQuiet);

    // Learn armado: la nota es para el learn, sin atajo y sin pánico.
    e.callOk(ControlLearnStart{panicAction(), "Otro"});
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 40, 100}));
    CHECK(e.render(8).back() < kQuiet);
    e.pumpOnce();
    CHECK(e.render(8).back() < kQuiet);
}

TEST_CASE("ws179 engine: stop with an urgent panic.set main never dispatched applies it and leaves nothing armed",
          "[ws179][engine][stop]")
{
    // Ronda 3, R3 de la revisión: EngineImpl::stop() con un `panic.set` urgente que main no despachó. server_->stop()
    // lo entrega a EngineImpl::onCommand con el audio ya parado (sólo cuadra los contadores): no falla, se aplica
    // (applied) y las peticiones quedan confirmadas. Y no se reabre nada: `stopping_` evita el configure() de
    // afterModelChange() y ControlService::close() retira los disparadores, así que el pedal ya no pide el atajo.
    ManualEngine e;
    e.callOk(ControlBindingAdd{*parseMidiSource("note:1:40"), panicAction(), "Pedal"});
    (void)e.pumpUntil([] { return false; }, 50ms); // ControlService publica los disparadores
    const UrgentPanic* urgent = e.inbox->urgentPanic();
    REQUIRE(urgent != nullptr);
    REQUIRE_FALSE(urgent->forced());
    const auto requested = urgent->requested();

    (void)e.client.sendCommand(PanicSet{true}); // sin pump()
    CHECK(e.renderUntilLoud(0.45f) > 0.45f);    // el atajo ya actúa
    CHECK(urgent->forced());
    CHECK_FALSE(urgent->applied());

    e.engine->stop(); // sin un solo pump()
    CHECK(urgent->requested() == requested + 1);
    CHECK(urgent->acknowledged() == urgent->requested());
    CHECK(urgent->applied()); // pasó por EngineImpl::setPanic durante la parada
    CHECK_FALSE(urgent->forced());

    // Nada quedó armado: el pedal después de parar no cuenta una petición que nadie confirmaría.
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 40, 100}));
    CHECK(urgent->requested() == requested + 1);
    CHECK_FALSE(urgent->forced());
}

TEST_CASE("ws179 engine: a restarted engine gets a fresh urgent panic that the previous run cannot force",
          "[ws179][engine][stop]")
{
    // Ronda 3, R2 de la revisión: el pedal pisado justo antes de parar queda contado y sin confirmar en el UrgentPanic
    // de esa ejecución (stop() cierra el control antes y ya no drena; el audio está parado: no se oye). Si la misma
    // instancia vuelve a arrancar, el grafo nuevo no puede heredarlo: start() crea un UrgentPanic nuevo y el mensaje
    // viejo, al drenarse, se confirma en el objeto viejo.
    ManualEngine e;
    e.callOk(ControlBindingAdd{*parseMidiSource("note:1:40"), panicAction(), "Pedal"});
    (void)e.pumpUntil([] { return false; }, 50ms);
    const UrgentPanic* old = e.inbox->urgentPanic();
    REQUIRE(old != nullptr);
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 40, 100})); // sin pump()
    CHECK(old->forced());
    e.client.close();
    e.engine->stop();
    CHECK(old->forced()); // contado y sin confirmar

    e.sim = nullptr;
    const auto restarted = e.engine->start();
    REQUIRE(restarted.ok);
    const UrgentPanic* fresh = e.inbox->urgentPanic();
    REQUIRE(fresh != nullptr);
    CHECK(fresh != old);
    CHECK_FALSE(fresh->forced());
    REQUIRE(e.pumpUntil([&] { return e.sim != nullptr && e.sim->renderBlocks(1) == 1; }, 10s));
    (void)e.pumpUntil([] { return false; }, 100ms); // drena el Note On del arranque anterior
    CHECK_FALSE(old->forced());                     // confirmado en el objeto viejo
    CHECK(fresh->requested() == 0);
    CHECK_FALSE(fresh->forced());
}
