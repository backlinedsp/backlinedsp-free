// WS-089: carpetas estándar reales en `state.full.scanner.roots`, `absolutePath` en el catálogo (y en la caché) y purga
// de plugins de carpetas quitadas al "volver a escanear todo". El hijo es backlinedsp-scan-fake-worker; las carpetas
// son temporales: nunca se escanean los plugins reales del usuario. Nombres en ASCII (ctest/Windows).

#include "../protocol/ProtocolTestSupport.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScannerInternal.h"
#include "protocol/EngineClient.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <atomic>
#include <cctype>
#include <chrono>
#include <fstream>
#include <sstream>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::scan_detail;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace
{
std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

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

/// Dos carpetas de plugins temporales: `standard` (la "estándar" del escáner) y `extra` (una añadida por el usuario).
struct Rig
{
    Rig()
    {
        static std::atomic<int> counter{0};
        root = fs::temp_directory_path() /
               ("ws089-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                std::to_string(counter++));
        standard = root / "standard";
        extra = root / "extra";
        dataDir = root / "data";
        fs::create_directories(standard);
        fs::create_directories(extra);
        fs::create_directories(dataDir);
        reopen();
    }

    ~Rig()
    {
        scanner.reset();
        catalog.reset();
        std::error_code ec;
        fs::remove_all(root, ec);
    }

    void reopen()
    {
        scanner.reset();
        catalog = createPluginCatalog(dataDir);
        catalog->load();
        ScannerOptions options;
        options.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
        options.formats = {{PluginFormatId::Vst3, {standard}}, {PluginFormatId::Clap, {root / "clap-standard"}}};
        scanner = createScannerWith(*catalog, std::move(options));
        REQUIRE(scanner != nullptr);
    }

    fs::path touch(const fs::path& folder, const std::string& name)
    {
        const auto path = folder / name;
        std::ofstream(path, std::ios::binary | std::ios::trunc) << "plugin " << name;
        return path;
    }

    ScanSummary scan(const ScanRequest& request)
    {
        Listener listener;
        REQUIRE(scanner->start(request, listener));
        const auto deadline = std::chrono::steady_clock::now() + 60s;
        while (!listener.summary && std::chrono::steady_clock::now() < deadline)
        {
            scanner->pump();
            std::this_thread::sleep_for(5ms);
        }
        REQUIRE(listener.summary.has_value());
        return *listener.summary;
    }

    ScanRequest request(bool rescanAll, bool withExtra) const
    {
        ScanRequest r;
        r.rescanAll = rescanAll;
        if (withExtra)
            r.extraPaths = {extra};
        return r;
    }

    /// Nombres de archivo (sin carpeta) de los plugins catalogados, por orden.
    std::vector<std::string> catalogued() const
    {
        std::vector<std::string> names;
        for (const auto& d : catalog->all())
            names.push_back(fs::path(d.absolutePath).filename().string());
        return names;
    }

    fs::path root, standard, extra, dataDir;
    std::unique_ptr<PluginCatalog> catalog;
    std::unique_ptr<PluginScanner> scanner;
};

bool has(const std::vector<std::string>& names, const std::string& name)
{
    return std::find(names.begin(), names.end(), name) != names.end();
}

/// Reescribe catalog.json como una versión 1: sin `absolutePath` en las descripciones y firma recalculada.
void rewriteAsV1WithoutAbsolutePath(const fs::path& dir)
{
    auto document = json::parse(readAll(dir / "catalog.json"));
    for (auto& entry : document["entries"])
        for (auto& description : entry["descriptions"])
        {
            description.erase("absolutePath");
            description.erase("latency48k");
            description.erase("latencyVaries");
        }
    auto key = readAll(dir / "catalog.key");
    while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back())))
        key.pop_back();
    const json signedPart{{"version", 1}, {"entries", document["entries"]}};
    document["version"] = 1;
    document["signature"] = hmacSha256Hex(key, signedPart.dump(-1, ' ', false, json::error_handler_t::replace));
    std::ofstream(dir / "catalog.json", std::ios::binary | std::ios::trunc)
        << document.dump(-1, ' ', false, json::error_handler_t::replace);
}

/// Motor completo con el escáner falso apuntando a carpetas temporales; el cliente lee `state.full` por el socket.
struct RootsEngine
{
    explicit RootsEngine(bool customScanner)
    {
        pluginDir = dataDir.path / "vst3";
        clapDir = dataDir.path / "clap";
        fs::create_directories(pluginDir);
        fs::create_directories(clapDir);
        std::ofstream(pluginDir / "a.vst3", std::ios::binary) << "plugin a";

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline";
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        if (customScanner)
        {
            const auto vst3 = pluginDir;
            const auto clap = clapDir;
            options.scannerFactory = [vst3, clap](PluginCatalog& catalog)
            {
                ScannerOptions scanner;
                scanner.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
                scanner.formats = {{PluginFormatId::Vst3, {vst3}}, {PluginFormatId::Clap, {clap}}};
                return createScannerWith(catalog, std::move(scanner));
            };
        }
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        pumper = std::make_unique<testing::PumpThread>([this] { engine->pump(); });
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
        EngineClient::Options clientOptions;
        clientOptions.port = started.port;
        clientOptions.token = discovery->token;
        REQUIRE(client.connect(clientOptions));
        state = json::parse(client.lastStateFull()->state);
    }

    ~RootsEngine()
    {
        client.close();
        pumper.reset();
        engine->stop();
    }

    Result send(const Command& command)
    {
        const auto id = client.sendCommand(command);
        const auto result = client.waitForResult(id, nullptr);
        REQUIRE(result.has_value());
        return *result;
    }

    /// Espera a que un escaneo termine mirando un state.full nuevo.
    bool waitScanFinished()
    {
        const auto deadline = std::chrono::steady_clock::now() + 30s;
        while (std::chrono::steady_clock::now() < deadline)
        {
            client.sendCommand(StateGet{});
            for (int i = 0; i < 10; ++i)
                if (const auto message = client.receive(200ms))
                    if (const auto* full = std::get_if<StateFull>(&*message))
                    {
                        state = json::parse(full->state);
                        if (!state.at("scanner").at("running").get<bool>() &&
                            state.at("scanner").at("lastSummary").is_object())
                            return true;
                        break;
                    }
            std::this_thread::sleep_for(50ms);
        }
        return false;
    }

    testing::DataDirGuard dataDir;
    fs::path pluginDir, clapDir;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    std::unique_ptr<testing::PumpThread> pumper;
    EngineClient client;
    json state;
};
} // namespace

TEST_CASE("ws089 roots: the scanner reports the folders it was given, per format", "[ws089][roots]")
{
    Rig rig;
    const auto roots = rig.scanner->searchRoots();
    REQUIRE(roots.size() == 2);
    CHECK(roots[0].format == PluginFormatId::Vst3);
    CHECK(fs::path(std::u8string(roots[0].path.begin(), roots[0].path.end())) == rig.standard);
    CHECK(roots[1].format == PluginFormatId::Clap);
}

TEST_CASE("ws089 roots: the built-in scanner lists VST3 and CLAP folders and follows CLAP_PATH", "[ws089][roots]")
{
    Rig rig;
    const auto clapDir = rig.root / "my-clap-dir";
    setEnv("CLAP_PATH", clapDir.string());
    ScannerOptions options; // formatos vacios = los integrados de este SO
    options.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
    auto scanner = createScannerWith(*rig.catalog, std::move(options));
    REQUIRE(scanner != nullptr);
    const auto roots = scanner->searchRoots();
    unsetEnv("CLAP_PATH");
    CHECK(scanner->searchRoots().size() < roots.size()); // se recalcula en cada consulta: sin CLAP_PATH hay una menos

    bool vst3 = false, clap = false, custom = false;
    for (const auto& root : roots)
    {
        vst3 = vst3 || root.format == PluginFormatId::Vst3;
        clap = clap || root.format == PluginFormatId::Clap;
        custom = custom || (root.format == PluginFormatId::Clap &&
                            fs::path(std::u8string(root.path.begin(), root.path.end())) == clapDir);
    }
    CHECK(vst3);
    CHECK(clap);
    CHECK(custom); // CLAP_PATH estaba definida al crear el escaner (se recalcula en cada consulta)
}

TEST_CASE("ws089 engine: state.full.scanner.roots lists the standard folders of each format", "[ws089][engine]")
{
    RootsEngine e(true);
    const auto& roots = e.state.at("scanner").at("roots");
    REQUIRE(roots.is_array());
    REQUIRE(roots.size() == 2);
    CHECK(roots[0].at("format") == "VST3");
    CHECK(fs::path(roots[0].at("path").get<std::string>()) == e.pluginDir);
    CHECK(roots[1].at("format") == "CLAP");
    CHECK(fs::path(roots[1].at("path").get<std::string>()) == e.clapDir);
}

TEST_CASE("ws089 engine: the real default roots are published without scanning anything", "[ws089][engine]")
{
    RootsEngine e(false);
    const auto& roots = e.state.at("scanner").at("roots");
    REQUIRE(roots.is_array());
    bool vst3 = false, clap = false;
    for (const auto& root : roots)
    {
        vst3 = vst3 || root.at("format") == "VST3";
        clap = clap || root.at("format") == "CLAP";
        CHECK_FALSE(root.at("path").get<std::string>().empty());
    }
    CHECK(vst3);
    CHECK(clap);
    CHECK(e.state.at("scanner").at("lastSummary").is_null());
}

TEST_CASE("ws089 catalog: plugins.catalog carries the absolute path of the file", "[ws089][engine]")
{
    RootsEngine e(true);
    REQUIRE(e.send(ScannerStart{}).ok);
    REQUIRE(e.waitScanFinished());
    const auto plugins = json::parse(e.send(PluginsCatalog{}).data).at("plugins");
    REQUIRE(plugins.size() == 1);
    CHECK(fs::path(plugins[0].at("absolutePath").get<std::string>()) == e.pluginDir / "a.vst3");
}

TEST_CASE("ws089 catalog: a remote client does not receive absolutePath but a local one does", "[ws089][engine]")
{
    RootsEngine e(true);
    REQUIRE(e.send(ScannerStart{}).ok);
    REQUIRE(e.waitScanFinished());

    // Un cliente que se declara `remote` cuenta como remoto aunque use el token local desde localhost (WS-037).
    EngineClient::Options remoteOptions;
    remoteOptions.port = e.started.port;
    remoteOptions.token = e.discovery->token;
    remoteOptions.kind = ClientKind::Remote;
    EngineClient remote;
    REQUIRE(remote.connect(remoteOptions));
    const auto id = remote.sendCommand(PluginsCatalog{});
    const auto result = remote.waitForResult(id, nullptr);
    REQUIRE(result.has_value());
    REQUIRE(result->ok);
    const auto remotePlugins = json::parse(result->data).at("plugins");
    REQUIRE(remotePlugins.size() == 1);
    CHECK_FALSE(remotePlugins[0].contains("absolutePath"));
    CHECK(remotePlugins[0].contains("path"));
    remote.close();

    const auto localPlugins = json::parse(e.send(PluginsCatalog{}).data).at("plugins");
    REQUIRE(localPlugins.size() == 1);
    CHECK(localPlugins[0].contains("absolutePath"));
}

TEST_CASE("ws089 cache: version 2 keeps absolutePath and a version 1 without it is filled from the entry path",
          "[ws089][catalog]")
{
    Rig rig;
    const auto a = rig.touch(rig.standard, "a.vst3");
    REQUIRE(rig.scan(rig.request(false, false)).found == 1);
    REQUIRE(rig.catalog->all().size() == 1);
    CHECK(fs::path(rig.catalog->all()[0].absolutePath) == a);

    // Caché v2 en disco: el campo se persiste en la descripción.
    const auto document = json::parse(readAll(rig.dataDir / "catalog.json"));
    CHECK(document.at("version") == 2);
    CHECK(fs::path(document.at("entries")[0].at("descriptions")[0].at("absolutePath").get<std::string>()) == a);

    // Caché v1 (sin el campo): se lee igual y la ruta sale de la entrada, sin re-escanear.
    rig.scanner.reset();
    rig.catalog.reset();
    rewriteAsV1WithoutAbsolutePath(rig.dataDir);
    CatalogImpl legacy(rig.dataDir);
    REQUIRE(legacy.load());
    REQUIRE(legacy.all().size() == 1);
    CHECK(fs::path(legacy.all()[0].absolutePath) == a);
}

TEST_CASE("ws089 purge: rescanAll drops the plugins of a folder that is no longer scanned", "[ws089][purge]")
{
    Rig rig;
    rig.touch(rig.standard, "a.vst3");
    rig.touch(rig.extra, "b.vst3");
    REQUIRE(rig.scan(rig.request(false, true)).found == 2);
    REQUIRE(rig.catalogued().size() == 2);

    // Se quita la carpeta extra (ya no viaja en extraPaths) y se reescanea todo: b desaparece aunque su archivo exista.
    const auto summary = rig.scan(rig.request(true, false));
    CHECK(summary.found == 1);
    const auto names = rig.catalogued();
    CHECK(has(names, "a.vst3"));
    CHECK_FALSE(has(names, "b.vst3"));
    CHECK(rig.catalog->all().size() == 1);

    // La purga queda guardada: un catálogo nuevo sobre el mismo disco tampoco ve b.
    rig.reopen();
    CHECK(rig.catalog->all().size() == 1);
}

TEST_CASE("ws089 purge: an incremental scan never purges", "[ws089][purge]")
{
    Rig rig;
    rig.touch(rig.standard, "a.vst3");
    rig.touch(rig.extra, "b.vst3");
    REQUIRE(rig.scan(rig.request(false, true)).found == 2);

    rig.scan(rig.request(false, false)); // incremental sin la carpeta extra
    const auto names = rig.catalogued();
    CHECK(has(names, "a.vst3"));
    CHECK(has(names, "b.vst3"));
}

TEST_CASE("ws089 purge: rescanAll keeps a folder that is still passed as extraPath", "[ws089][purge]")
{
    Rig rig;
    rig.touch(rig.standard, "a.vst3");
    rig.touch(rig.extra, "b.vst3");
    REQUIRE(rig.scan(rig.request(false, true)).found == 2);

    CHECK(rig.scan(rig.request(true, true)).found == 2);
    CHECK(rig.catalog->all().size() == 2);
}

TEST_CASE("ws089 purge: a format filter only purges that format", "[ws089][purge]")
{
    Rig rig;
    rig.touch(rig.standard, "a.vst3");
    rig.touch(rig.extra, "b.vst3");
    REQUIRE(rig.scan(rig.request(false, true)).found == 2);

    auto request = rig.request(true, false);
    request.formats = {PluginFormatId::Clap}; // no hay nada de CLAP: los VST3 no se tocan
    rig.scan(request);
    CHECK(rig.catalog->all().size() == 2);
}

TEST_CASE("ws089 purge: a blacklisted file stays blacklisted only while it still exists", "[ws089][purge]")
{
    Rig rig;
    const auto bad = rig.touch(rig.extra, "bad.vst3");
    auto& impl = dynamic_cast<CatalogImpl&>(*rig.catalog);
    impl.blacklist(bad, ScanFailure::Crashed);
    REQUIRE(rig.catalog->isBlacklisted(bad));

    // La carpeta extra se quita pero el archivo sigue ahi: sigue en la lista negra.
    rig.scan(rig.request(true, false));
    CHECK(rig.catalog->isBlacklisted(bad));

    // Se borra el archivo: el siguiente reescaneo completo lo saca de la lista negra.
    fs::remove(bad);
    rig.scan(rig.request(true, false));
    CHECK_FALSE(rig.catalog->isBlacklisted(bad));
    CHECK(rig.catalog->blacklisted().empty());
}

TEST_CASE("ws089 purge: a rescanAll restricted to onlyFiles does not purge", "[ws089][purge]")
{
    Rig rig;
    const auto a = rig.touch(rig.standard, "a.vst3");
    rig.touch(rig.extra, "b.vst3");
    REQUIRE(rig.scan(rig.request(false, true)).found == 2);

    auto request = rig.request(true, false);
    request.onlyFiles = {a};
    rig.scan(request);
    CHECK(rig.catalog->all().size() == 2);
}
