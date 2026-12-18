#pragma once

// WS-060 (a): banco de pruebas de la UI sobre el motor real con audio simulado, en el propio proceso. El hilo del test
// hace de main del motor y de hilo de mensajes de JUCE (como EngineRunner en la app): bombea el motor y la fuente
// mientras espera. Sin hardware, sin ventanas y sin entrada simulada: el dispositivo es "BacklineDSP Simulated I/O".

#include "TestTmp.h" // WS-366
#include "Ws025Support.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <functional>
#include <random>
#include <thread>

namespace backlinedsp::ws060a
{
inline std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

/// Sesión de prueba: la del fixture de ADR-0004 con el dispositivo simulado como dispositivo de la sesión.
inline SessionModel simulatedSession()
{
    auto session = testing::routingSession();
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    return session;
}

/// Motor real (audio simulado) + ProtocolRackSource conectado. `openError` no vacío hace que el dispositivo simulado
/// falle al abrir con ese texto desde el arranque (el motor publica el fallo real); `sim->failNextOpens()` lo cambia.
/// WS-196: `simOptions` configura el dispositivo simulado (por defecto 8 entradas y 8 salidas; 2x2 = el de la Volt 2).
struct SimRig
{
    explicit SimRig(const std::string& openError = {}, const std::function<void(SessionModel&)>& tweak = {},
                    audio_detail::SimulatedAudioOptions simOptions = {},
                    const std::function<void(EngineOptions&)>& extraOptions = {})
    {
        auto session = simulatedSession();
        if (tweak)
            tweak(session); // WS-148: sesiones guardadas con listas «raras»
        const auto file = dataDir.path / "ws060a.wstage";
        REQUIRE(saveSessionFile(file, session, false).ok);

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = nextPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = std::filesystem::path{}; // sin estáticos
        // Lo que hace applyLaunch() con `--engine --audio=simulated`.
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = [this, openError, simOptions]() -> std::unique_ptr<AudioEngine>
        {
            auto created = std::make_unique<audio_detail::SimulatedAudioEngine>(simOptions);
            if (!openError.empty())
                created->failNextOpens(openError);
            sim = created.get();
            return created;
        };
        if (extraOptions)
            extraOptions(options); // WS-163 (c): p. ej. el escáner falso con una carpeta temporal
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());

        source.setOutcomeListener([this](const ui::CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.connect("127.0.0.1", started.port, discovery->token);
        REQUIRE(
            waitFor([&] { return source.hasState() && source.state().connection == ui::ConnectionStatus::Connected; }));
    }

    ~SimRig()
    {
        source.disconnect();
        client.close();
        engine->stop();
        engine.reset();
    }

    SimRig(const SimRig&) = delete;
    SimRig& operator=(const SimRig&) = delete;

    void pumpOnce()
    {
        engine->pump();
        juce.runFor(1);
        clock += 0.01;
        source.update(clock);
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = std::chrono::seconds(8))
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline)
        {
            pumpOnce();
            if (done())
                return true;
        }
        return false;
    }

    const ui::CommandOutcome* outcomeOf(const std::string& type) const
    {
        for (auto it = outcomes.rbegin(); it != outcomes.rend(); ++it)
            if (it->type == type)
                return &*it;
        return nullptr;
    }

    [[nodiscard]] bool running() const
    {
        return source.state().io.engine == EngineState::Running;
    }

    /// Documento de estado crudo (`state.get` por un cliente propio, para comparar con la proyección).
    nlohmann::json rawState()
    {
        if (!clientConnected)
        {
            EngineClient::Options clientOptions;
            clientOptions.port = started.port;
            clientOptions.token = discovery->token;
            std::atomic<bool> done{false};
            std::thread connector(
                [&]
                {
                    clientConnected = client.connect(clientOptions, std::chrono::seconds(5));
                    done = true;
                });
            while (!done)
                pumpOnce();
            connector.join();
            REQUIRE(clientConnected);
        }
        const auto id = client.sendCommand(StateGet{});
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        nlohmann::json doc;
        while (std::chrono::steady_clock::now() < deadline)
        {
            pumpOnce();
            while (auto message = client.receive(std::chrono::milliseconds(0)))
            {
                if (const auto* full = std::get_if<StateFull>(&*message))
                    doc = nlohmann::json::parse(full->state);
                if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                    return doc;
            }
        }
        FAIL("state.get sin respuesta");
        return doc;
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el último en destruirse
    testing::DataDirGuard dataDir;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    EngineClient client;
    bool clientConnected = false;
    std::atomic<audio_detail::SimulatedAudioEngine*> sim{nullptr};
    ui::ProtocolRackSource source;
    double clock = 0.0;
    std::vector<ui::CommandOutcome> outcomes;
};

/// Par entrada/salida del dispositivo simulado tal como lo describe `audio.describeDevice`.
inline AudioDeviceDescription simulatedPair()
{
    AudioDeviceDescription d;
    d.backend = std::string(audio_detail::kSimulatedBackend);
    d.inputDevice = std::string(audio_detail::kSimulatedDevice);
    d.outputDevice = std::string(audio_detail::kSimulatedDevice);
    d.inputNames = {"In 1", "In 2"};
    d.outputNames = {"Out 1", "Out 2"};
    d.sampleRates = {48000.0};
    d.bufferSizes = {64};
    d.defaultSampleRate = 48000.0;
    d.defaultBufferSize = 64;
    return d;
}
} // namespace backlinedsp::ws060a
