// WS-219 b2 (ADR-0018): protocolo de «Escuchar entrada». `channel.listenInput {channelId, on}`: codec, SHOW, estado
// `channels.<id>.listenInput` y su delta, retención por cliente, caducidad real a los 2 s (con renovación), caída del
// cliente (socket cerrado o latido perdido), ciclo de vida (channel.remove, session.new/load), que la sesión, los
// snapshots y session.save no la llevan, y `channel.inputNotAudible` contra un motor con audio simulado y un TestPlugin
// cuya entrada sólo va como key. Motor real en un hilo; sin hardware ni ventanas. ASCII en los nombres (ctest).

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

bool listening(TestEngine& e, const std::string& channel = "ch1")
{
    return e.state().at("channels").at(channel).at("listenInput").get<bool>();
}

/// Segundo cliente conectado al mismo motor (otro `clientId`).
struct SecondClient
{
    explicit SecondClient(TestEngine& e, const std::string& name = "ws219-b")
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

/// Espera (hasta `timeout`) a que `channel` deje de escuchar; devuelve lo que tardó o nullopt.
std::optional<std::chrono::milliseconds> waitUntilReleased(TestEngine& e, const std::string& channel,
                                                           std::chrono::milliseconds timeout)
{
    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start < timeout)
    {
        if (!listening(e, channel))
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
        std::this_thread::sleep_for(20ms);
    }
    return std::nullopt;
}
} // namespace

// --- b2-CA8 / codec ----------------------------------------------------------------------------------------------

TEST_CASE("ws219b2 codec: channel.listenInput parses and rejects incomplete messages", "[ws219b2][codec]")
{
    const auto on =
        parseAs<ChannelListenInput>(R"({"type":"channel.listenInput","id":1,"data":{"channelId":"ch2","on":true}})");
    CHECK(on.channelId == ChannelId{2});
    CHECK(on.on);
    CHECK_FALSE(
        parseAs<ChannelListenInput>(R"({"type":"channel.listenInput","id":1,"data":{"channelId":"ch2","on":false}})")
            .on);

    CHECK(parseFails(R"({"type":"channel.listenInput","id":1,"data":{"on":true}})") == ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"channel.listenInput","id":1,"data":{"channelId":"ch2"}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"channel.listenInput","id":1,"data":{"channelId":"ch2","on":1}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"channel.listenInput","id":1,"data":{"channelId":"x","on":true}})") ==
          ErrorCode::ProtocolBadMessage);

    // ida y vuelta
    const auto text = serialize(ClientMessage{CommandEnvelope{7, ChannelListenInput{ChannelId{3}, true}}});
    const auto again = parseAs<ChannelListenInput>(text);
    CHECK(again.channelId == ChannelId{3});
    CHECK(again.on);
    CHECK(std::string(commandType(Command{ChannelListenInput{}})) == "channel.listenInput");
}

TEST_CASE("ws219b2 codec: the new error code has its JSON name", "[ws219b2][codec]")
{
    CHECK(toString(ErrorCode::ChannelInputNotAudible) == "channel.inputNotAudible");
    CHECK(parseErrorCode("channel.inputNotAudible") == ErrorCode::ChannelInputNotAudible);
    CHECK(toString(ErrorCode::Internal) == "internal");
    CHECK(kInputListenLeaseMs == 2000);
    CHECK(kInputListenRenewMs == 500);
}

// --- b2-CA7 · SHOW -----------------------------------------------------------------------------------------------

TEST_CASE("ws219b2 show: channel.listenInput is not locked by SHOW", "[ws219b2][show]")
{
    CHECK_FALSE(isLockedByShowMode(ChannelListenInput{ChannelId{1}, true}));
    CHECK_FALSE(isLockedByShowMode(ChannelListenInput{ChannelId{1}, false}));
}

// --- b2-CA1 · orden y estado -------------------------------------------------------------------------------------

TEST_CASE("ws219b2 engine: on and off publish the state and a delta, and the session stays clean", "[ws219b2][engine]")
{
    TestEngine e(routingSession());
    const auto full = json::parse(e.client.lastStateFull()->state);
    for (const auto& item : full.at("channels").items()) // siempre presente, false por defecto
        CHECK(item.value().at("listenInput") == false);

    std::vector<ServerMessage> seen;
    const auto on = e.call(ChannelListenInput{ChannelId{1}, true}, &seen);
    REQUIRE(on.ok);
    CHECK(json::parse(on.data).at("leaseMs") == 2000);
    const Delta* delta = nullptr;
    for (const auto& message : seen)
        if (const auto* d = std::get_if<Delta>(&message))
            if (findOp(*d, "/channels/ch1/listenInput"))
                delta = d;
    REQUIRE(delta != nullptr);
    CHECK(json::parse(findOp(*delta, "/channels/ch1/listenInput")->value) == true);
    CHECK(delta->cause->requestId == on.requestId);
    auto state = e.state();
    CHECK(state.at("channels").at("ch1").at("listenInput") == true);
    CHECK(state.at("channels").at("ch2").at("listenInput") == false);
    CHECK(state.at("session").at("dirty") == false); // estado de ejecucion: no ensucia

    // Repetir (la renovacion) no publica nada nuevo en ese camino.
    seen.clear();
    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, true}, &seen).ok);
    for (const auto& message : seen)
        if (const auto* d = std::get_if<Delta>(&message))
            CHECK(findOp(*d, "/channels/ch1/listenInput") == nullptr);
    CHECK(e.state().at("session").at("dirty") == false);

    seen.clear();
    const auto off = e.call(ChannelListenInput{ChannelId{1}, false}, &seen);
    REQUIRE(off.ok);
    CHECK(listening(e) == false);
    bool sawOff = false;
    for (const auto& message : seen)
        if (const auto* d = std::get_if<Delta>(&message))
            if (const auto* op = findOp(*d, "/channels/ch1/listenInput"))
                sawOff = json::parse(op->value) == false;
    CHECK(sawOff);
}

TEST_CASE("ws219b2 engine: the session file and snapshots do not carry it and recall does not release it",
          "[ws219b2][engine][session]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, true}).ok);
    REQUIRE(e.call(SnapshotSave{"con escucha"}).ok);
    const auto file = (e.dataDir.path / "out.wstage").string();
    REQUIRE(e.call(SessionSave{file}).ok);
    {
        std::ifstream in(file, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK_FALSE(text.empty());
        CHECK(text.find("listenInput") == std::string::npos);
        CHECK(text.find("listen") == std::string::npos);
    }
    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    CHECK(listening(e)); // recall no la quita
    const auto state = e.state();
    for (const auto& snapshot : state.at("snapshots").items())
        CHECK(snapshot.value().dump().find("listenInput") == std::string::npos);
}

TEST_CASE("ws219b2 engine: SHOW and PANIC accept the order", "[ws219b2][engine][show]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(ShowSet{true}).ok);
    CHECK(e.call(ChannelListenInput{ChannelId{1}, true}).ok);
    CHECK(listening(e));
    CHECK(e.call(ChannelListenInput{ChannelId{1}, false}).ok);
    REQUIRE(e.call(ShowSet{false}).ok);
    REQUIRE(e.call(PanicSet{true}).ok);
    CHECK(e.call(ChannelListenInput{ChannelId{2}, true}).ok);
    CHECK(listening(e, "ch2"));
    REQUIRE(e.call(PanicSet{false}).ok);
}

// --- b2-CA5 · errores --------------------------------------------------------------------------------------------

TEST_CASE("ws219b2 engine: an unknown channel is notFound.channel and changes nothing", "[ws219b2][engine][errors]")
{
    TestEngine e(routingSession());
    CHECK(errorCodeOf(e.call(ChannelListenInput{ChannelId{99}, true})) == "notFound.channel");
    CHECK(errorCodeOf(e.call(ChannelListenInput{ChannelId{99}, false})) == "notFound.channel");
    const auto state = e.state(); // WS-256: en una variable (con el temporal, el bucle recorría un json destruido)
    REQUIRE_FALSE(state.at("channels").empty());
    for (const auto& item : state.at("channels").items())
        CHECK(item.value().at("listenInput") == false);
    // sin audio (el procesador nulo): ok y solo estado
    CHECK(e.call(ChannelListenInput{ChannelId{1}, true}).ok);
    CHECK(listening(e));
}

// --- b2-CA2 · dos clientes ---------------------------------------------------------------------------------------

TEST_CASE("ws219b2 engine: two clients hold the same channel and each releases only its own",
          "[ws219b2][engine][holds]")
{
    TestEngine e(routingSession());
    SecondClient b(e);
    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, true}).ok); // A
    REQUIRE(b.call(ChannelListenInput{ChannelId{1}, true}).ok); // B
    CHECK(listening(e));

    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, false}).ok); // A suelta
    CHECK(listening(e));                                         // B la sigue manteniendo
    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, false}).ok); // A otra vez, sin tenerla: nada cambia
    CHECK(listening(e));

    REQUIRE(b.call(ChannelListenInput{ChannelId{1}, false}).ok);
    CHECK_FALSE(listening(e));

    // Soltar sin haberla tenido nunca tampoco cambia nada
    REQUIRE(e.call(ChannelListenInput{ChannelId{2}, true}).ok);
    REQUIRE(b.call(ChannelListenInput{ChannelId{2}, false}).ok);
    CHECK(listening(e, "ch2"));
}

// --- b2-CA3 · caducidad (tiempo real, <= 3 s) ----------------------------------------------------------------------

TEST_CASE("ws219b2 engine: an unrenewed hold expires after 2 s with a warning notice", "[ws219b2][engine][expiry]")
{
    TestEngine e(routingSession());
    const std::string channelName = e.state().at("channels").at("ch1").at("name").get<std::string>();
    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, true}).ok);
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
            if (notice->code == "channel.listenExpired")
            {
                sawNotice = true;
                CHECK(notice->level == NoticeLevel::Warning);
                CHECK(notice->message.find(channelName) != std::string::npos);
            }
        }
        else if (const auto* delta = std::get_if<Delta>(&*message))
            if (const auto* op = findOp(*delta, "/channels/ch1/listenInput"))
                sawDelta = json::parse(op->value) == false;
    }
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    CHECK(sawNotice);
    CHECK(sawDelta);
    CHECK(elapsed >= 1900ms);
    CHECK(elapsed <= 3200ms);
    CHECK_FALSE(listening(e));
}

TEST_CASE("ws219b2 engine: renewing every 500 ms keeps the hold alive past the lease", "[ws219b2][engine][expiry]")
{
    TestEngine e(routingSession());
    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start < 2600ms) // mas que los 2 000 ms del lease
    {
        REQUIRE(e.call(ChannelListenInput{ChannelId{1}, true}).ok);
        std::this_thread::sleep_for(std::chrono::milliseconds(kInputListenRenewMs));
    }
    CHECK(listening(e));
    CHECK(e.call(ChannelListenInput{ChannelId{1}, false}).ok);
    CHECK_FALSE(listening(e));
}

// --- b2-CA4 · caida del cliente ----------------------------------------------------------------------------------

TEST_CASE("ws219b2 engine: a client that closes its socket releases its holds at once and others keep theirs",
          "[ws219b2][engine][disconnect]")
{
    TestEngine e(routingSession());
    {
        SecondClient b(e);
        REQUIRE(b.call(ChannelListenInput{ChannelId{1}, true}).ok);
        REQUIRE(b.call(ChannelListenInput{ChannelId{3}, true}).ok);
        REQUIRE(e.call(ChannelListenInput{ChannelId{3}, true}).ok); // A mantiene ch3 tambien
        CHECK(listening(e, "ch1"));
        b.client.close();
    }
    const auto released = waitUntilReleased(e, "ch1", 1500ms);
    REQUIRE(released.has_value());
    CHECK(*released <= 1100ms);
    CHECK(listening(e, "ch3")); // la de A sigue
}

TEST_CASE("ws219b2 engine: a client that stops pinging is dropped and releases its holds",
          "[ws219b2][engine][disconnect]")
{
    TestEngine e(routingSession());
    SecondClient b(e);
    REQUIRE(b.client.send(ClientMessage{Ping{1}})); // desde el primer ping el motor espera el latido
    REQUIRE(b.call(ChannelListenInput{ChannelId{1}, true}).ok);
    // Sin mas pings (y sin renovar): cae por tres latidos perdidos (~1 s) antes de que venza el lease de 2 s.
    const auto released = waitUntilReleased(e, "ch1", 1900ms);
    REQUIRE(released.has_value());
    CHECK(*released <= 1600ms);
}

// --- b2-CA6 · ciclo de vida --------------------------------------------------------------------------------------

TEST_CASE("ws219b2 engine: channel.remove, session.new and session.load release the holds",
          "[ws219b2][engine][lifecycle]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(ChannelListenInput{ChannelId{3}, true}).ok);
    REQUIRE(e.call(ChannelListenInput{ChannelId{2}, true}).ok);
    REQUIRE(e.call(ChannelRemove{ChannelId{3}}).ok);
    CHECK_FALSE(e.state().at("channels").contains("ch3"));
    CHECK(listening(e, "ch2")); // las de otro canal siguen

    const auto file = (e.dataDir.path / "load.wstage").string();
    REQUIRE(e.call(SessionSave{file}).ok);
    REQUIRE(e.call(SessionLoad{file}).ok);
    CHECK_FALSE(listening(e, "ch2"));

    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, true}).ok);
    REQUIRE(e.call(SessionNew{}).ok);
    const auto state = e.state();
    for (const auto& item : state.at("channels").items())
        CHECK(item.value().at("listenInput") == false);
    // Nada caduca despues: no hay aviso de una retencion que ya no existe.
    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start < 2500ms)
        if (const auto message = e.client.receive(100ms))
            if (const auto* notice = std::get_if<Notice>(&*message))
                CHECK(notice->code != "channel.listenExpired");
}

// --- b2-CA5 · channel.inputNotAudible con audio simulado -------------------------------------------------------------

TEST_CASE("ws219b2 engine: a channel whose input only goes as key answers channel.inputNotAudible",
          "[ws219b2][engine][audio]")
{
    audio_detail::ScopedJuceRuntime juce; // primero: el ultimo en destruirse
    SessionModel session = routingSession();
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    PluginModel plugin;
    plugin.id = PluginId{1};
    plugin.ref = test::testPluginDescription().ref;
    plugin.label = plugin.ref.name;
    plugin.sidechainChannels = 2; // el plugin se prepara con bus de sidechain
    session.plugins.clear();
    session.snapshots.clear();
    session.channels.resize(2);
    session.channels[0].chain = {PluginId{1}};
    session.channels[1].chain.clear();
    session.plugins = {plugin};
    session.nextId.pl = 2;

    TestEngine e(
        session,
        [](EngineOptions& options)
        {
            options.audio = EngineAudioMode::Device;
            options.audioEngineFactory = [] { return audio_detail::createSimulatedAudioEngine({}); };
            options.pluginFormats = []
            {
                test::TestPlugin::Options plugin;
                plugin.sidechain = true;
                std::vector<std::unique_ptr<PluginFormat>> formats;
                formats.push_back(std::make_unique<test::TestPluginFormat>(PluginFormatId::Vst3, plugin));
                return formats;
            };
        },
        [](const std::filesystem::path& dataDir)
        {
            scan_detail::CatalogImpl catalog(dataDir / "plugins");
            REQUIRE(catalog.load());
            const auto file = dataDir / "fake-plugins" / "WS TestPlugin.vst3";
            std::filesystem::create_directories(file.parent_path());
            std::ofstream(file) << "ws219";
            auto description = test::testPluginDescription();
            description.sidechainChannels = 2; // el catalogo dice que tiene bus de sidechain (como el plugin de prueba)
            catalog.store(file, scan_detail::fileSignature(file), {description});
            REQUIRE(catalog.save());
        });

    // Con cadena lineal la entrada llega al pre: se acepta (y ch2 sin plugins: sin cruce, tambien).
    REQUIRE(e.call(ChannelListenInput{ChannelId{2}, true}).ok);
    REQUIRE(e.call(ChannelListenInput{ChannelId{2}, false}).ok);

    // La entrada del canal pasa a ir sólo como key del plugin (la principal, desconectada) y el plugin alimenta el pre.
    const Endpoint in{EndpointKind::In, 0};
    const Endpoint pre{EndpointKind::Pre, 0};
    const Endpoint pl{EndpointKind::Plugin, 1};
    const auto connected = e.call(RoutingConnect{ChannelId{1}, in, pl, InputPort::Sidechain});
    INFO(errorCodeOf(connected));
    REQUIRE(connected.ok);
    REQUIRE(e.call(RoutingDisconnect{ChannelId{1}, in, pl, InputPort::Main}).ok);
    const auto rejected = e.call(ChannelListenInput{ChannelId{1}, true});
    CHECK_FALSE(rejected.ok);
    CHECK(errorCodeOf(rejected) == "channel.inputNotAudible");
    CHECK(rejected.error->message.find(session.channels[0].name) != std::string::npos);
    CHECK_FALSE(listening(e, "ch1")); // no cambio nada

    // Soltar siempre se puede.
    CHECK(e.call(ChannelListenInput{ChannelId{1}, false}).ok);
}

// --- correcciones de QA ---------------------------------------------------------------------------------------------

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
                std::ofstream(file) << "ws219";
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

bool isListening(AudioRig& rig, const char* channel = "ch1")
{
    return rig.engine->state().at("channels").at(channel).at("listenInput").get<bool>();
}
} // namespace

TEST_CASE("ws219b2 engine: the order reaches the audio, ch2 is untouched and an unrenewed hold returns to the chain",
          "[ws219b2][engine][audio]")
{
    AudioRig rig;
    auto& e = *rig.engine;
    const double chain1 = rig.rms(1);
    const double chain2 = rig.rms(2);
    REQUIRE(chain1 > 0.0);
    REQUIRE(chain2 > 0.05); // ch2 sin plugins: el seno de -18 dBFS (rms ~0,089)

    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, true}).ok);
    const double dry1 = rig.rms(1);
    const double dry2 = rig.rms(2);
    CHECK(dry1 > 3.0 * chain1);                         // la cadena bajaba 12 dB (x3,98): suena la entrada
    CHECK(dry2 == Catch::Approx(chain2).epsilon(0.05)); // ch2 intacto

    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, false}).ok);
    CHECK(rig.rms(1) == Catch::Approx(chain1).epsilon(0.1)); // al soltar vuelve a la cadena

    // Sin renovar: a los 2 s el motor la suelta y el canal vuelve a la cadena sin que nadie lo pida.
    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, true}).ok);
    REQUIRE(rig.rms(1) > 3.0 * chain1);
    std::this_thread::sleep_for(2500ms);
    CHECK_FALSE(isListening(rig));
    CHECK(rig.rms(1) == Catch::Approx(chain1).epsilon(0.1));
    CHECK(rig.rms(2) == Catch::Approx(chain2).epsilon(0.05));
}

TEST_CASE("ws219b2 engine: the hold survives reopening the device while renewed, and a failed change keeps it",
          "[ws219b2][engine][audio][device]")
{
    AudioRig rig;
    auto& e = *rig.engine;
    const double chain1 = rig.rms(1);
    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, true}).ok);
    REQUIRE(rig.rms(1) > 3.0 * chain1);

    // Parada y arranque del audio: audio.setDevice cierra y abre el dispositivo simulado (buffer 64 -> 128).
    AudioSetDevice change;
    change.setup = {std::string(audio_detail::kSimulatedBackend),
                    std::string(audio_detail::kSimulatedDevice),
                    std::string(audio_detail::kSimulatedDevice),
                    48000.0,
                    128,
                    {},
                    {}};
    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, true}).ok); // el cliente sigue renovando
    REQUIRE(e.call(change).ok);
    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, true}).ok);
    CHECK(isListening(rig));
    CHECK(rig.rms(1) > 3.0 * chain1); // sigue sonando la entrada tras reabrir

    // Un cambio que falla (el dispositivo anterior se restaura) tampoco la suelta mientras se renueva.
    change.setup.sampleRate = 12345.0;
    REQUIRE_FALSE(e.call(change).ok);
    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, true}).ok);
    CHECK(isListening(rig));
    CHECK(rig.rms(1) > 3.0 * chain1);

    // Sin renovar se suelta aunque el audio se haya reabierto: vuelve a la cadena.
    std::this_thread::sleep_for(2500ms);
    CHECK_FALSE(isListening(rig));
    CHECK(rig.rms(1) == Catch::Approx(chain1).epsilon(0.1));
}

// --- C1 · caducidad con renovaciones en el backlog
// --------------------------------------------------------------------

TEST_CASE("ws219b2 engine: a renewal still in the backlog after a main stall does not let the hold expire",
          "[ws219b2][engine][expiry][backlog]")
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
    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, true}).ok);

    e.pumper.reset();                    // main se para: el test hace de main con pump() a mano
    std::this_thread::sleep_for(2300ms); // mas que el lease: sin renovar caducaria
    std::set<std::uint64_t> pendingIds;
    for (int i = 0; i < 200; ++i)
        pendingIds.insert(e.client.sendCommand(StateGet{}));
    const auto renewal = e.client.sendCommand(ChannelListenInput{ChannelId{1}, true});
    std::this_thread::sleep_for(300ms); // las 201 ordenes llegan al servidor

    bool expiredNotice = false;
    bool renewalAnswered = false;
    std::size_t answeredBefore = 0;
    const auto drain = [&](bool first)
    {
        while (const auto message = e.client.receive(1ms))
        {
            if (const auto* notice = std::get_if<Notice>(&*message))
                expiredNotice = expiredNotice || notice->code == "channel.listenExpired";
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
    CHECK(listening(e));
}

// --- C2 · ping sin renovar -------------------------------------------------------------------------------------------

TEST_CASE("ws219b2 engine: a client that keeps pinging but does not renew loses the hold at 2 s with one notice",
          "[ws219b2][engine][expiry]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(ChannelListenInput{ChannelId{1}, true}).ok);
    const auto start = std::chrono::steady_clock::now();
    std::optional<std::chrono::steady_clock::time_point> released;
    int notices = 0;
    std::uint64_t seq = 0;
    while (std::chrono::steady_clock::now() - start < 3500ms)
    {
        REQUIRE(e.client.send(ClientMessage{Ping{++seq}})); // el latido vivo no renueva la escucha
        const auto until = std::chrono::steady_clock::now() + 300ms;
        while (std::chrono::steady_clock::now() < until)
        {
            const auto message = e.client.receive(50ms);
            if (!message)
                continue;
            if (const auto* notice = std::get_if<Notice>(&*message); notice && notice->code == "channel.listenExpired")
                ++notices;
            else if (const auto* delta = std::get_if<Delta>(&*message))
                if (const auto* op = findOp(*delta, "/channels/ch1/listenInput");
                    op && json::parse(op->value) == false && !released)
                    released = std::chrono::steady_clock::now();
        }
    }
    REQUIRE(released.has_value());
    const auto after = std::chrono::duration_cast<std::chrono::milliseconds>(*released - start);
    CHECK(after >= 1800ms);
    CHECK(after <= 3000ms);
    CHECK(notices == 1);
    CHECK(e.client.isOpen()); // el cliente sigue conectado: no cayo por latido
}
