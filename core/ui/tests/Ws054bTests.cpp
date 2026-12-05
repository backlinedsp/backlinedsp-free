// WS-054 (b): la pantalla I/O muestra la medida real de loopback del motor. Proyeccion de `engine.audio.loopback` (sin
// red) y ProtocolRackSource contra el motor real con el dispositivo simulado y su cable salida -> entrada (sin
// hardware, sin ventanas, sin entrada simulada). Nombres de TEST_CASE solo ASCII (ctest/Windows).

#include "Ws060aFixtures.h"
#include "Ws060aSupport.h"
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <cmath>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using json = nlohmann::json;
using backlinedsp::ws060a::fixture;

namespace
{
constexpr double kRate = 48000.0;

LoopbackResult projectLoopback(const json& loopback)
{
    auto doc = fixture();
    doc["engine"]["audio"]["loopback"] = loopback;
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{10, doc.dump()}));
    const auto projected = mirror.project(kReferenceLimits);
    return projectRackState(projected, {}).io.loopback;
}

/// Motor real (audio simulado con cable) + ProtocolRackSource conectado. El hilo del test hace de main del motor.
struct CableRig
{
    explicit CableRig(audio_detail::SimulatedLoopback cable)
    {
        auto session = ws060a::simulatedSession();
        const auto file = dataDir.path / "ws054b.wstage";
        REQUIRE(saveSessionFile(file, session, false).ok);

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = ws060a::nextPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = std::filesystem::path{};
        options.audio = EngineAudioMode::Device; // lo que hace applyLaunch() con --audio=simulated-loopback
        options.audioEngineFactory = [cable]
        {
            audio_detail::SimulatedAudioOptions simulated;
            simulated.loopback = cable;
            return audio_detail::createSimulatedAudioEngine(simulated);
        };
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
        source.connect("127.0.0.1", started.port, discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
        REQUIRE(waitFor([&] { return source.state().io.engine == EngineState::Running; }));
    }

    ~CableRig()
    {
        source.disconnect();
        engine->stop();
        engine.reset();
    }

    CableRig(const CableRig&) = delete;
    CableRig& operator=(const CableRig&) = delete;

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = std::chrono::seconds(10))
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline)
        {
            engine->pump();
            juce.runFor(1);
            clock += 0.01;
            source.update(clock);
            if (done())
                return true;
        }
        return false;
    }

    [[nodiscard]] LoopbackPhase phase() const
    {
        return source.state().io.loopback.phase;
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el ultimo en destruirse
    testing::DataDirGuard dataDir;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    ProtocolRackSource source;
    double clock = 0.0;
};

audio_detail::SimulatedLoopback cable(int extraDelay)
{
    audio_detail::SimulatedLoopback c;
    c.enabled = true;
    c.output = 1;
    c.input = 1;
    c.extraDelaySamples = extraDelay;
    return c;
}
} // namespace

TEST_CASE("ws054b proj: engine.audio.loopback done se proyecta con las tres cifras", "[ws054b][projection][io]")
{
    const auto r = projectLoopback(json{{"phase", "done"},
                                        {"id", 3},
                                        {"output", 2},
                                        {"input", 4},
                                        {"latencySamples", 254},
                                        {"latencyMs", 5.29},
                                        {"reportedMs", 4.0},
                                        {"hostAddedSamples", 62},
                                        {"confidenceDb", 38.5},
                                        {"error", nullptr}});
    CHECK(r.phase == LoopbackPhase::Done);
    CHECK(r.latencySamples == 254);
    CHECK(r.latencyMs == Catch::Approx(5.29f));
    CHECK(r.reportedMs == Catch::Approx(4.0f));
    CHECK(r.hostAddedSamples == 62);
    CHECK(r.confidenceDb == Catch::Approx(38.5f));
    CHECK(r.output == 2);
    CHECK(r.input == 4);
    CHECK(r.detailed);
    CHECK(r.error.empty());
    const auto rows = loopbackBreakdown(r, kRate);
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].second == "5,3 ms (254 muestras)");
    CHECK(rows[1].second == "4,0 ms");
    CHECK(rows[2].second == "1,3 ms (62 muestras)");
}

TEST_CASE("ws054b proj: measuring, noSignal e idle con motivo se proyectan; los null quedan a cero",
          "[ws054b][projection][io]")
{
    auto r = projectLoopback(json{{"phase", "measuring"},
                                  {"id", 1},
                                  {"output", 1},
                                  {"input", 1},
                                  {"latencySamples", nullptr},
                                  {"latencyMs", nullptr},
                                  {"error", nullptr}});
    CHECK(r.phase == LoopbackPhase::Measuring);
    CHECK(r.latencySamples == 0);
    CHECK(r.latencyMs == 0.0f);
    CHECK(loopbackText(r, kRate) == "Midiendo...");
    CHECK(loopbackBreakdown(r, kRate).empty());

    r = projectLoopback(json{{"phase", "noSignal"}, {"id", 2}, {"output", 3}, {"input", 5}, {"error", nullptr}});
    CHECK(r.phase == LoopbackPhase::NoSignal);
    CHECK(loopbackText(r, kRate) == "Sin se\xC3\xB1"
                                    "al: conecta un cable de la salida 3 a la entrada 5");

    r = projectLoopback(json{{"phase", "idle"}, {"id", 2}, {"error", "medida cancelada"}});
    CHECK(r.phase == LoopbackPhase::Idle);
    CHECK(r.error == "medida cancelada");
    CHECK(loopbackText(r, kRate) == "Medida cancelada");

    // Fases que un motor mas nuevo podria publicar: reposo con su motivo.
    r = projectLoopback(json{{"phase", "cancelled"}});
    CHECK(r.phase == LoopbackPhase::Idle);
    CHECK_FALSE(r.error.empty());
    r = projectLoopback(json{{"phase", "failed"}, {"error", "dispositivo perdido"}});
    CHECK(r.phase == LoopbackPhase::Idle);
    CHECK(r.error == "dispositivo perdido");

    // Un motor sin el campo (o sin audio) deja la pantalla en reposo.
    auto doc = fixture();
    doc["engine"]["audio"].erase("loopback");
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{10, doc.dump()}));
    CHECK(projectRackState(mirror.project(kReferenceLimits), {}).io.loopback == LoopbackResult{});
}

TEST_CASE("ws054b sim: la medida llega a la pantalla I/O con la latencia del cable y el desglose",
          "[ws054b][protocol][io]")
{
    CableRig rig(cable(37));
    REQUIRE(rig.phase() == LoopbackPhase::Idle);
    REQUIRE(rig.source.startLoopback() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.phase() != LoopbackPhase::Idle; }));
    REQUIRE(rig.waitFor([&] { return rig.phase() != LoopbackPhase::Measuring; }));
    const auto& r = rig.source.state().io.loopback;
    INFO(loopbackText(r, kRate));
    REQUIRE(r.phase == LoopbackPhase::Done);
    CHECK(r.detailed);
    // Vuelta = 2 buffers (64) + 37 sin declarar; el driver informa los 2 buffers, el host "anade" los 37.
    CHECK(std::abs(r.latencySamples - (128 + 37)) <= 1);
    CHECK(std::abs(r.hostAddedSamples - 37) <= 1);
    CHECK(r.reportedMs == Catch::Approx(128.0 * 1000.0 / kRate).margin(0.05));
    CHECK(r.output == 1);
    CHECK(r.input == 1);
    CHECK(r.confidenceDb > 6.0f);
    CHECK(loopbackBreakdown(r, kRate).size() == 3);
}

TEST_CASE("ws054b sim: sin cable la pantalla dice a que entrada y salida conectar", "[ws054b][protocol][io]")
{
    audio_detail::SimulatedLoopback none; // sin cable
    CableRig rig(none);
    REQUIRE(rig.source.startLoopback() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.phase() == LoopbackPhase::NoSignal; }, std::chrono::seconds(15)));
    const auto text = loopbackText(rig.source.state().io.loopback, kRate);
    CHECK(text == "Sin se\xC3\xB1"
                  "al: conecta un cable de la salida 1 a la entrada 1");
}

TEST_CASE("ws054b sim: cancelar vuelve a reposo con el motivo y se puede medir de nuevo", "[ws054b][protocol][io]")
{
    CableRig rig(cable(0));
    REQUIRE(rig.source.cancelLoopback() == CommandResult::Ok); // sin medida: el motor lo acepta y no hace nada
    REQUIRE(rig.source.startLoopback() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.phase() == LoopbackPhase::Measuring; }));
    REQUIRE(rig.source.cancelLoopback() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.phase() == LoopbackPhase::Idle; }));
    CHECK(rig.source.state().io.loopback.error == "medida cancelada");
    CHECK(loopbackText(rig.source.state().io.loopback, kRate) == "Medida cancelada");
    // Y se puede volver a medir.
    REQUIRE(rig.source.startLoopback() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.phase() == LoopbackPhase::Done; }));
    CHECK(std::abs(rig.source.state().io.loopback.hostAddedSamples) <= 1);
}

TEST_CASE("ws054b sim: en modo SHOW la medida esta bloqueada y cancelar sigue disponible", "[ws054b][protocol][io]")
{
    CableRig rig(cable(0));
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    CHECK(rig.source.startLoopback() == CommandResult::Locked);
    CHECK(rig.source.cancelLoopback() == CommandResult::Ok);
    rig.waitFor([] { return false; }, std::chrono::milliseconds(200));
    CHECK(rig.phase() == LoopbackPhase::Idle); // el motor no recibio ninguna medida
    // El motor tambien lo rechaza si el comando llega por otra via: un show.locked en el resultado.
    CHECK(loopbackShowText().find("SHOW") != std::string::npos);
}
