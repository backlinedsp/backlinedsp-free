// WS-013 CA3: escaneo real de las carpetas VST3 de la máquina con el ejecutable real de la app (`--scan-worker`). Solo
// corre con WS_PLUGIN_TESTS=1 (si no, SKIP). No abre dispositivos de audio ni ventanas de editor.
// WS-255 (regla del proyecto, 2026-11-24): sólo plugins gratuitos. El escaneo ya no recorre las carpetas enteras
// (cargaba en los hijos todos los VST3 instalados, también los de pago y en trial): se limita con `onlyFiles` a los de
// core/tests/support/RealPluginAllowList.h. Lo que se deja de medir: el tiempo de un escaneo de la carpeta completa.
//
// Variables de entorno:
//   WS_PLUGIN_TESTS=1        lo activa
//   WS_SCAN_WORKER_EXE       ejecutable de la app (por defecto, backlinedsp-free junto al árbol de build del test)
//
// Las líneas que empiezan por "[06]" son las mediciones que se copian a las medidas de WS-013.

#include "../support/RealPluginAllowList.h" // WS-255
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScannerInternal.h"
#include "protocol/Env.h"

#include <juce_core/juce_core.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::scan_detail;
namespace fs = std::filesystem;

namespace
{
void report(const std::string& line)
{
    std::cout << "[06] " << line << std::endl;
}

struct Listener final : ScanListener
{
    ScanProgress last;
    int progressCalls = 0;
    std::optional<ScanSummary> summary;

    void onScanProgress(const ScanProgress& progress) override
    {
        last = progress;
        ++progressCalls;
    }
    void onScanFinished(const ScanSummary& s) override
    {
        summary = s;
    }
};

fs::path realWorkerExecutable()
{
    if (const auto fromEnv = getEnv("WS_SCAN_WORKER_EXE"); !fromEnv.empty())
        return fs::path(std::u8string(fromEnv.begin(), fromEnv.end()));
    const auto self = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    // <build>/core/tests/Release/backlinedsp-tests.exe ->
    // <build>/free/backlinedsp-free_artefacts/Release/backlinedsp-free.exe
    const auto root = self.getParentDirectory().getParentDirectory().getParentDirectory().getParentDirectory();
#if defined(_WIN32)
    const auto exe = root.getChildFile("free/backlinedsp-free_artefacts/Release/backlinedsp-free.exe");
#else
    const auto exe = root.getChildFile("free/backlinedsp-free_artefacts/Release/backlinedsp-free");
#endif
    return fs::path(exe.getFullPathName().toWideCharPointer());
}

struct ScanRun
{
    ScanSummary summary;
    double seconds = 0.0;
    int total = 0;
};

ScanRun runScan(PluginScanner& scanner, bool rescanAll, const std::vector<fs::path>& onlyFiles)
{
    // WS-255 (C3) · EXCEPCIÓN ÚNICA a «ningún test real llama a scanner.start» (decisión del proyecto tras la QA,
    // 2026-11-24): este test existe para ejercer el escáner real, y es seguro porque `onlyFiles` lo limita a los
    // plugins gratuitos permitidos y no recorre ninguna carpeta del sistema. Para que no pueda romperse, se afirma
    // antes de arrancar (sin escanear nada si falla) que la lista no está vacía y que todo lo que lleva está permitido.
    REQUIRE_FALSE(onlyFiles.empty());
    for (const auto& file : onlyFiles)
        REQUIRE(test::real_plugins::allowed(file.string()));
    Listener listener;
    ScanRequest request;
    request.rescanAll = rescanAll;
    request.onlyFiles = onlyFiles; // WS-255: sólo los plugins gratuitos permitidos
    const auto t0 = std::chrono::steady_clock::now();
    REQUIRE(scanner.start(request, listener));
    while (!listener.summary && std::chrono::steady_clock::now() - t0 < std::chrono::minutes(30))
    {
        scanner.pump();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    REQUIRE(listener.summary.has_value());
    ScanRun run;
    run.summary = *listener.summary;
    run.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    run.total = listener.last.filesTotal;
    return run;
}

std::string fixed(double value, int decimals = 2)
{
    std::ostringstream text;
    text << std::fixed << std::setprecision(decimals) << value;
    return text.str();
}

std::string reasonText(ScanFailure failure)
{
    return failureName(failure);
}
} // namespace

TEST_CASE("Scanner real: scans the allowed VST3 plugins of this machine twice, the second time from the cache",
          "[scanner-real]")
{
    if (getEnv("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    // WS-255: los VST3 permitidos de la carpeta estándar (u otra con WS_PLUGIN_TESTS_VST3_DIR), uno a uno.
    const auto vst3Text = getEnv("WS_PLUGIN_TESTS_VST3_DIR");
    const fs::path vst3Dir = vst3Text.empty() ? fs::path("C:/Program Files/Common Files/VST3")
                                              : fs::path(std::u8string(vst3Text.begin(), vst3Text.end()));
    std::vector<fs::path> onlyFiles;
    for (const auto& name : test::real_plugins::allowedVst3())
        if (const auto file = vst3Dir / (name + ".vst3"); fs::exists(file))
            onlyFiles.push_back(file);
    if (onlyFiles.empty())
        SKIP("WS-255: ningún VST3 permitido instalado en " << vst3Dir.string());

    const auto exe = realWorkerExecutable();
    REQUIRE(fs::exists(exe));
    const auto dataDir = fs::temp_directory_path() /
                         ("ws013-real-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dataDir);

    auto catalog = createPluginCatalog(dataDir);
    catalog->load();
    ScannerOptions options;
    options.workerExecutable = exe;
    auto scanner = createScannerWith(*catalog, options);
    REQUIRE(scanner != nullptr);

    report("worker=" + exe.string() + " | datos=" + dataDir.string());
    const auto first = runScan(*scanner, false, onlyFiles);
    report("escaneo 1 | archivos=" + std::to_string(first.total) + " | encontrados=" +
           std::to_string(first.summary.found) + " | desde cache=" + std::to_string(first.summary.fromCache) +
           " | fallos=" + std::to_string(first.summary.failures.size()) + " | " + fixed(first.seconds) + " s");
    for (const auto& [file, reason] : first.summary.failures)
        report("  fallo " + reasonText(reason) + " | " + file.filename().string() +
               " | lista negra=" + (catalog->isBlacklisted(file) ? "si" : "no"));
    std::map<std::string, int> byVendor;
    for (const auto& d : catalog->all())
        ++byVendor[d.ref.vendor];
    report("catalogo=" + std::to_string(catalog->all().size()) + " plugins de " + std::to_string(byVendor.size()) +
           " fabricantes");

    CHECK_FALSE(first.summary.cancelled);
    CHECK(first.summary.found == static_cast<int>(catalog->all().size()));

    // Segundo escaneo con un catalogo recargado de disco: todo lo que se describio sale de la cache.
    scanner.reset();
    catalog = createPluginCatalog(dataDir);
    CHECK(catalog->load());
    scanner = createScannerWith(*catalog, options);
    REQUIRE(scanner != nullptr);
    const auto second = runScan(*scanner, false, onlyFiles);
    report("escaneo 2 | archivos=" + std::to_string(second.total) + " | encontrados=" +
           std::to_string(second.summary.found) + " | desde cache=" + std::to_string(second.summary.fromCache) +
           " | fallos=" + std::to_string(second.summary.failures.size()) + " | " + fixed(second.seconds) + " s");
    CHECK(second.summary.found == first.summary.found);
    CHECK(second.summary.fromCache == second.summary.found);
    // Los que fallaron con LoadError se reintentan; el resto no debe volver a cargarse.
    for (const auto& [file, reason] : second.summary.failures)
        CHECK(reason == ScanFailure::LoadError);

    std::error_code ec;
    fs::remove_all(dataDir, ec);
}
