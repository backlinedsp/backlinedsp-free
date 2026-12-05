// WS-054: medida de loopback por el protocolo. Codec de `audio.loopback.start`/`cancel` en los dos sentidos; motor
// completo (createEngine) con el dispositivo simulado en tiempo real y el cable salida -> entrada (lo mismo que
// `--headless --audio=simulated-loopback`): `engine.audio.loopback` pasa por `measuring` y llega a `done` con la
// latencia añadida a 0, `show.locked` en modo SHOW y `show.set on` que cancela una medida; sin audio,
// `audio.deviceFailed`. El hilo del test hace de main del motor y de hilo de mensajes de JUCE (como EngineRunner).
// Sin hardware ni ventanas. Nombres de TEST_CASE en ASCII.

#include "../support/ScopedTestThread.h"
#include "ProtocolTestSupport.h"
#include "Ws025Support.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/SessionIo.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <functional>

using namespace backlinedsp;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

namespace
{
std::optional<CommandEnvelope> parse(const std::string& text, ErrorInfo& error)
{
    const auto parsed = parseClientMessage(text, error);
    if (!parsed)
        return std::nullopt;
    if (const auto* envelope = std::get_if<CommandEnvelope>(&*parsed))
        return *envelope;
    return std::nullopt;
}

ErrorCode parseError(const std::string& text)
{
    ErrorInfo error;
    INFO(text);
    REQUIRE_FALSE(parse(text, error).has_value());
    return error.code;
}

/// Motor real con el simulado en tiempo real y el cable 1 -> 1 + cliente; el test bombea (main y JUCE).
class LoopbackEngine
{
public:
    LoopbackEngine()
    {
        SessionModel session;
        session.id = "ws054-engine-test";
        session.name = "WS-054 motor";
        session.audio.sampleRate = 48000.0;
        session.audio.bufferSize = 64;
        session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
        session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
        const auto file = dataDir.path / "ws054.wstage";
        REQUIRE(saveSessionFile(file, session, false).ok);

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
        // Lo que hace applyLaunch() con `--audio=simulated-loopback=1:1:0`.
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = []
        {
            audio_detail::SimulatedAudioOptions simulated;
            simulated.loopback = *audio_detail::parseSimulatedLoopback("simulated-loopback=1:1:0");
            return audio_detail::createSimulatedAudioEngine(simulated);
        };
        options.pluginFormats = [] { return std::vector<std::unique_ptr<PluginFormat>>{}; };
        engine = createEngine(options);
        const auto started = engine->start();
        REQUIRE(started.ok);
        const auto discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());

        EngineClient::Options clientOptions;
        clientOptions.port = started.port;
        clientOptions.token = discovery->token;
        std::atomic<bool> done{false};
        bool connected = false;
        test::ScopedTestThread connector(
            [&]
            {
                connected = client.connect(clientOptions, std::chrono::seconds(5));
                done = true;
            });
        while (!done)
            pumpOnce();
        connector.join();
        REQUIRE(connected);
    }

    ~LoopbackEngine()
    {
        client.close();
        engine->stop();
        engine.reset();
    }

    LoopbackEngine(const LoopbackEngine&) = delete;
    LoopbackEngine& operator=(const LoopbackEngine&) = delete;

    void pumpOnce()
    {
        engine->pump();
        juce.runFor(1);
        while (auto message = client.receive(std::chrono::milliseconds(0)))
            received.push_back(std::move(*message));
    }

    Result call(const Command& command)
    {
        const auto id = client.sendCommand(command);
        const auto deadline = Clock::now() + std::chrono::seconds(10);
        while (Clock::now() < deadline)
        {
            engine->pump();
            juce.runFor(1);
            while (auto message = client.receive(std::chrono::milliseconds(0)))
            {
                if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                    return *result;
                received.push_back(std::move(*message));
            }
        }
        FAIL("sin result para el comando");
        return {};
    }

    json state()
    {
        received.clear();
        call(StateGet{});
        for (auto it = received.rbegin(); it != received.rend(); ++it)
            if (const auto* full = std::get_if<StateFull>(&*it))
                return json::parse(full->state);
        FAIL("state.get no devolvio state.full");
        return {};
    }

    json waitForState(const std::function<bool(const json&)>& ready,
                      std::chrono::milliseconds timeout = std::chrono::seconds(5))
    {
        const auto deadline = Clock::now() + timeout;
        json current = state();
        while (!ready(current) && Clock::now() < deadline)
        {
            const auto until = Clock::now() + std::chrono::milliseconds(30);
            while (Clock::now() < until)
                pumpOnce();
            current = state();
        }
        return current;
    }

    [[nodiscard]] bool sawLoopbackPhase(const std::string& phase) const
    {
        for (const auto& message : received)
            if (const auto* delta = std::get_if<Delta>(&message))
                for (const auto& op : delta->ops)
                    if (op.path == "/engine/audio/loopback/phase" && op.value == "\"" + phase + "\"")
                        return true;
        return false;
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el último en destruirse
    testing::DataDirGuard dataDir;
    std::unique_ptr<Engine> engine;
    EngineClient client;
    std::vector<ServerMessage> received;
};

std::string codeOf(const Result& result)
{
    return result.error ? std::string(toString(result.error->code)) : std::string{};
}
} // namespace

TEST_CASE("ws054 codec: audio.loopback.start and cancel round-trip and reject bad values", "[ws054][protocol][codec]")
{
    ErrorInfo error;
    auto envelope =
        parse(R"({"type":"audio.loopback.start","id":4,"data":{"output":3,"input":2,"levelDb":-12.5}})", error);
    REQUIRE(envelope.has_value());
    const auto* start = std::get_if<AudioLoopbackStart>(&envelope->command);
    REQUIRE(start != nullptr);
    CHECK(start->output == 3);
    CHECK(start->input == 2);
    REQUIRE(start->levelDb.has_value());
    CHECK(*start->levelDb == Catch::Approx(-12.5f));

    // Ida y vuelta por serialize().
    const auto text = serialize(ClientMessage{*envelope});
    const auto back = parse(text, error);
    REQUIRE(back.has_value());
    const auto* again = std::get_if<AudioLoopbackStart>(&back->command);
    REQUIRE(again != nullptr);
    CHECK(again->output == 3);
    CHECK(again->input == 2);
    CHECK(again->levelDb == start->levelDb);
    CHECK(back->requestId == 4);

    // Sin datos: todo por defecto, y el serializado no inventa campos.
    envelope = parse(R"({"type":"audio.loopback.start","id":5,"data":{}})", error);
    REQUIRE(envelope.has_value());
    const auto& empty = std::get<AudioLoopbackStart>(envelope->command);
    CHECK_FALSE(empty.output.has_value());
    CHECK_FALSE(empty.input.has_value());
    CHECK_FALSE(empty.levelDb.has_value());
    CHECK(json::parse(serialize(ClientMessage{*envelope}))["data"] == json::object());

    envelope = parse(R"({"type":"audio.loopback.cancel","id":6,"data":{}})", error);
    REQUIRE(envelope.has_value());
    CHECK(std::holds_alternative<AudioLoopbackCancel>(envelope->command));
    CHECK(commandType(envelope->command) == "audio.loopback.cancel");
    const auto cancelBack = parse(serialize(ClientMessage{*envelope}), error);
    REQUIRE(cancelBack.has_value());
    CHECK(std::holds_alternative<AudioLoopbackCancel>(cancelBack->command));

    CHECK(parseError(R"({"type":"audio.loopback.start","id":7,"data":{"output":0}})") == ErrorCode::ProtocolBadMessage);
    CHECK(parseError(R"({"type":"audio.loopback.start","id":8,"data":{"input":-1}})") == ErrorCode::ProtocolBadMessage);
    CHECK(parseError(R"({"type":"audio.loopback.start","id":9,"data":{"output":"1"}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseError(R"({"type":"audio.loopback.start","id":10,"data":{"levelDb":-3}})") ==
          ErrorCode::ProtocolBadMessage); // nunca por encima de -6 dBFS
    CHECK(parseError(R"({"type":"audio.loopback.start","id":11,"data":{"levelDb":-60}})") ==
          ErrorCode::ProtocolBadMessage);
}

TEST_CASE("ws054 engine: loopback through the protocol with the simulated cable and the SHOW lock",
          "[ws054][protocol][engine]")
{
    LoopbackEngine e;
    auto s = e.waitForState([](const json& st) { return st["engine"]["audio"]["state"] == "running"; });
    REQUIRE(s["engine"]["audio"]["state"] == "running");
    CHECK(s["engine"]["audio"]["loopback"]["phase"] == "idle");

    // Modo SHOW: lanzar está bloqueado; cancelar, no.
    REQUIRE(e.call(ShowSet{true}).ok);
    auto result = e.call(AudioLoopbackStart{});
    CHECK_FALSE(result.ok);
    CHECK(codeOf(result) == "show.locked");
    result = e.call(AudioLoopbackCancel{});
    CHECK(result.ok);
    CHECK(json::parse(result.data)["cancelled"] == false);
    REQUIRE(e.call(ShowSet{false}).ok);

    e.received.clear();
    result = e.call(AudioLoopbackStart{});
    REQUIRE(result.ok);
    const auto data = json::parse(result.data);
    CHECK(data["id"] == 1);
    CHECK(data["output"] == 1);
    CHECK(data["input"] == 1);
    CHECK(e.sawLoopbackPhase("measuring")); // el delta del propio comando
    s = e.waitForState([](const json& st) { return st["engine"]["audio"]["loopback"]["phase"] != "measuring"; });
    const auto& loopback = s["engine"]["audio"]["loopback"];
    INFO(loopback.dump());
    REQUIRE(loopback["phase"] == "done");
    // Checklist v1: con el cable del simulado (sin retardo extra), lo que añade el host es 0 muestras.
    CHECK(std::abs(loopback["latencySamples"].get<int>() - 128) <= 1);
    CHECK(loopback["reportedInputSamples"] == 64);
    CHECK(loopback["reportedOutputSamples"] == 64);
    CHECK(std::abs(loopback["hostAddedSamples"].get<int>()) <= 1);
    CHECK(loopback["repetitions"] == 3);
    CHECK(loopback["error"].is_null());

    // `show.set on` con una medida en curso la cancela: ninguna señal de prueba durante un show.
    REQUIRE(e.call(AudioLoopbackStart{}).ok);
    REQUIRE(e.call(ShowSet{true}).ok);
    s = e.waitForState([](const json& st) { return st["engine"]["audio"]["loopback"]["phase"] != "measuring"; });
    CHECK(s["engine"]["audio"]["loopback"]["phase"] == "idle");
    CHECK(s["engine"]["audio"]["loopback"]["error"] == "medida cancelada");
    REQUIRE(e.call(ShowSet{false}).ok);
}

TEST_CASE("ws054 engine: without audio loopback start fails with audio.deviceFailed", "[ws054][protocol][engine]")
{
    testing::TestEngine e(testing::routingSession()); // procesador nulo: `--audio=off`
    auto result = e.call(AudioLoopbackStart{});
    CHECK_FALSE(result.ok);
    CHECK(testing::errorCodeOf(result) == "audio.deviceFailed");
    result = e.call(AudioLoopbackCancel{});
    CHECK(result.ok);
    CHECK(json::parse(result.data)["cancelled"] == false);
    CHECK_FALSE(e.state()["engine"]["audio"].contains("loopback")); // sin audio no se publica
}
