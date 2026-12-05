// WS-220 (a): protocolo de «Escuchar sin plugin». `plugin.listenBypass {pluginId, on}`: codec, SHOW, estado
// `plugins.<id>.listenBypass` y su delta (aparte de `bypass`, que no cambia), retención por cliente, caducidad real a
// los 2 s con aviso `plugin.listenExpired`, caída del cliente, ciclo de vida (plugin.remove, plugin.move,
// channel.remove, session.new/load), que ni la sesión ni los snapshots ni session.save la llevan, la caducidad con
// órdenes pendientes en la cola y el nivel de salida contra un motor con audio simulado. Motor real en un hilo; sin
// hardware ni ventanas. ASCII en los nombres (ctest).

#include "../plugins/TestPlugin.h"
#include "Ws025Support.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/session/SessionIo.h"
#include "engine/ShowMode.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using json = nlohmann::json;
using namespace std::chrono_literals;

namespace
{
template <typename T> T parseAs(const std::string& message)
{
    ErrorInfo error;
    const auto parsed = parseClientMessage(message, error);
    INFO(message);
    REQUIRE(parsed.has_value());
    const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
    REQUIRE(envelope != nullptr);
    const auto* command = std::get_if<T>(&envelope->command);
    REQUIRE(command != nullptr);
    return *command;
}

ErrorCode parseFails(const std::string& message)
{
    ErrorInfo error;
    const auto parsed = parseClientMessage(message, error);
    INFO(message);
    REQUIRE_FALSE(parsed.has_value());
    return error.code;
}

bool listenBypassOf(TestEngine& e, const std::string& plugin = "pl1")
{
    return e.state().at("plugins").at(plugin).at("listenBypass").get<bool>();
}

bool savedBypassOf(TestEngine& e, const std::string& plugin = "pl1")
{
    return e.state().at("plugins").at(plugin).at("bypass").get<bool>();
}

/// Segundo cliente conectado al mismo motor (otro `clientId`).
struct SecondClient
{
    explicit SecondClient(TestEngine& e, const std::string& name = "ws220-b")
    {
        EngineClient::Options options;
        options.port = e.started.port;
        options.token = e.discovery->token;
        options.name = name;
        REQUIRE(client.connect(options));
    }

    Result call(const Command& command)
    {
        const auto id = client.sendCommand(command);
        const auto result = client.waitForResult(id);
        REQUIRE(result.has_value());
        return *result;
    }

    EngineClient client;
};

/// Espera (hasta `timeout`) a que `plugin` deje de escucharse; devuelve lo que tardó o nullopt.
std::optional<std::chrono::milliseconds> waitUntilReleased(TestEngine& e, const std::string& plugin,
                                                           std::chrono::milliseconds timeout)
{
    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start < timeout)
    {
        if (!listenBypassOf(e, plugin))
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
        std::this_thread::sleep_for(20ms);
    }
    return std::nullopt;
}
} // namespace

// --- codec y SHOW ------------------------------------------------------------------------------------------------

TEST_CASE("ws220a codec: plugin.listenBypass parses, rejects incomplete messages and round-trips", "[ws220a][codec]")
{
    const auto on =
        parseAs<PluginListenBypass>(R"({"type":"plugin.listenBypass","id":1,"data":{"pluginId":"pl2","on":true}})");
    CHECK(on.pluginId == PluginId{2});
    CHECK(on.on);
    CHECK_FALSE(
        parseAs<PluginListenBypass>(R"({"type":"plugin.listenBypass","id":1,"data":{"pluginId":"pl2","on":false}})")
            .on);
    CHECK(parseFails(R"({"type":"plugin.listenBypass","id":1,"data":{"on":true}})") == ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"plugin.listenBypass","id":1,"data":{"pluginId":"pl2"}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"plugin.listenBypass","id":1,"data":{"pluginId":"pl2","on":1}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"plugin.listenBypass","id":1,"data":{"pluginId":"x","on":true}})") ==
          ErrorCode::ProtocolBadMessage);

    const auto text = serialize(ClientMessage{CommandEnvelope{7, PluginListenBypass{PluginId{3}, true}}});
    const auto again = parseAs<PluginListenBypass>(text);
    CHECK(again.pluginId == PluginId{3});
    CHECK(again.on);
    CHECK(std::string(commandType(Command{PluginListenBypass{}})) == "plugin.listenBypass");
}

TEST_CASE("ws220a show: plugin.listenBypass is not locked by SHOW", "[ws220a][show]")
{
    CHECK_FALSE(isLockedByShowMode(PluginListenBypass{PluginId{1}, true}));
    CHECK_FALSE(isLockedByShowMode(PluginListenBypass{PluginId{1}, false}));
    CHECK_FALSE(isLockedByShowMode(PluginBypass{PluginId{1}, true})); // y plugin.bypass sigue igual
}

// --- estado, sesion y snapshots (a-CA2) --------------------------------------------------------------------------

TEST_CASE("ws220a engine: on and off publish the state and a delta, bypass and the session stay untouched",
          "[ws220a][engine]")
{
    TestEngine e(routingSession());
    const auto full = json::parse(e.client.lastStateFull()->state);
    for (const auto& item : full.at("plugins").items()) // siempre presente, false por defecto
        CHECK(item.value().at("listenBypass") == false);

    std::vector<ServerMessage> seen;
    const auto on = e.call(PluginListenBypass{PluginId{1}, true}, &seen);
    REQUIRE(on.ok);
    CHECK(json::parse(on.data).at("leaseMs") == 2000);
    const Delta* delta = nullptr;
    for (const auto& message : seen)
        if (const auto* d = std::get_if<Delta>(&message))
            if (findOp(*d, "/plugins/pl1/listenBypass"))
                delta = d;
    REQUIRE(delta != nullptr);
    CHECK(json::parse(findOp(*delta, "/plugins/pl1/listenBypass")->value) == true);
    CHECK(delta->cause->requestId == on.requestId);
    CHECK(findOp(*delta, "/plugins/pl1/bypass") == nullptr);
    auto state = e.state();
    CHECK(state.at("plugins").at("pl1").at("listenBypass") == true);
    CHECK(state.at("plugins").at("pl2").at("listenBypass") == false);
    CHECK(state.at("plugins").at("pl1").at("bypass") == false); // el guardado no cambia
    CHECK(state.at("session").at("dirty") == false);            // estado de ejecucion: no ensucia

    // Repetir (la renovacion) no publica nada nuevo en ese camino.
    seen.clear();
    REQUIRE(e.call(PluginListenBypass{PluginId{1}, true}, &seen).ok);
    for (const auto& message : seen)
        if (const auto* d = std::get_if<Delta>(&message))
            CHECK(findOp(*d, "/plugins/pl1/listenBypass") == nullptr);
    CHECK(e.state().at("session").at("dirty") == false);

    seen.clear();
    REQUIRE(e.call(PluginListenBypass{PluginId{1}, false}, &seen).ok);
    CHECK_FALSE(listenBypassOf(e));
    bool sawOff = false;
    for (const auto& message : seen)
        if (const auto* d = std::get_if<Delta>(&message))
            if (const auto* op = findOp(*d, "/plugins/pl1/listenBypass"))
                sawOff = json::parse(op->value) == false;
    CHECK(sawOff);
    CHECK_FALSE(savedBypassOf(e));
}

TEST_CASE("ws220a engine: the session file and snapshots do not carry it and recall does not release it",
          "[ws220a][engine][session]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(PluginListenBypass{PluginId{1}, true}).ok);
    REQUIRE(e.call(SnapshotSave{"con escucha"}).ok);
    const auto file = (e.dataDir.path / "out.wstage").string();
    REQUIRE(e.call(SessionSave{file}).ok);
    {
        std::ifstream in(file, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK_FALSE(text.empty());
        CHECK(text.find("listen") == std::string::npos);
    }
    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    CHECK(listenBypassOf(e)); // recall no la quita
    CHECK_FALSE(savedBypassOf(e));
    const auto state = e.state();
    for (const auto& snapshot : state.at("snapshots").items())
        CHECK(snapshot.value().dump().find("listen") == std::string::npos);
}

// --- a-CA5 · SHOW, PANIC, ya en bypass, errores -------------------------------------------------------------------

TEST_CASE("ws220a engine: SHOW and PANIC accept the order and an already bypassed plugin keeps its bypass",
          "[ws220a][engine][show]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(ShowSet{true}).ok);
    CHECK(e.call(PluginListenBypass{PluginId{1}, true}).ok);
    CHECK(listenBypassOf(e));
    CHECK(e.call(PluginListenBypass{PluginId{1}, false}).ok);
    REQUIRE(e.call(ShowSet{false}).ok);
    REQUIRE(e.call(PanicSet{true}).ok);
    CHECK(e.call(PluginListenBypass{PluginId{2}, true}).ok);
    CHECK(listenBypassOf(e, "pl2"));
    REQUIRE(e.call(PanicSet{false}).ok);
    REQUIRE(e.call(PluginListenBypass{PluginId{2}, false}).ok);

    // Ya en bypass: se acepta y soltar lo deja como estaba.
    REQUIRE(e.call(PluginBypass{PluginId{1}, true}).ok);
    CHECK(e.call(PluginListenBypass{PluginId{1}, true}).ok);
    CHECK(listenBypassOf(e));
    CHECK(savedBypassOf(e));
    CHECK(e.call(PluginListenBypass{PluginId{1}, false}).ok);
    CHECK_FALSE(listenBypassOf(e));
    CHECK(savedBypassOf(e));
}

TEST_CASE("ws220a engine: an unknown plugin is notFound.node and changes nothing", "[ws220a][engine][errors]")
{
    TestEngine e(routingSession());
    CHECK(errorCodeOf(e.call(PluginListenBypass{PluginId{99}, true})) == "notFound.node");
    CHECK(errorCodeOf(e.call(PluginListenBypass{PluginId{99}, false})) == "notFound.node");
    const auto state = e.state(); // WS-256: en una variable (con el temporal, el bucle recorría un json destruido)
    REQUIRE_FALSE(state.at("plugins").empty());
    for (const auto& item : state.at("plugins").items())
        CHECK(item.value().at("listenBypass") == false);
    // sin audio (el procesador nulo): ok y solo estado
    CHECK(e.call(PluginListenBypass{PluginId{1}, true}).ok);
    CHECK(listenBypassOf(e));
}

// --- a-CA3 · dos clientes, caducidad, caida -----------------------------------------------------------------------

TEST_CASE("ws220a engine: two clients hold the same plugin and each releases only its own", "[ws220a][engine][holds]")
{
    TestEngine e(routingSession());
    SecondClient b(e);
    REQUIRE(e.call(PluginListenBypass{PluginId{1}, true}).ok); // A
    REQUIRE(b.call(PluginListenBypass{PluginId{1}, true}).ok); // B
    REQUIRE(e.call(PluginListenBypass{PluginId{1}, false}).ok);
    CHECK(listenBypassOf(e));                                   // B la sigue manteniendo
    REQUIRE(e.call(PluginListenBypass{PluginId{1}, false}).ok); // A otra vez, sin tenerla: nada cambia
    CHECK(listenBypassOf(e));
    REQUIRE(b.call(PluginListenBypass{PluginId{1}, false}).ok);
    CHECK_FALSE(listenBypassOf(e));
}

TEST_CASE("ws220a engine: an unrenewed hold expires after 2 s with a warning notice", "[ws220a][engine][expiry]")
{
    TestEngine e(routingSession());
    const auto label = e.state().at("plugins").at("pl1").at("label").get<std::string>();
    REQUIRE(e.call(PluginListenBypass{PluginId{1}, true}).ok);
    const auto start = std::chrono::steady_clock::now();
    bool sawNotice = false;
    bool sawDelta = false;
    while (std::chrono::steady_clock::now() - start < 3500ms && !(sawNotice && sawDelta))
    {
        const auto message = e.client.receive(100ms);
        if (!message)
            continue;
        if (const auto* notice = std::get_if<Notice>(&*message))
        {
            if (notice->code == "plugin.listenExpired")
            {
                sawNotice = true;
                CHECK(notice->level == NoticeLevel::Warning);
                CHECK(notice->message.find(label) != std::string::npos); // etiqueta visible, no el id
            }
        }
        else if (const auto* delta = std::get_if<Delta>(&*message))
            if (const auto* op = findOp(*delta, "/plugins/pl1/listenBypass"))
                sawDelta = json::parse(op->value) == false;
    }
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    CHECK(sawNotice);
    CHECK(sawDelta);
    CHECK(elapsed >= 1900ms);
    CHECK(elapsed <= 3200ms);
    CHECK_FALSE(listenBypassOf(e));
    CHECK_FALSE(savedBypassOf(e));
}

TEST_CASE("ws220a engine: renewing every 500 ms keeps the hold alive past the lease", "[ws220a][engine][expiry]")
{
    TestEngine e(routingSession());
    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start < 2600ms)
    {
        REQUIRE(e.call(PluginListenBypass{PluginId{1}, true}).ok);
        std::this_thread::sleep_for(std::chrono::milliseconds(kInputListenRenewMs));
    }
    CHECK(listenBypassOf(e));
    CHECK(e.call(PluginListenBypass{PluginId{1}, false}).ok);
    CHECK_FALSE(listenBypassOf(e));
}

TEST_CASE("ws220a engine: a client that closes its socket releases its holds at once and others keep theirs",
          "[ws220a][engine][disconnect]")
{
    TestEngine e(routingSession());
    {
        SecondClient b(e);
        REQUIRE(b.call(PluginListenBypass{PluginId{1}, true}).ok);
        REQUIRE(b.call(PluginListenBypass{PluginId{2}, true}).ok);
        REQUIRE(e.call(PluginListenBypass{PluginId{2}, true}).ok); // A mantiene pl2 tambien
        CHECK(listenBypassOf(e, "pl1"));
        b.client.close();
    }
    const auto released = waitUntilReleased(e, "pl1", 1500ms);
    REQUIRE(released.has_value());
    CHECK(*released <= 1100ms);
    CHECK(listenBypassOf(e, "pl2")); // la de A sigue
}

TEST_CASE("ws220a engine: a renewal still in the backlog after a main stall does not let the hold expire",
          "[ws220a][engine][expiry][backlog]")
{
    // Muchos canales: cada `state.get` serializa un documento grande y 200 de ellos no caben en kPumpCommandBudgetMs.
    SessionModel session = routingSession();
    const ChannelModel base = session.channels[1];
    for (std::uint32_t id = 6; id < 90; ++id)
    {
        ChannelModel channel = base;
        channel.id = ChannelId{id};
        channel.name = "Extra " + std::to_string(id);
        channel.sends.clear();
        session.channels.push_back(channel);
    }
    session.nextId.ch = 90;
    TestEngine e(session);
    REQUIRE(e.call(PluginListenBypass{PluginId{1}, true}).ok);

    e.pumper.reset();                    // main se para: el test hace de main con pump() a mano
    std::this_thread::sleep_for(2300ms); // mas que el lease: sin renovar caducaria
    std::set<std::uint64_t> pendingIds;
    for (int i = 0; i < 200; ++i)
        pendingIds.insert(e.client.sendCommand(StateGet{}));
    const auto renewal = e.client.sendCommand(PluginListenBypass{PluginId{1}, true});
    std::this_thread::sleep_for(300ms); // las 201 ordenes llegan al servidor

    bool expiredNotice = false;
    bool renewalAnswered = false;
    std::size_t answeredBefore = 0;
    const auto drain = [&](bool first)
    {
        while (const auto message = e.client.receive(1ms))
        {
            if (const auto* notice = std::get_if<Notice>(&*message))
                expiredNotice = expiredNotice || notice->code == "plugin.listenExpired";
            else if (const auto* result = std::get_if<Result>(&*message))
            {
                if (result->requestId == renewal)
                    renewalAnswered = true;
                else if (first)
                    ++answeredBefore;
            }
        }
    };
    e.engine->pump(); // una sola vuelta: despacha lo que cabe en el presupuesto y deja el resto (con la renovacion)
    drain(true);
    REQUIRE_FALSE(renewalAnswered); // hay backlog: la renovacion es la ultima
    CHECK(answeredBefore > 0);
    CHECK(answeredBefore < pendingIds.size());
    CHECK_FALSE(expiredNotice); // sin la correccion, esta vuelta caducaba a quien ya habia renovado

    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (!renewalAnswered && std::chrono::steady_clock::now() < deadline)
    {
        e.engine->pump();
        drain(false);
    }
    REQUIRE(renewalAnswered);
    CHECK_FALSE(expiredNotice);
    e.pumper = std::make_unique<PumpThread>([&e] { e.engine->pump(); });
    CHECK(listenBypassOf(e));
}

// --- a-CA4 · ciclo de vida ---------------------------------------------------------------------------------------

TEST_CASE("ws220a engine: plugin.remove, plugin.move and channel.remove release the holds",
          "[ws220a][engine][lifecycle]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(PluginListenBypass{PluginId{1}, true}).ok);
    REQUIRE(e.call(PluginListenBypass{PluginId{2}, true}).ok);

    REQUIRE(e.call(PluginRemove{PluginId{1}}).ok);
    CHECK_FALSE(e.state().at("plugins").contains("pl1"));
    CHECK(listenBypassOf(e, "pl2")); // la de otro plugin sigue

    REQUIRE(e.call(PluginMove{PluginId{2}, ChannelId{2}, 0}).ok);
    CHECK_FALSE(listenBypassOf(e, "pl2")); // cambiar de canal la suelta

    REQUIRE(e.call(PluginListenBypass{PluginId{2}, true}).ok);
    REQUIRE(e.call(ChannelRemove{ChannelId{2}}).ok);
    CHECK_FALSE(e.state().at("plugins").contains("pl2"));
    // Nada caduca despues: no hay aviso de una retencion que ya no existe.
    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start < 2500ms)
        if (const auto message = e.client.receive(100ms))
            if (const auto* notice = std::get_if<Notice>(&*message))
                CHECK(notice->code != "plugin.listenExpired");
}

TEST_CASE("ws220a engine: session.load and session.new release the holds", "[ws220a][engine][lifecycle]")
{
    TestEngine e(routingSession());
    const auto file = (e.dataDir.path / "load.wstage").string();
    REQUIRE(e.call(SessionSave{file}).ok);
    REQUIRE(e.call(PluginListenBypass{PluginId{1}, true}).ok);
    REQUIRE(e.call(SessionLoad{file}).ok);
    CHECK_FALSE(listenBypassOf(e));

    REQUIRE(e.call(PluginListenBypass{PluginId{1}, true}).ok);
    REQUIRE(e.call(SessionNew{}).ok);
    const auto state = e.state(); // WS-256: en una variable (con el temporal, el bucle recorría un json destruido)
    for (const auto& item : state.at("plugins").items())
        CHECK(item.value().at("listenBypass") == false);
    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start < 2500ms)
        if (const auto message = e.client.receive(100ms))
            if (const auto* notice = std::get_if<Notice>(&*message))
                CHECK(notice->code != "plugin.listenExpired");
}

// --- a-CA6 · extremo a extremo con audio simulado -----------------------------------------------------------------

namespace
{
/// Motor real con el dispositivo simulado en modo manual (el test hace de hilo de audio) y el TestPlugin a -12 dB en
/// ch1 (ch2 sin plugins). Entradas: el seno de 110 Hz a -18 dBFS del simulado.
struct AudioRig
{
    struct Holder
    {
        std::atomic<audio_detail::SimulatedAudioEngine*> sim{nullptr};
    };

    AudioRig()
    {
        SessionModel session = routingSession();
        session.audio.sampleRate = 48000.0;
        session.audio.bufferSize = 64;
        session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
        session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
        PluginModel plugin;
        plugin.id = PluginId{1};
        plugin.ref = test::testPluginDescription().ref;
        plugin.label = plugin.ref.name;
        session.snapshots.clear();
        session.channels.resize(2);
        for (auto& channel : session.channels)
        {
            channel.sends.clear();
            channel.chain.clear();
        }
        session.channels[0].in = {1};
        session.channels[0].out = {1};
        session.channels[1].in = {2};
        session.channels[1].out = {2};
        session.channels[0].chain = {PluginId{1}};
        session.plugins = {plugin};
        session.nextId.pl = 2;
        const auto holder = holder_;
        engine = std::make_unique<TestEngine>(
            session,
            [holder](EngineOptions& options)
            {
                options.audio = EngineAudioMode::Device;
                options.audioEngineFactory = [holder]
                {
                    audio_detail::SimulatedAudioOptions simulated;
                    simulated.realtime = false;
                    auto sim = std::make_unique<audio_detail::SimulatedAudioEngine>(simulated);
                    holder->sim = sim.get();
                    return sim;
                };
                options.pluginFormats = []
                {
                    std::vector<std::unique_ptr<PluginFormat>> formats;
                    formats.push_back(
                        std::make_unique<test::TestPluginFormat>(PluginFormatId::Vst3, test::TestPlugin::Options{}));
                    return formats;
                };
            },
            [](const std::filesystem::path& dataDir)
            {
                scan_detail::CatalogImpl catalog(dataDir / "plugins");
                REQUIRE(catalog.load());
                const auto file = dataDir / "fake-plugins" / "WS TestPlugin.vst3";
                std::filesystem::create_directories(file.parent_path());
                std::ofstream(file) << "ws220";
                catalog.store(file, scan_detail::fileSignature(file), {test::testPluginDescription()});
                REQUIRE(catalog.save());
            });
        // El dispositivo abre en el hilo de dispositivos: el test entrega bloques hasta que el simulado los acepta.
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (auto* sim = holder_->sim.load(); sim != nullptr && sim->renderBlocks(1) == 1)
                break;
            std::this_thread::sleep_for(5ms);
        }
        REQUIRE(holder_->sim.load() != nullptr);
        while (std::chrono::steady_clock::now() < deadline &&
               engine->state().at("plugins").at("pl1").at("instance") != "ready")
            std::this_thread::sleep_for(20ms);
        REQUIRE(engine->state().at("plugins").at("pl1").at("instance") == "ready");
        REQUIRE(engine->call(ParamSet{PluginId{1}, ParamId{1001}, 48.0f / 72.0f})
                    .ok); // -12 dB (el rango del TestPlugin es -60..+12)
    }

    /// RMS de la salida fisica `channel` (desde 1) tras dejar pasar la rampa de 5 ms y los cambios pendientes.
    double rms(int channel)
    {
        auto* sim = holder_->sim.load();
        renderAtLeast(*sim, 60);
        sim->startCapture(4096);
        renderAtLeast(*sim, 120); // 120 bloques de 64 muestras cubren las 4 096 grabadas
        const auto samples = sim->captured(channel);
        REQUIRE(samples.size() >= 4000);
        double sum = 0.0;
        for (const float v : samples)
            sum += static_cast<double>(v) * v;
        return std::sqrt(sum / static_cast<double>(samples.size()));
    }

    static void renderAtLeast(audio_detail::SimulatedAudioEngine& sim, std::uint64_t blocks)
    {
        std::uint64_t done = 0;
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (done < blocks && std::chrono::steady_clock::now() < deadline)
        {
            const auto n = sim.renderBlocks(static_cast<int>(blocks - done));
            done += n;
            if (n == 0)
                std::this_thread::sleep_for(2ms); // dispositivo reabriendo
        }
        REQUIRE(done >= blocks);
    }

    audio_detail::ScopedJuceRuntime juce; // primero: el ultimo en destruirse
    std::shared_ptr<Holder> holder_ = std::make_shared<Holder>();
    std::unique_ptr<TestEngine> engine;
};
} // namespace

TEST_CASE("ws220a engine: the order reaches the audio, the saved bypass is untouched and an unrenewed hold returns",
          "[ws220a][engine][audio]")
{
    AudioRig rig;
    auto& e = *rig.engine;
    const double chain1 = rig.rms(1);
    const double chain2 = rig.rms(2);
    REQUIRE(chain1 > 0.0);
    REQUIRE(chain2 > 0.05); // ch2 sin plugins: el seno de -18 dBFS (rms ~0,089)

    // La preparacion (ParamSet) ensucia la sesion: se guarda antes de pulsar para demostrar que la orden no la ensucia.
    REQUIRE(e.call(SessionSave{(e.dataDir.path / "audio.wstage").string()}).ok);
    REQUIRE(e.state().at("session").at("dirty") == false);
    REQUIRE(e.call(PluginListenBypass{PluginId{1}, true}).ok);
    const double dry1 = rig.rms(1);
    CHECK(dry1 > 3.0 * chain1);                               // el plugin bajaba 12 dB (x3,98): suena la entrada
    CHECK(rig.rms(2) == Catch::Approx(chain2).epsilon(0.05)); // ch2 intacto
    CHECK_FALSE(savedBypassOf(e));
    CHECK(e.state().at("session").at("dirty") == false);

    // Soltar: vuelve al plugin.
    REQUIRE(e.call(PluginListenBypass{PluginId{1}, false}).ok);
    CHECK(rig.rms(1) == Catch::Approx(chain1).epsilon(0.1));

    // Sin renovar: a los 2 s el motor la suelta y el nivel vuelve sin que nadie lo pida.
    REQUIRE(e.call(PluginListenBypass{PluginId{1}, true}).ok);
    REQUIRE(rig.rms(1) > 3.0 * chain1);
    std::this_thread::sleep_for(2500ms);
    CHECK_FALSE(listenBypassOf(e));
    CHECK(rig.rms(1) == Catch::Approx(chain1).epsilon(0.1));
    CHECK_FALSE(savedBypassOf(e));
    CHECK(e.state().at("session").at("dirty") == false); // antes, durante y despues
}
