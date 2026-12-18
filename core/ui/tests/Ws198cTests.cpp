// WS-198 (c1): la interfaz declara su pid, sabe de quién es el motor al salir y deja el motivo de una caída en logs/.
// Sin ventanas, sin entrada simulada, sin dispositivos de audio y sin lanzar jamás la aplicación: el único proceso que
// se crea es el canario de consola (`backlinedsp-terminate-canary`); el motor es el real EN PROCESO, sin dispositivo de
// audio, con carpeta de datos temporal y puertos propios (>= 9600). Nombres de TEST_CASE en ASCII.

#include "../../tests/support/ChildExitStatus.h"
#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/EngineExit.h"
#include "backlinedsp/ui/EngineOwnership.h"
#include "backlinedsp/ui/EngineProcess.h"
#include "backlinedsp/ui/UiCrashHandler.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace fs = std::filesystem;

namespace
{
std::uint16_t ws198cPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

std::string slurp(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}
} // namespace

// --- c1-CA2: tabla de propiedad y de cierre ------------------------------------------------------------------------

TEST_CASE("ws198c ownership: launched by us is own; adopted engine role is own; headless or no role is foreign",
          "[ws198][ownership]")
{
    using O = EngineOwnership;
    CHECK(decideOwnership(true, std::nullopt) == O::OwnLaunched);
    CHECK(decideOwnership(true, std::string("engine")) == O::OwnLaunched);
    CHECK(decideOwnership(true, std::string("headless")) == O::OwnLaunched); // lo lance yo: el rol da igual
    CHECK(decideOwnership(false, std::string("engine")) == O::OwnAdopted);
    CHECK(decideOwnership(false, std::string("headless")) == O::Foreign);
    CHECK(decideOwnership(false, std::nullopt) == O::Foreign);          // motor anterior a WS-198
    CHECK(decideOwnership(false, std::string("")) == O::Foreign);       // rol vacio
    CHECK(decideOwnership(false, std::string("Engine")) == O::Foreign); // exacto: ni mayusculas
    CHECK(decideOwnership(false, std::string("otro")) == O::Foreign);
}

TEST_CASE("ws198c ownership: planExit covers every ownership and reply", "[ws198][ownership]")
{
    using O = EngineOwnership;
    using R = ShutdownReply;
    using P = ExitPlan;
    // Lanzado por nosotros: se espera al hijo y, si no sale, se mata por su handle; con Kept se deja.
    CHECK(planExit(O::OwnLaunched, R::Stopped) == P::WaitThenKill);
    CHECK(planExit(O::OwnLaunched, R::Kept) == P::Leave);
    CHECK(planExit(O::OwnLaunched, R::NoEngine) == P::WaitThenKill);
    CHECK(planExit(O::OwnLaunched, R::Failed) == P::WaitThenKill);
    // Adoptado: sólo se espera al lock tras un cierre aceptado; nunca se mata.
    CHECK(planExit(O::OwnAdopted, R::Stopped) == P::WaitForLock);
    CHECK(planExit(O::OwnAdopted, R::Kept) == P::Leave);
    CHECK(planExit(O::OwnAdopted, R::NoEngine) == P::Leave);
    CHECK(planExit(O::OwnAdopted, R::Failed) == P::Leave);
    // Ajeno: nunca se toca, conteste lo que conteste.
    for (const auto reply : {R::Stopped, R::Kept, R::NoEngine, R::Failed})
        CHECK(planExit(O::Foreign, reply) == P::Leave);
    // Sólo un motor propio recibe `engine.shutdown`.
    CHECK(shouldRequestShutdown(O::OwnLaunched));
    CHECK(shouldRequestShutdown(O::OwnAdopted));
    CHECK_FALSE(shouldRequestShutdown(O::Foreign));
    // Nunca se mata a quien no es hijo nuestro.
    for (const auto reply : {R::Stopped, R::Kept, R::NoEngine, R::Failed})
        CHECK(planExit(O::OwnAdopted, reply) != P::WaitThenKill);
}

// --- c1-CA1: argumentos del motor ----------------------------------------------------------------------------------

TEST_CASE("ws198c launch: arguments carry --ui-pid and, without relaunch, --ui-relaunch=off", "[ws198][launch]")
{
    const auto on = engineLaunchArguments({}, true, 4242);
    REQUIRE(on.size() == 2);
    CHECK(on[0] == "--engine"); // ws198-guard: sin proceso (sólo compara argumentos)
    CHECK(on[1] == "--ui-pid=4242");

    const auto off = engineLaunchArguments("C:/datos/sesion.wstage", false, 4242);
    REQUIRE(off.size() == 4);
    CHECK(off[0] == "--engine"); // ws198-guard: sin proceso (sólo compara argumentos)
    CHECK(off[1] == "--ui-pid=4242");
    CHECK(off[2] == "--ui-relaunch=off");
    CHECK(off[3] == "--session=C:/datos/sesion.wstage");

    CHECK(currentProcessId() > 0);
}

// --- c1-CA3: secuencia de cierre contra el motor real en proceso ----------------------------------------------------

namespace
{
/// Motor real en proceso con un rol dado. Sin lanzador ni vigilante de interfaz: `uiRelaunch` queda en Off, nunca On.
struct ExitRig
{
    explicit ExitRig(EngineRole role)
        : engine(routingSession(),
                 [&](EngineOptions& options)
                 {
                     options.firstPort = ws198cPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                     options.autosave = false;
                     options.role = role;
                     options.uiRelaunch = UiRelaunchMode::Off; // WS-198: jamas On en una prueba
                 })
    {
    }

    ProtocolRackSource& add()
    {
        sources.push_back(std::make_unique<ProtocolRackSource>());
        auto& source = *sources.back();
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        const auto connected =
            waitUntil([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; },
                      [&] { source.update(0.0); }, 15000ms, "la fuente conectada");
        REQUIRE(connected.ok);
        return source;
    }

    /// El motor contesta a un `state.get` (sigue vivo y atendiendo).
    bool answers()
    {
        const auto id = engine.client.sendCommand(StateGet{});
        return engine.client.waitForResult(id, nullptr, 2000ms).has_value();
    }

    bool stopRequested()
    {
        return waitUntil([&] { return engine.engine->shutdownRequested(); }, [] {}, 3000ms, "engine.shutdown").ok;
    }

    TestEngine engine;
    std::vector<std::unique_ptr<ProtocolRackSource>> sources;
};

ExitOptions fastExit()
{
    ExitOptions options;
    options.waitChild = 300ms;
    options.waitLock = 300ms;
    return options;
}
} // namespace

TEST_CASE("ws198c exit: with two UIs the first closing says bye and gets Kept, the last one stops the engine",
          "[ws198][exit][real]")
{
    ExitRig rig(EngineRole::Engine);
    auto& first = rig.add();
    auto& second = rig.add();
    REQUIRE(currentEngineOwnership(false) ==
            EngineOwnership::OwnAdopted); // engine.json del motor en proceso: rol engine

    EngineProcess never; // esta prueba no lanza ningun proceso
    const auto one = closeEngineOnExit(first, never, currentEngineOwnership(false), fastExit());
    CHECK(one.ownership == EngineOwnership::OwnAdopted);
    CHECK(one.shutdownRequested);
    CHECK(one.reply == ShutdownReply::Kept);
    CHECK(one.plan == ExitPlan::Leave);
    std::this_thread::sleep_for(500ms);
    CHECK_FALSE(rig.engine.engine->shutdownRequested());
    CHECK(rig.answers()); // el motor sigue contestando

    const auto two = closeEngineOnExit(second, never, currentEngineOwnership(false), fastExit());
    CHECK(two.reply == ShutdownReply::Stopped);
    CHECK(two.plan == ExitPlan::WaitForLock);
    CHECK(rig.stopRequested());
}

TEST_CASE("ws198c exit: a headless engine only gets the bye and keeps running", "[ws198][exit][real]")
{
    ExitRig rig(EngineRole::Headless);
    auto& only = rig.add();
    REQUIRE(currentEngineOwnership(false) == EngineOwnership::Foreign); // engine.json: rol headless

    EngineProcess never;
    const auto report = closeEngineOnExit(only, never, currentEngineOwnership(false), fastExit());
    CHECK(report.ownership == EngineOwnership::Foreign);
    CHECK_FALSE(report.shutdownRequested);
    CHECK(report.plan == ExitPlan::Leave);
    std::this_thread::sleep_for(500ms);
    CHECK_FALSE(rig.engine.engine->shutdownRequested());
    CHECK(rig.answers());
}

TEST_CASE("ws198c exit: one UI alone on an engine of the app stops it", "[ws198][exit][real]")
{
    ExitRig rig(EngineRole::Engine);
    auto& only = rig.add();
    EngineProcess never;
    const auto report = closeEngineOnExit(only, never, currentEngineOwnership(false), fastExit());
    CHECK(report.reply == ShutdownReply::Stopped);
    CHECK(rig.stopRequested());
}

// --- c1-CA4: canario del manejador de terminate ---------------------------------------------------------------------

// WerSetFlags puede fallar o no existir: la interfaz lo anota y sigue (nunca aborta ni lanza).
TEST_CASE("ws198c crash: WER NO_UI keeps the existing flags and survives failures", "[ws198][crash][wer]")
{
    unsigned long applied = 0;
    // bien: conserva los flags previos (4 y 16) y añade NO_UI (32)
    CHECK(applyWerNoUi(
              [](unsigned long* flags)
              {
                  *flags = 4 | 16;
                  return 0L;
              },
              [&](unsigned long flags)
              {
                  applied = flags;
                  return 0L;
              }) == 0);
    CHECK(applied == (4u | 16u | 32u));
    CHECK(lastWerResult() == 0);

    // WerSetFlags devuelve un error (HRESULT negativo): se devuelve y se anota, sin lanzar
    CHECK(applyWerNoUi({}, [](unsigned long) { return -2147467259L; }) == -2147467259L);
    CHECK(lastWerResult() == -2147467259L);

    // WerSetFlags no existe en este sistema
    CHECK(applyWerNoUi({}, {}) != 0);
    CHECK(lastWerResult() != 0);

    // WerGetFlags falla: se parte de 0 y se aplica NO_UI igualmente
    applied = 0;
    CHECK(applyWerNoUi([](unsigned long*) { return -1L; },
                       [&](unsigned long flags)
                       {
                           applied = flags;
                           return 0L;
                       }) == 0);
    CHECK(applied == 32u);

    // una excepción dentro de WerSetFlags no escapa
    CHECK_NOTHROW(applyWerNoUi({}, [](unsigned long) -> long { throw std::runtime_error("boom"); }));
    CHECK(lastWerResult() != 0);
}

TEST_CASE("ws198c crash: file name is ui-crash-<date>.txt", "[ws198][crash]")
{
    CHECK(uiCrashFileName("20261118-120000") == "ui-crash-20261118-120000.txt");
}

#if defined(WS198C_TERMINATE_CANARY_EXE)
TEST_CASE("ws198c crash: an uncaught exception leaves its reason in logs and ends with a nonzero exit code",
          "[ws198][crash][canary]")
{
    const auto dir = fs::temp_directory_path() / ("ws198c-canary-" + std::to_string(std::random_device{}()));
    fs::create_directories(dir);

#if defined(_WIN32)
    juce::StringArray args;
    args.add(juce::String(WS198C_TERMINATE_CANARY_EXE));
    args.add(juce::String(dir.generic_string()));
    juce::ChildProcess canary;
    REQUIRE(canary.start(args, 0)); // sin tuberias: el canario es de consola, sin ventana
    const bool ended = canary.waitForProcessToFinish(15000);
    if (!ended)
        canary.kill(); // por su handle; nunca por nombre
    REQUIRE(ended);
    const auto code = canary.getExitCode();
    INFO("codigo de salida del canario: " << code);
    CHECK(code != 0);
#else
    // WS-240: fuera de Windows juce::ChildProcess da 0 a un hijo muerto por una señal (ver ChildExitStatus.h). El
    // manejador de terminate acaba en std::abort(): el canario debe morir por SIGABRT, no salir con 0.
    const auto canary = backlinedsp::test::runChild({WS198C_TERMINATE_CANARY_EXE, dir.string()}, 15000ms);
    REQUIRE(canary.has_value());
    INFO("canario: " << canary->describe());
    REQUIRE(canary->finished); // si no, runChild ya lo mato por su pid; nunca por nombre
    CHECK(canary->failed());
    CHECK(canary->signal == SIGABRT);
#endif

    std::vector<fs::path> reports;
    for (const auto& entry : fs::directory_iterator(dir))
        if (entry.path().filename().string().rfind("ui-crash-", 0) == 0)
            reports.push_back(entry.path());
    REQUIRE(reports.size() == 1);
    const auto text = slurp(reports.front());
    INFO(text);
    CHECK(text.find("WS198c canary: excepcion sin capturar a proposito") != std::string::npos);
    CHECK(text.find("runtime_error") != std::string::npos);

    std::error_code ignored;
    fs::remove_all(dir, ignored);
}
#endif
