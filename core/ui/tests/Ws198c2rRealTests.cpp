// WS-198 (c2, correcciones tras la QA): el reinicio del motor contra el motor REAL EN PROCESO (carpeta de datos
// temporal, puertos propios, audio SIMULADO, `uiRelaunch = Off`, vigilante de procesos FALSO, sin lanzador). SEGURIDAD:
// no se lanza `backlinedsp-free.exe`, ni un `--engine`, ni ningún proceso; el «lanzador» es una función inyectada que
// sólo anota con qué sesión se lanzaría el motor nuevo. Sin ventanas, sin entrada simulada, sin dispositivo de audio
// real. Nombres de caso sólo ASCII.

#include "AlertsProbe.h"
#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/UiSupervision.h"
#include "backlinedsp/ui/AppRoot.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/EngineProcess.h"
#include "backlinedsp/ui/EngineRestart.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace fs = std::filesystem;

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

struct Rig
{
    Rig()
        : engine(liveSession(),
                 [&](EngineOptions& options)
                 {
                     options.firstPort = nextPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                     options.autosave = false;
                     options.audio = EngineAudioMode::Device;
                     options.audioEngineFactory = [] { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
                     options.role = EngineRole::Engine;
                     options.uiRelaunch = UiRelaunchMode::Off; // WS-198: jamás On en una prueba
                     // sin vigilante ni lanzador de interfaz: nada puede abrir la aplicación
                 })
    {
        FontRegistry::instance().ensureLoaded();
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(source, o);
        shell->setSize(1366, 768);
        shell->setInputsProvider([this] { return ShellInputs{source.state().connection, source.hasState(), {}}; });
        SettingsInfo info;
        info.appVersion = "0.0.2"; // la del motor de prueba es 0.0.1: V4
        shell->setSettingsInfo(info);
        source.setOutcomeListener([this](const CommandOutcome& outcome) { shell->showOutcome(outcome); });
        connectSource();
        info.engineVersion = source.engineVersion(); // como AppRoot, que la lee de `welcome` en cada vuelta
        shell->setSettingsInfo(info);
    }
    ~Rig()
    {
        for (auto& s : others)
            s->disconnect();
        source.disconnect();
    }

    void connectSource()
    {
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    }

    /// Otra ventana de escritorio conectada al mismo motor.
    ProtocolRackSource& addWindow()
    {
        others.push_back(std::make_unique<ProtocolRackSource>());
        auto& other = *others.back();
        other.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return other.hasState() && other.state().connection == ConnectionStatus::Connected; }));
        return other;
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 15000ms)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                       for (auto& s : others)
                           s->update(clock);
                       shell->refresh(juce::Time::getMillisecondCounter());
                   },
                   timeout)
            .ok;
    }

    bool answers()
    {
        const auto id = engine.client.sendCommand(StateGet{});
        return engine.client.waitForResult(id, nullptr, 2000ms).has_value();
    }

    /// Los pasos de PRODUCCIÓN (`makeProductionRestartSteps`: `onlyIfLastUi`, la sesión abierta, despedirse y volver a
    /// conectar) con el lanzador inyectado, que anota la sesión y no lanza nada. Lo único que se cambia: el «lock» se
    /// da por libre en cuanto el motor en proceso acepta `engine.shutdown` (el motor en proceso no se apaga de verdad).
    RestartSteps steps(bool onlyIfLastUi = true)
    {
        ProductionRestartHooks hooks;
        hooks.onlyIfLastUi = onlyIfLastUi;
        hooks.openSession = [this] { return fs::path(source.state().sessionPath); };
        hooks.disconnect = [this] { source.disconnect(); };
        hooks.reconnect = [this] { source.connect("127.0.0.1", engine.started.port, engine.discovery->token); };
        hooks.launch = [this](const fs::path& session, std::string&)
        {
            ++launches;
            launchedWith = session;
            args = engineLaunchArguments(session, true, 4242);
            return true; // INYECTADO: no lanza nada
        };
        auto s = makeProductionRestartSteps(std::move(hooks));
        s.lockHeld = [this] { return !engine.engine->shutdownRequested(); };
        return s;
    }

    std::vector<std::unique_ptr<ProtocolRackSource>> others;
    TestEngine engine;
    ProtocolRackSource source;
    std::unique_ptr<AppShell> shell;
    double clock = 0.0;
    int launches = 0;
    fs::path launchedWith;
    std::vector<std::string> args;
};

/// Una copia de la sesión de ejemplo en la carpeta de datos del motor (para abrirla con `session.load`).
fs::path writeSession(const Rig& rig, const char* name, const char* sessionName)
{
    std::ifstream in(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline", std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    auto body = text.str();
    const std::string from = "Bar La Ruta - viernes";
    if (const auto at = body.find(from); at != std::string::npos)
        body.replace(at, from.size(), sessionName);
    const auto file = rig.engine.dataDir.path / name;
    std::ofstream(file, std::ios::binary) << body;
    return file;
}

std::string slurp(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}
} // namespace

TEST_CASE("ws198c2r real: with another window on the engine the restart is refused (Kept), nothing stops and the "
          "window reconnects",
          "[ws198c2r][real][restart]")
{
    Rig rig;
    rig.addWindow(); // otra ventana de escritorio usa el motor
    alertsprobe::AlertsProbe strip(*rig.shell);
    REQUIRE(rig.waitFor([&] { return strip.count() == 1; }));
    rig.shell->makeRestartSteps = [&] { return rig.steps(); };
    strip.actionButton(0)->onClick();
    strip.actionButton(0)->onClick();
    REQUIRE(rig.waitFor([&] { return rig.shell->noticeVisible(); }));
    CHECK(rig.shell->noticeText() == "Otra ventana está usando este motor. Ciérrala y vuelve a intentarlo.");
    CHECK(rig.launches == 0);
    CHECK_FALSE(rig.engine.engine->shutdownRequested()); // el motor de la otra ventana sigue sonando
    CHECK(rig.answers());
    // Esta ventana vuelve a conectar y V4 sigue disponible.
    REQUIRE(rig.waitFor(
        [&] { return rig.source.state().connection == ConnectionStatus::Connected && rig.source.hasState(); }));
    REQUIRE(rig.waitFor([&] { return strip.count() == 1 && strip.actionButton(0) != nullptr; }));
    CHECK(strip.actionButton(0)->text() == "Reiniciar el motor");
    CHECK(rig.launches == 0);
}

TEST_CASE("ws198c2r real: with the other window gone the same restart stops the engine", "[ws198c2r][real][restart]")
{
    Rig rig;
    auto& other = rig.addWindow();
    other.disconnect(); // la otra ventana se cierra
    rig.waitFor([&] { return false; }, 500ms);
    alertsprobe::AlertsProbe strip(*rig.shell);
    REQUIRE(rig.waitFor([&] { return strip.count() == 1; }));
    rig.shell->makeRestartSteps = [&] { return rig.steps(); };
    strip.actionButton(0)->onClick();
    strip.actionButton(0)->onClick();
    REQUIRE(rig.waitFor([&] { return rig.launches == 1; }));
    CHECK(rig.engine.engine->shutdownRequested());
}

TEST_CASE("ws198c2r real: the engine restarts with the session that is OPEN, not the one it started with",
          "[ws198c2r][real][restart][session]")
{
    Rig rig;
    const auto started = rig.engine.dataDir.path / "ws025.wstage"; // la de arranque (A)
    const auto opened = writeSession(rig, "B.wstage", "Sesion B");
    const auto reply = rig.engine.call(SessionLoad{opened.string()}); // se abre B con el motor en marcha
    REQUIRE(reply.ok);
    alertsprobe::AlertsProbe strip(*rig.shell);
    REQUIRE(rig.waitFor(
        [&]
        {
            return rig.source.state().sessionPath.size() > 0 && fs::equivalent(rig.source.state().sessionPath, opened);
        }));
    REQUIRE(rig.waitFor([&] { return strip.actionOf("engine.version") != nullptr; }));
    rig.shell->makeRestartSteps = [&] { return rig.steps(); };
    // V4 y el resumen de la carga de B conviven en la lista (WS-253 a): se pulsa el botón de la fila de V4 (pide y
    // confirma).
    strip.actionOf("engine.version")->onClick();
    strip.actionOf("engine.version")->onClick();
    REQUIRE(rig.waitFor([&] { return rig.launches == 1; }));
    INFO("lanzado con: " << rig.launchedWith.string());
    CHECK(fs::equivalent(rig.launchedWith, opened));
    CHECK_FALSE(fs::equivalent(rig.launchedWith, started));
    // Los argumentos del motor nuevo llevan la sesión abierta.
    REQUIRE(rig.args.size() >= 3);
    bool hasB = false;
    for (const auto& a : rig.args)
        hasB = hasB || a == "--session=" + opened.generic_string();
    CHECK(hasB);
    CHECK(rig.args[0] == "--engine"); // ws198-guard: sin proceso (sólo se comparan los argumentos)
}

TEST_CASE("ws198c2r real: the open session is saved before the engine stops, so no change is lost",
          "[ws198c2r][real][restart][session]")
{
    Rig rig;
    const auto opened = writeSession(rig, "B.wstage", "Sesion B");
    REQUIRE(rig.engine.call(SessionLoad{opened.string()}).ok);
    REQUIRE(rig.engine.call(ChannelSet{ChannelId{1}, {}, {}, std::string("Voz renombrada para el reinicio")})
                .ok); // la ensucia
    REQUIRE(rig.waitFor([&] { return rig.source.state().sessionDirty; }));
    CHECK(slurp(opened).find("Voz renombrada para el reinicio") == std::string::npos); // aún no está en el archivo
    alertsprobe::AlertsProbe strip(*rig.shell);
    REQUIRE(rig.waitFor([&] { return strip.count() >= 1; }));
    rig.shell->makeRestartSteps = [&] { return rig.steps(); };
    rig.shell->noticePanel().hide();
    // El reinicio sigue (se puede guardar) y el cierre del motor guarda la sesión abierta.
    const auto result = restartEngine(rig.steps(), {});
    CHECK(result.outcome == RestartOutcome::Restarted);
    CHECK(rig.launches == 1);
    CHECK(slurp(opened).find("Voz renombrada para el reinicio") != std::string::npos); // guardada antes de parar
    CHECK(fs::equivalent(rig.launchedWith, opened));
}

// Rojo documentado: con `onlyIfLastUi = false` (lo que hacía el reinicio antes de la corrección) el motor de la OTRA
// ventana se para. Oculto (`[.]`): se ejecuta a mano con `"[ws198c2r-red]"` y FALLA a propósito en su última
// comprobación.
TEST_CASE("ws198c2r red: onlyIfLastUi=false stops the engine another window is using (the old behaviour)",
          "[.][ws198c2r-red]")
{
    Rig rig;
    rig.addWindow();
    alertsprobe::AlertsProbe strip(*rig.shell);
    REQUIRE(rig.waitFor([&] { return strip.count() == 1; }));
    rig.shell->makeRestartSteps = [&] { return rig.steps(false); };
    strip.actionButton(0)->onClick();
    strip.actionButton(0)->onClick();
    rig.waitFor([&] { return rig.launches == 1 || rig.engine.engine->shutdownRequested(); }, 5000ms);
    CHECK_FALSE(rig.engine.engine->shutdownRequested()); // ROJO: con false el motor ya se pidió parar
}

// ---- segunda pasada de la QA: el cableado real de `AppRoot::restartSteps`, la ruta vacía, el guardado que falla y la
// carrera del `bye` sin pausa. Mismas garantías de seguridad que arriba (motor en proceso, lanzador inyectado).
// ------------------------------------------------------------------------------------------------------------------

namespace
{
/// El `AppRoot` REAL (sin `start()`: ni ventana ni proceso) con el lanzador inyectado, conectado al motor en proceso de
/// `rig` por `engine.json` (la carpeta de datos temporal del `DataDirGuard`).
struct RootRig
{
    explicit RootRig(Rig& rigRef) : rig(rigRef)
    {
        rig.source.disconnect(); // la ventana de la prueba no cuenta como «otra ventana»: sólo queda la del AppRoot
        AppRootOptions options;
        options.restartLauncherForTests = [this](const fs::path& session, std::string&)
        {
            ++launches;
            launchedWith = session;
            args = engineLaunchArguments(session, true, 4242);
            return true; // INYECTADO: no lanza nada
        };
        root = std::make_unique<AppRoot>(std::move(options), [] {});
        root->source().connectToDiscovered();
        REQUIRE(waitFor(
            [&]
            { return root->source().hasState() && root->source().state().connection == ConnectionStatus::Connected; }));
    }
    ~RootRig()
    {
        root->source().disconnect();
    }
    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 15000ms)
    {
        return backlinedsp::testing::waitUntil(done, [&] { root->source().update(clock += 0.01); }, timeout).ok;
    }
    RestartSteps steps()
    {
        auto s = root->restartSteps();
        // El motor en proceso no suelta su «lock»: se da por libre en cuanto acepta `engine.shutdown`.
        s.lockHeld = [this] { return !rig.engine.engine->shutdownRequested(); };
        return s;
    }
    Rig& rig;
    std::unique_ptr<AppRoot> root;
    double clock = 0.0;
    int launches = 0;
    fs::path launchedWith;
    std::vector<std::string> args;
};
} // namespace

TEST_CASE("ws198c2r real: the real AppRoot restart steps reopen the OPEN session with the injected launcher",
          "[ws198c2r][real][restart][wiring]")
{
    Rig rig;
    const auto opened = writeSession(rig, "B.wstage", "Sesion B");
    REQUIRE(rig.engine.call(SessionLoad{opened.string()}).ok);
    RootRig app(rig);
    REQUIRE(app.waitFor(
        [&]
        {
            return !app.root->source().state().sessionPath.empty() &&
                   fs::equivalent(app.root->source().state().sessionPath, opened);
        }));
    const auto result = restartEngine(app.steps(), {});
    CHECK(result.outcome == RestartOutcome::Restarted);
    CHECK(app.launches == 1);
    CHECK(fs::equivalent(app.launchedWith, opened)); // la abierta, no la de arranque
    CHECK(rig.engine.engine->shutdownRequested());
    bool hasSession = false;
    for (const auto& a : app.args)
        hasSession = hasSession || a == "--session=" + opened.generic_string();
    CHECK(hasSession);
}

TEST_CASE("ws198c2r real: an unnamed clean session restarts with no --session (the new engine opens an empty one)",
          "[ws198c2r][real][restart][wiring]")
{
    Rig rig;
    REQUIRE(rig.engine.call(SessionNew{}).ok); // sesión nueva: sin ruta y sin cambios
    RootRig app(rig);
    REQUIRE(app.waitFor(
        [&] { return app.root->source().state().sessionPath.empty() && !app.root->source().state().sessionDirty; }));
    CHECK_FALSE(app.root->source().state().sessionDirty);
    const auto result = restartEngine(app.steps(), {});
    CHECK(result.outcome == RestartOutcome::Restarted); // limpia: se permite
    CHECK(app.launches == 1);
    CHECK(app.launchedWith.empty()); // el lanzador recibe la ruta vacía...
    for (const auto& a : app.args)   // ...y el motor nuevo arranca sin `--session=`: sesión nueva y vacía
        CHECK(a.rfind("--session=", 0) != 0);
}

TEST_CASE("ws198c2r real: a save that fails with a writable path aborts the restart and the engine keeps running",
          "[ws198c2r][real][restart][session]")
{
    Rig rig;
    const auto folder = rig.engine.dataDir.path / "carpeta";
    fs::create_directories(folder);
    const auto opened = writeSession(rig, "carpeta/C.wstage", "Sesion C");
    REQUIRE(rig.engine.call(SessionLoad{opened.string()}).ok);
    REQUIRE(rig.engine.call(ChannelSet{ChannelId{1}, {}, {}, std::string("Cambio que no se puede guardar")}).ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().sessionDirty && !rig.source.state().sessionPath.empty(); }));
    CHECK_FALSE(rig.source.state().sessionReadOnly); // la ruta ES escribible según el estado...
    // ...pero al guardar falla: la carpeta se sustituye por un archivo (no se puede crear nada dentro).
    fs::remove_all(folder);
    std::ofstream(folder) << "no soy una carpeta";
    const auto result = restartEngine(rig.steps(), {});
    CHECK(result.outcome == RestartOutcome::ShutdownFailed);
    CHECK(result.reply == ShutdownReply::Failed);
    CHECK(rig.launches == 0);
    CHECK_FALSE(rig.engine.engine->shutdownRequested()); // el motor NO se paró
    CHECK(rig.answers());
    REQUIRE(rig.waitFor(
        [&] { return rig.source.state().connection == ConnectionStatus::Connected && rig.source.hasState(); }));
}

TEST_CASE("ws198c2r real: a window that says bye and a shutdown asked right away never get a false Kept (x20)",
          "[ws198c2r][real][restart][race]")
{
    int kept = 0;
    int stopped = 0;
    for (int i = 0; i < 20; ++i)
    {
        Rig rig; // un motor en proceso nuevo cada vez (el cierre lo para)
        auto& other = rig.addWindow();
        rig.source.disconnect();                               // la ventana de la prueba también se despide
        other.disconnect();                                    // `bye` + cierre del socket...
        const auto reply = requestEngineShutdown(false, true); // ...y SIN PAUSA la petición de cierre
        kept += reply == ShutdownReply::Kept ? 1 : 0;
        stopped += reply == ShutdownReply::Stopped ? 1 : 0;
    }
    INFO("Kept falsos: " << kept << " de 20; Stopped: " << stopped);
    CHECK(kept == 0);
    CHECK(stopped == 20);
}
