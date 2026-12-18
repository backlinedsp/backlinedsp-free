// WS-198 (c1, correcciones de QA): los desenlaces de planExit EJECUTADOS de extremo a extremo con un proceso real
// inofensivo. El «motor» que el EngineProcess cree haber lanzado es el señuelo de consola `backlinedsp-ui-stub` (espera
// hasta que lo matan; tope de vida de 120 s): no abre ventana, no usa el audio ni la red. Nunca `backlinedsp-free.exe`.
// El motor con el que se habla es el real en proceso (carpeta de datos temporal, puertos 35000+, `uiRelaunch = Off`).
// Cada señuelo se mata por su handle (EngineProcess) o, si se «abandonó» a propósito, por el pid que él mismo escribió.
// Sólo Windows (comprobar si un pid vive y matarlo); en otros sistemas el archivo queda vacío.

#if defined(_WIN32) && defined(WS198_UI_STUB_EXE)

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/EngineExit.h"
#include "backlinedsp/ui/EngineOwnership.h"
#include "backlinedsp/ui/EngineProcess.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <fstream>
#include <random>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace
{
std::uint16_t exitPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

bool pidAlive(unsigned long pid)
{
    HANDLE handle = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (handle == nullptr)
        return false;
    const bool alive = WaitForSingleObject(handle, 0) == WAIT_TIMEOUT;
    CloseHandle(handle);
    return alive;
}

/// Último recurso del test para un señuelo «abandonado» (sin handle): el pid lo escribió el propio señuelo que lanzó
/// esta prueba.
void killOwnStubByPid(unsigned long pid)
{
    if (HANDLE handle = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid))
    {
        TerminateProcess(handle, 1);
        WaitForSingleObject(handle, 3000);
        CloseHandle(handle);
    }
}

/// Un «motor» de mentira: el señuelo lanzado por un EngineProcess (con `relaunchUi = false`, como toda prueba).
struct StubEngine
{
    StubEngine()
    {
        const auto report =
            fs::temp_directory_path() / ("ws198c-stub-" + std::to_string(std::random_device{}()) + ".txt");
        reportFile = report;
        setEnv("WS198_STUB_OUT", report.string()); // el hijo hereda el entorno; se quita en cuanto existe
        std::string error;
        const bool launched = process->launch(juce::File(WS198_UI_STUB_EXE), {}, error, {}, false);
        unsetEnv("WS198_STUB_OUT");
        REQUIRE(launched);
        REQUIRE(waitUntil(
                    [&]
                    {
                        std::ifstream in(report);
                        std::string line;
                        while (std::getline(in, line))
                            if (line.rfind("pid=", 0) == 0)
                                pid = std::stoul(line.substr(4));
                        return pid != 0 && fs::exists(report) && process->running();
                    },
                    [] {}, 10000ms, "el senuelo escribe su pid")
                    .ok);
    }

    ~StubEngine()
    {
        if (process)
            process->kill(); // por su handle
        if (pid != 0 && pidAlive(pid))
            killOwnStubByPid(pid); // abandonado a propósito en la prueba
        std::error_code ignored;
        fs::remove(reportFile, ignored);
    }

    std::unique_ptr<EngineProcess> process = std::make_unique<EngineProcess>();
    fs::path reportFile;
    unsigned long pid = 0;
};

/// Motor real en proceso (rol `engine`, sin relanzamiento) con N fuentes conectadas.
struct Rig
{
    Rig()
        : engine(routingSession(),
                 [&](EngineOptions& options)
                 {
                     options.firstPort = exitPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                     options.autosave = false;
                     options.role = EngineRole::Engine;
                     options.uiRelaunch = UiRelaunchMode::Off; // jamas On
                 })
    {
    }

    ProtocolRackSource& add()
    {
        sources.push_back(std::make_unique<ProtocolRackSource>());
        auto& source = *sources.back();
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitUntil([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; },
                          [&] { source.update(0.0); }, 15000ms, "la fuente conectada")
                    .ok);
        return source;
    }

    /// Hace que `engine.shutdown {save}` falle: el archivo de sesión pasa a ser una carpeta (no se puede reemplazar).
    void breakSessionSave()
    {
        const auto file = engine.dataDir.path / "ws025.wstage";
        std::error_code ec;
        fs::remove(file, ec);
        fs::create_directory(file, ec);
        REQUIRE_FALSE(ec);
    }

    bool shutdownRequested() const
    {
        return engine.engine->shutdownRequested();
    }

    TestEngine engine;
    std::vector<std::unique_ptr<ProtocolRackSource>> sources;
};

ExitOptions fast()
{
    ExitOptions options;
    options.waitChild = 400ms;
    options.waitLock = 300ms;
    return options;
}
} // namespace

TEST_CASE("ws198c exit e2e: own child and no engine answering is waited for and killed by its handle only",
          "[ws198][exit][e2e]")
{
    DataDirGuard noEngine; // sin engine.json: NoEngine
    StubEngine mine, bystander;
    ProtocolRackSource neverConnected;
    const auto report = closeEngineOnExit(neverConnected, *mine.process, EngineOwnership::OwnLaunched, fast());
    CHECK(report.reply == ShutdownReply::NoEngine);
    CHECK(report.plan == ExitPlan::WaitThenKill);
    CHECK_FALSE(report.engineEnded);
    CHECK(report.killedChild);
    CHECK_FALSE(mine.process->running());
    CHECK_FALSE(pidAlive(mine.pid));     // el nuestro, muerto
    CHECK(bystander.process->running()); // otro proceso identico, intacto
    CHECK(pidAlive(bystander.pid));
}

TEST_CASE("ws198c exit e2e: own child whose engine rejects the shutdown is killed by its handle", "[ws198][exit][e2e]")
{
    Rig rig;
    auto& source = rig.add();
    rig.breakSessionSave();
    StubEngine mine, bystander;
    const auto report = closeEngineOnExit(source, *mine.process, EngineOwnership::OwnLaunched, fast());
    CHECK(report.reply == ShutdownReply::Failed);
    CHECK(report.plan == ExitPlan::WaitThenKill);
    CHECK(report.killedChild);
    CHECK_FALSE(pidAlive(mine.pid));
    CHECK(pidAlive(bystander.pid));
    CHECK_FALSE(rig.shutdownRequested()); // el motor real no se tocó
}

TEST_CASE("ws198c exit e2e: own child already gone is not killed again", "[ws198][exit][e2e]")
{
    DataDirGuard noEngine;
    StubEngine mine;
    mine.process->kill(); // «ya no existe»
    REQUIRE_FALSE(mine.process->running());
    ProtocolRackSource neverConnected;
    const auto report = closeEngineOnExit(neverConnected, *mine.process, EngineOwnership::OwnLaunched, fast());
    CHECK(report.plan == ExitPlan::WaitThenKill);
    CHECK(report.engineEnded);
    CHECK_FALSE(report.killedChild);
}

TEST_CASE("ws198c exit e2e: a persistent Kept abandons the child: nothing is killed and the handle is released",
          "[ws198][exit][e2e]")
{
    Rig rig;
    auto& first = rig.add();
    rig.add(); // otra interfaz de escritorio: el motor contesta kept
    StubEngine abandoned, control;
    const auto report = closeEngineOnExit(first, *abandoned.process, EngineOwnership::OwnLaunched, fast());
    CHECK(report.reply == ShutdownReply::Kept);
    CHECK(report.plan == ExitPlan::Leave);
    CHECK_FALSE(report.killedChild);
    CHECK(pidAlive(abandoned.pid));
    abandoned.process.reset(); // ~EngineProcess con abandon(): no mata
    std::this_thread::sleep_for(300ms);
    CHECK(pidAlive(abandoned.pid)); // sigue vivo tras destruir el EngineProcess
    CHECK_FALSE(rig.shutdownRequested());

    // Control: sin abandon(), el destructor sí mata (por su handle), así que la diferencia la causa abandon().
    control.process.reset();
    CHECK_FALSE(pidAlive(control.pid));
    // `abandoned` se limpia en su destructor (por pid: nadie conserva su handle).
}

TEST_CASE("ws198c exit e2e: an adopted engine is never killed, whatever it answers", "[ws198][exit][e2e]")
{
    SECTION("no engine at all")
    {
        DataDirGuard noEngine;
        StubEngine bystander;
        EngineProcess unrelated;
        ProtocolRackSource neverConnected;
        const auto report = closeEngineOnExit(neverConnected, unrelated, EngineOwnership::OwnAdopted, fast());
        CHECK(report.reply == ShutdownReply::NoEngine);
        CHECK(report.plan == ExitPlan::Leave);
        CHECK_FALSE(report.killedChild);
        CHECK(pidAlive(bystander.pid));
    }
    SECTION("the engine rejects the shutdown")
    {
        Rig rig;
        auto& source = rig.add();
        rig.breakSessionSave();
        StubEngine bystander;
        EngineProcess unrelated;
        const auto report = closeEngineOnExit(source, unrelated, EngineOwnership::OwnAdopted, fast());
        CHECK(report.reply == ShutdownReply::Failed);
        CHECK(report.plan == ExitPlan::Leave);
        CHECK_FALSE(report.killedChild);
        CHECK(pidAlive(bystander.pid));
        CHECK_FALSE(rig.shutdownRequested());
    }
    SECTION("the engine accepts but keeps the lock past the wait")
    {
        Rig rig;
        auto& source = rig.add();
        StubEngine bystander;
        EngineProcess unrelated;
        const auto report = closeEngineOnExit(source, unrelated, EngineOwnership::OwnAdopted, fast());
        CHECK(report.reply == ShutdownReply::Stopped);
        CHECK(report.plan == ExitPlan::WaitForLock);
        CHECK_FALSE(report.engineEnded); // en proceso nadie lo detiene: sólo se esperó
        CHECK_FALSE(report.killedChild);
        CHECK(pidAlive(bystander.pid));
    }
}

#endif
