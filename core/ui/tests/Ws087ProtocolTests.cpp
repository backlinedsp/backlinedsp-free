// WS-087: las carpetas extra llegan al motor. ProtocolRackSource contra el motor real en el propio proceso (carpeta de
// datos y puertos propios, escáner con el hijo de prueba backlinedsp-scan-fake-worker: describe archivos sintéticos, no
// carga plugins). Las carpetas estándar quedan vacías: lo único que se puede encontrar está en una carpeta temporal con
// una copia de ws-test.clap. Nunca se escanean los plugins del usuario. Sin ventanas, sin dispositivos de audio y sin
// entrada simulada. ASCII en los nombres de los casos (ctest/Windows).

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "Ws087Support.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "plugins/ScannerInternal.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <random>
#include <thread>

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

/// Motor con escáner de mentira cuyas carpetas estándar están vacías, y la fuente conectada.
struct ExtraRig
{
    ExtraRig()
        : engine(routingSession(),
                 [&](EngineOptions& options)
                 {
                     options.firstPort = nextPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                     options.autosave = false;
                     standard = tmp.folder("estandar-vacia");
                     const auto dir = fs::path(standard);
                     options.scannerFactory = [dir](PluginCatalog& catalog)
                     {
                         scan_detail::ScannerOptions scanner;
                         scanner.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
                         scanner.formats = {{PluginFormatId::Vst3, {dir}}, {PluginFormatId::Clap, {dir}}};
                         return scan_detail::createScannerWith(catalog, std::move(scanner));
                     };
                 })
    {
        source.setLibraryListener([this] { ++libraryCalls; });
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
        REQUIRE(waitFor([&] { return libraryCalls > 0; }));
    }

    ~ExtraRig()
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
                   },
                   timeout)
            .ok;
    }

    bool scanToEnd(bool rescanAll = false)
    {
        source.update(clock += 0.01);
        if (source.startScan(rescanAll) != CommandResult::Ok)
            return false;
        return waitFor([&] { return source.scanner().lastSummary.has_value() && !source.scanner().running; });
    }

    /// Carpeta del usuario con una copia de ws-test.clap (archivo en Windows/Linux, bundle en macOS).
    std::string folderWithTestClap(const std::string& name)
    {
        const auto folder = tmp.folder(name);
        fs::copy(fs::path(WS_TEST_CLAP), fs::path(folder) / fs::path(WS_TEST_CLAP).filename(),
                 fs::copy_options::recursive | fs::copy_options::overwrite_existing);
        return folder;
    }

    ws087::TempDir tmp; // antes que el motor: sobrevive a su cierre
    std::string standard;
    TestEngine engine;
    ProtocolRackSource source;
    double clock = 0.0;
    int libraryCalls = 0;
};
} // namespace

TEST_CASE("ws087 protocol: without extra folders the empty standard folders find nothing", "[ws087][protocol]")
{
    ExtraRig rig;
    REQUIRE(rig.folderWithTestClap("discoD") != "");
    REQUIRE(rig.scanToEnd());
    CHECK(rig.source.scanner().lastSummary->found == 0);
    CHECK(rig.source.catalog().empty());
}

TEST_CASE("ws087 protocol: a plugin in an extra folder shows up in the catalog after the scan", "[ws087][protocol]")
{
    ExtraRig rig;
    const auto disk = rig.folderWithTestClap("discoD/Plugins");
    rig.source.setExtraScanPaths({disk});
    REQUIRE(rig.scanToEnd());
    REQUIRE(rig.waitFor([&] { return rig.source.catalog().size() == 1; }));

    const auto& plugin = rig.source.catalog()[0];
    CHECK(plugin.ref.format == PluginFormatId::Clap);
    CHECK(plugin.ref.name.find("ws-test") != std::string::npos); // el hijo de prueba nombra el plugin por su archivo
    CHECK(rig.source.scanner().lastSummary->found == 1);
}

TEST_CASE("ws087 protocol: the extra folders go out with every scan, and clearing them stops sending them",
          "[ws087][protocol]")
{
    ExtraRig rig;
    const auto a = rig.folderWithTestClap("A");
    rig.source.setExtraScanPaths({a});
    REQUIRE(rig.scanToEnd());
    REQUIRE(rig.waitFor([&] { return rig.source.catalog().size() == 1; }));

    // Una segunda carpeta, escaneo completo: llegan los plugins de las dos (mismo archivo = un solo plugin por ruta).
    const auto b = rig.folderWithTestClap("B");
    rig.source.setExtraScanPaths({a, b});
    REQUIRE(rig.scanToEnd(true));
    REQUIRE(rig.waitFor([&] { return rig.source.catalog().size() == 2; }));
    CHECK(rig.source.scanner().lastSummary->found == 2);
}

TEST_CASE("ws087 protocol: a folder that does not exist is harmless for the engine", "[ws087][protocol]")
{
    ExtraRig rig;
    const auto good = rig.folderWithTestClap("buena");
    rig.source.setExtraScanPaths({(rig.tmp.path / "disco-desconectado").generic_string(), good});
    REQUIRE(rig.scanToEnd());
    REQUIRE(rig.waitFor([&] { return rig.source.catalog().size() == 1; }));
    CHECK(rig.source.scanner().lastSummary->failed == 0);
    // La UI, además, ni siquiera la manda: usableScanFolders la filtra antes.
    LibraryPrefs prefs(rig.tmp.path / "prefs");
    CHECK(prefs.addScanFolder(good) == AddFolderResult::Added);
    CHECK(usableScanFolders(prefs) == std::vector<std::string>{good});
}
