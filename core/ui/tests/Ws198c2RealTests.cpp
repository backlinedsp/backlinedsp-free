// WS-198 (c2): los avisos V1–V4 y «Reiniciar el motor» contra el motor REAL EN PROCESO (carpeta de datos temporal,
// puertos propios, audio SIMULADO, `uiRelaunch = Off`, vigilante de procesos FALSO y sin lanzador). SEGURIDAD: no se
// lanza `backlinedsp-free.exe`, ni un `--engine`, ni ningún proceso; el lanzador de «Reiniciar el motor» es una función
// inyectada que sólo cuenta. Sin ventanas, sin entrada simulada, sin dispositivo de audio real. Nombres de caso sólo
// ASCII.

#include "AlertsProbe.h"
#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/UiSupervision.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/EngineProcess.h"
#include "backlinedsp/ui/EngineRestart.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <iostream>
#include <mutex>
#include <random>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

SessionModel liveSession()
{
    auto session = routingSession();
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    return session;
}

/// Vigilante de procesos FALSO: sólo devuelve las muertes que la prueba declara.
struct FakeWatchState
{
    std::mutex mutex;
    std::vector<ProcessExit> pending;
    void die(std::int64_t pid, std::uint32_t code)
    {
        std::lock_guard lock(mutex);
        pending.push_back({pid, code});
    }
};

class FakeWatch final : public ProcessWatch
{
public:
    explicit FakeWatch(std::shared_ptr<FakeWatchState> state) : state_(std::move(state))
    {
    }
    bool watch(std::int64_t) override
    {
        return true;
    }
    std::vector<ProcessExit> poll() override
    {
        std::lock_guard lock(state_->mutex);
        return std::exchange(state_->pending, {});
    }

private:
    std::shared_ptr<FakeWatchState> state_;
};

struct Rig
{
    explicit Rig(EngineRole role = EngineRole::Engine)
        : engine(liveSession(),
                 [&](EngineOptions& options)
                 {
                     options.firstPort = nextPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                     options.autosave = false;
                     options.audio = EngineAudioMode::Device;
                     options.audioEngineFactory = [] { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
                     options.role = role;
                     options.uiRelaunch = UiRelaunchMode::Off; // WS-198: jamás On en una prueba
                     options.processWatchFactory = [state = watch] { return std::make_unique<FakeWatch>(state); };
                     // sin `uiLauncherFactory`: nada puede abrir la aplicación
                 })
    {
        FontRegistry::instance().ensureLoaded();
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    }

    ~Rig()
    {
        source.disconnect();
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 15000ms)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                       if (shell)
                           shell->refresh(juce::Time::getMillisecondCounter());
                   },
                   timeout)
            .ok;
    }

    /// Una «interfaz» que cae: se conecta como `desktop` con un pid inventado, cierra el socket sin `bye` y su proceso
    /// (falso) muere con un fallo rápido.
    void dropAnotherUi(std::int64_t pid)
    {
        EngineClient::Options options;
        options.port = engine.started.port;
        options.token = engine.discovery->token;
        options.kind = ClientKind::DesktopUi;
        options.name = "ws198c2 interfaz que cae";
        options.processId = static_cast<std::uint32_t>(pid);
        EngineClient other;
        REQUIRE(other.connect(options));
        std::this_thread::sleep_for(100ms);
        other.close(); // sin `bye`
        watch->die(pid, 0xC0000409u);
    }

    void makeShell(const std::string& appVersion)
    {
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(source, o);
        shell->setSize(1366, 768);
        shell->setInputsProvider([this] { return ShellInputs{source.state().connection, source.hasState(), {}}; });
        shell->engineClockText = [](std::int64_t) { return std::string("19:53"); };
        SettingsInfo info;
        info.appVersion = appVersion;
        info.engineVersion = source.engineVersion();
        shell->setSettingsInfo(info);
    }

    std::shared_ptr<FakeWatchState> watch = std::make_shared<FakeWatchState>();
    TestEngine engine;
    ProtocolRackSource source;
    std::unique_ptr<AppShell> shell;
    double clock = 0.0;
};
} // namespace

TEST_CASE("ws198c2 real: engine.role and engine.uiLoss reach the source, and welcome.engineVersion too",
          "[ws198c2][real]")
{
    for (const auto role : {EngineRole::Engine, EngineRole::Headless})
    {
        Rig rig(role);
        const auto expected = role == EngineRole::Engine ? "engine" : "headless";
        CHECK(rig.source.state().lifecycle.role == expected);
        CHECK_FALSE(rig.source.state().lifecycle.uiLoss.has_value());
        CHECK(rig.source.engineVersion() == "0.0.1");

        rig.dropAnotherUi(7001);
        REQUIRE(rig.waitFor([&] { return rig.source.state().lifecycle.uiLoss.has_value(); }));
        const auto loss = *rig.source.state().lifecycle.uiLoss;
        std::cout << "[08] ws198c2 real: rol=" << rig.source.state().lifecycle.role << " uiLoss id=" << loss.id
                  << " causa=" << loss.cause << " relaunches=" << loss.relaunches << " gaveUp=" << loss.gaveUp
                  << " wallTime=" << loss.wallTimeMs << "\n";
        CHECK(loss.id == 1);
        CHECK(loss.cause == "crash");
        CHECK(loss.relaunches == 0); // Off: se registra, no se relanza
        CHECK_FALSE(loss.gaveUp);
        const auto nowMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
                .count();
        CHECK(loss.wallTimeMs > nowMs - 60'000);
        CHECK(loss.wallTimeMs <= nowMs + 1000);
    }
}

TEST_CASE("ws198c2 real: V1 shows once in the shell with the real engine, and V4 only if the versions differ",
          "[ws198c2][real]")
{
    {
        Rig rig;
        rig.makeShell("0.0.1"); // la versión del motor de prueba: iguales
        REQUIRE(rig.waitFor([&] { return rig.source.hasState(); }));
        rig.shell->refresh(juce::Time::getMillisecondCounter());
        CHECK(alertsprobe::AlertsProbe(*rig.shell).count() == 0);
        rig.dropAnotherUi(7002);
        REQUIRE(rig.waitFor([&] { return alertsprobe::AlertsProbe(*rig.shell).count() == 1; }));
        CHECK(alertsprobe::AlertsProbe(*rig.shell).queue().items()[0].text ==
              "La interfaz se cerró de forma inesperada a las 19:53. El audio no se cortó.");
        // Más vueltas: sigue siendo uno solo.
        for (int i = 0; i < 20; ++i)
        {
            rig.source.update(rig.clock += 0.05);
            rig.shell->refresh(juce::Time::getMillisecondCounter());
        }
        CHECK(alertsprobe::AlertsProbe(*rig.shell).count() == 1);
    }
    {
        Rig rig;
        rig.makeShell("0.0.2"); // distinta de la del motor de prueba (0.0.1)
        REQUIRE(rig.waitFor([&] { return alertsprobe::AlertsProbe(*rig.shell).count() == 1; }));
        CHECK(alertsprobe::AlertsProbe(*rig.shell).queue().items()[0].text ==
              "El motor en marcha es la 0.0.1 y esta aplicación la 0.0.2.");
        CHECK(alertsprobe::AlertsProbe(*rig.shell).actionButton(0) != nullptr);
    }
}

TEST_CASE("ws198c2 real: the V4 button asks, shuts the real engine down without blocking the window and calls the "
          "injected launcher once",
          "[ws198c2][real][restart]")
{
    Rig rig;
    rig.makeShell("0.0.2");
    REQUIRE(rig.waitFor([&] { return alertsprobe::AlertsProbe(*rig.shell).count() == 1; }));
    int launches = 0;
    rig.shell->restartOptions.waitReconnect =
        1500ms; // el motor nuevo no existe (lanzador inyectado): acaba con el aviso de fallo
    rig.shell->makeRestartSteps = [&]
    {
        RestartSteps steps;
        steps.requestShutdown = []
        { return requestEngineShutdown(true, false); }; // el real, contra el motor en proceso
        // El motor en proceso no se apaga de verdad: el «lock» se da por libre en cuanto aceptó `engine.shutdown`.
        steps.lockHeld = [&] { return !rig.engine.engine->shutdownRequested(); };
        steps.launch = [&](std::string&)
        {
            ++launches; // INYECTADO: no lanza nada
            return true;
        };
        return steps;
    };
    alertsprobe::AlertsProbe notices(*rig.shell);
    notices.actionButton(0)->onClick(); // primer toque: sólo pide confirmación
    CHECK(launches == 0);
    CHECK_FALSE(rig.engine.engine->shutdownRequested());
    CHECK(notices.queue().items()[0].text == "Reiniciar el motor corta el audio unos segundos.");

    const auto begin = std::chrono::steady_clock::now();
    notices.actionButton(0)->onClick(); // confirma: vuelve al instante, el cierre se pide en otro hilo
    CHECK(std::chrono::steady_clock::now() - begin < 500ms);
    CHECK(notices.queue().items()[0].text == "Reiniciando el motor…");
    REQUIRE(rig.waitFor([&] { return launches == 1; }));
    CHECK(rig.engine.engine->shutdownRequested()); // el cierre real llegó al motor
    CHECK_FALSE(rig.shell->noticeVisible());

    // El motor termina y la fuente queda reconectando (sin lanzar nada: no hay otro motor).
    rig.engine.pumper.reset();
    rig.engine.engine->stop();
    REQUIRE(rig.waitFor([&] { return rig.source.state().connection != ConnectionStatus::Connected; }));
    CHECK(rig.source.state().connection == ConnectionStatus::Reconnecting);
    // Como el motor nuevo no aparece, a los 1,5 s (acortados de 8) el aviso pasa a persistente de fallo.
    REQUIRE(rig.waitFor(
        [&] { return notices.queue().items()[0].text.find("no ha vuelto a arrancar") != std::string::npos; }));
    std::cout << "[08] ws198c2 real: tras el reinicio la fuente queda en Reconnecting; lanzador inyectado llamado "
              << launches << " vez; el aviso final: " << notices.queue().items()[0].text << "\n";
    CHECK(launches == 1);
}

TEST_CASE("ws198c2 restart: every failure stops before launching anything", "[ws198c2][restart]")
{
    int launches = 0;
    const auto launcher = [&](std::string&)
    {
        ++launches;
        return true;
    };
    RestartOptions fast;
    fast.waitLock = 100ms;
    fast.poll = 5ms;

    RestartSteps steps;
    steps.lockHeld = [] { return false; };
    steps.launch = launcher;
    for (const auto reply : {ShutdownReply::NoEngine, ShutdownReply::Failed, ShutdownReply::Kept})
    {
        steps.requestShutdown = [reply] { return reply; };
        const auto report = restartEngine(steps, fast);
        CHECK(report.outcome == RestartOutcome::ShutdownFailed);
        CHECK_FALSE(describeRestartFailure(report).empty());
    }
    CHECK(launches == 0);

    steps.requestShutdown = [] { return ShutdownReply::Stopped; };
    steps.lockHeld = [] { return true; }; // no termina a tiempo
    const auto stuck = restartEngine(steps, fast);
    CHECK(stuck.outcome == RestartOutcome::StillRunning);
    CHECK(launches == 0);

    steps.lockHeld = [] { return false; };
    steps.launch = [](std::string& error)
    {
        error = "no hay ejecutable";
        return false;
    };
    const auto failed = restartEngine(steps, fast);
    CHECK(failed.outcome == RestartOutcome::LaunchFailed);
    CHECK(describeRestartFailure(failed) == "no hay ejecutable");

    steps.launch = launcher;
    const auto ok = restartEngine(steps, fast);
    CHECK(ok.outcome == RestartOutcome::Restarted);
    CHECK(describeRestartFailure(ok).empty());
    CHECK(launches == 1);
}
