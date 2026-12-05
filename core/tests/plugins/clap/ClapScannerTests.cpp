// WS-014 (a) CA2: el escáner de WS-013 con el hijo real (`backlinedsp-free --scan-worker`, WS_SCAN_WORKER_APP) describe
// ws-test.clap con el formato CLAP integrado y el catálogo lo guarda como PluginFormatId::Clap. Sólo escanea una
// carpeta temporal con una copia del plugin de prueba: no carga plugins instalados ni abre ventanas.

#include "plugins/ScannerInternal.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::scan_detail;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace
{
struct Listener final : ScanListener
{
    std::optional<ScanSummary> summary;

    void onScanProgress(const ScanProgress&) override
    {
    }
    void onScanFinished(const ScanSummary& s) override
    {
        summary = s;
    }
};

ScanSummary scanOnce(PluginCatalog& catalog, const fs::path& pluginDir)
{
    ScannerOptions options;
    options.workerExecutable = fs::path(WS_SCAN_WORKER_APP);
    options.formats = {{PluginFormatId::Clap, {pluginDir}}};
    auto scanner = createScannerWith(catalog, std::move(options));
    REQUIRE(scanner != nullptr);
    Listener listener;
    REQUIRE(scanner->start(ScanRequest{}, listener));
    const auto deadline = std::chrono::steady_clock::now() + 60s;
    while (!listener.summary && std::chrono::steady_clock::now() < deadline)
    {
        scanner->pump();
        std::this_thread::sleep_for(5ms);
    }
    REQUIRE(listener.summary.has_value());
    return *listener.summary;
}
} // namespace

TEST_CASE("clap: the scanner child --scan-worker describes ws-test.clap and the catalog stores it as Clap",
          "[clap][scanner]")
{
    INFO("hace falta backlinedsp-free compilado con este árbol (tools/build.sh sin --target): " << WS_SCAN_WORKER_APP);
    REQUIRE(fs::exists(fs::path(WS_SCAN_WORKER_APP)));
    const auto root = fs::temp_directory_path() /
                      ("ws014-scan-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto pluginDir = root / "plugins" / "BacklineDSP";
    const auto dataDir = root / "data";
    fs::create_directories(pluginDir);
    fs::create_directories(dataDir);
    // WS-240: en macOS ws-test.clap es un bundle (carpeta) y copy_file no copia carpetas.
    if (fs::is_directory(fs::path(WS_TEST_CLAP)))
        fs::copy(fs::path(WS_TEST_CLAP), pluginDir / "ws-test.clap", fs::copy_options::recursive);
    else
        fs::copy_file(fs::path(WS_TEST_CLAP), pluginDir / "ws-test.clap");

    {
        auto catalog = createPluginCatalog(dataDir);
        catalog->load();
        const auto first = scanOnce(*catalog, root / "plugins");
        CHECK_FALSE(first.cancelled);
        CHECK(first.found == 3);
        CHECK(first.fromCache == 0);
        CHECK(first.failures.empty());

        const auto all = catalog->all();
        REQUIRE(all.size() == 3);
        for (const auto& description : all)
        {
            CHECK(description.ref.format == PluginFormatId::Clap);
            CHECK(description.ref.vendor == "BacklineDSP");
            CHECK(description.ref.version == "1.2.3");
        }
        const auto sidechain = catalog->find(PluginFormatId::Clap, "ws.test.clap.sidechain");
        REQUIRE(sidechain.has_value());
        CHECK(sidechain->ref.name == "WS TestClap Sidechain");
        CHECK(sidechain->sidechainChannels == 2);
        CHECK(sidechain->numInputs == 2);
        CHECK(sidechain->numOutputs == 2);
#if defined(_WIN32)
        CHECK(sidechain->hasEditor); // declara clap.gui con la API nativa (la GUI de prueba sólo existe en Win32)
#else
        CHECK_FALSE(sidechain->hasEditor); // WS-240: ws-test.clap no tiene GUI de prueba fuera de Windows
#endif
        CHECK_FALSE(catalog->find(PluginFormatId::Vst3, "ws.test.clap").has_value());
    }

    // Catálogo recargado de disco: el segundo escaneo sale entero de la caché, sin volver a cargar el binario.
    {
        auto catalog = createPluginCatalog(dataDir);
        CHECK(catalog->load());
        const auto second = scanOnce(*catalog, root / "plugins");
        CHECK(second.found == 3);
        CHECK(second.fromCache == 3);
        REQUIRE(catalog->find(PluginFormatId::Clap, "ws.test.clap").has_value());
    }

    std::error_code ec;
    fs::remove_all(root, ec);
}
