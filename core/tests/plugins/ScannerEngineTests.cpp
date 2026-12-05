// WS-013 CA4: el motor expone el escáner por el protocolo (scanner.start, scanner.cancel, plugins.catalog y
// state.full.scanner). El hijo es el ejecutable de prueba backlinedsp-scan-fake-worker; no se cargan plugins reales.

#include "../protocol/ProtocolTestSupport.h"
#include "plugins/ScannerInternal.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <fstream>
#include <map>

using namespace backlinedsp;
using namespace backlinedsp::scan_detail;
using namespace std::chrono_literals;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{
json applyDelta(json state, const Delta& delta)
{
    json patch = json::array();
    for (const auto& op : delta.ops)
    {
        json entry{{"op", op.op == DeltaOpKind::Add      ? "add"
                          : op.op == DeltaOpKind::Remove ? "remove"
                                                         : "replace"},
                   {"path", op.path}};
        if (op.op != DeltaOpKind::Remove)
            entry["value"] = json::parse(op.value);
        patch.push_back(std::move(entry));
    }
    return state.patch(patch);
}

class FakeRules
{
public:
    explicit FakeRules(const std::string& rules)
    {
        setEnv("WS_SCAN_FAKE", rules);
    }
    ~FakeRules()
    {
        unsetEnv("WS_SCAN_FAKE");
    }
};

struct ScannerEngine
{
    ScannerEngine()
    {
        pluginDir = dataDir.path / "vst3";
        fs::create_directories(pluginDir);
        for (const auto* name : {"a.vst3", "b.vst3", "c.vst3"})
            std::ofstream(pluginDir / name, std::ios::binary) << "plugin " << name;

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline";
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        const auto dir = pluginDir;
        options.scannerFactory = [dir](PluginCatalog& catalog)
        {
            ScannerOptions scanner;
            scanner.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
            scanner.formats = {{PluginFormatId::Vst3, {dir}}};
            return createScannerWith(catalog, std::move(scanner));
        };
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

    ~ScannerEngine()
    {
        client.close();
        pumper.reset();
        engine->stop();
    }

    /// Envía un comando y devuelve su result; los deltas que llegan antes se aplican al estado local.
    Result send(const Command& command)
    {
        const auto id = client.sendCommand(command);
        std::vector<ServerMessage> seen;
        const auto result = client.waitForResult(id, &seen);
        REQUIRE(result.has_value());
        absorb(seen);
        return *result;
    }

    void absorb(const std::vector<ServerMessage>& messages)
    {
        for (const auto& message : messages)
            if (const auto* notice = std::get_if<Notice>(&message)) // WS-025 (b)
                notices.push_back(*notice);
            else if (const auto* delta = std::get_if<Delta>(&message))
            {
                try
                {
                    state = applyDelta(state, *delta);
                }
                catch (const std::exception& error)
                {
                    FAIL(std::string(error.what()) + " <- " + serialize(message));
                }
                for (const auto& op : delta->ops)
                    if (op.path.rfind("/scanner", 0) == 0)
                    {
                        ++scannerDeltas;
                        const auto value = json::parse(op.value, nullptr, false);
                        if (op.path == "/scanner/running" && value == json(true))
                            sawRunning = true;
                    }
            }
    }

    /// Recibe deltas hasta que /scanner/running vuelve a false (30 s como máximo).
    bool waitScanFinished()
    {
        const auto deadline = std::chrono::steady_clock::now() + 30s;
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (!state.at("scanner").at("running").get<bool>() && state.at("scanner").at("lastSummary").is_object())
                return true;
            if (const auto message = client.receive(500ms))
                absorb({*message});
        }
        return false;
    }

    testing::DataDirGuard dataDir;
    fs::path pluginDir;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    std::unique_ptr<testing::PumpThread> pumper;
    EngineClient client;
    json state;
    int scannerDeltas = 0;
    bool sawRunning = false;
    std::vector<Notice> notices; ///< WS-025 (b): avisos recibidos
};
} // namespace

TEST_CASE("Engine: scanner.start publishes scanner deltas and plugins.catalog returns the result", "[engine][scanner]")
{
    ScannerEngine e;
    CHECK(e.state.at("scanner").at("running") == false);
    CHECK(e.state.at("scanner").at("lastSummary").is_null());
    CHECK(e.state.at("plugins").at("pl2").at("missing") == false); // catalogo vacio: no se sabe si faltan

    const auto empty = e.send(PluginsCatalog{});
    REQUIRE(empty.ok);
    CHECK(json::parse(empty.data).at("plugins").empty());

    const auto started = e.send(ScannerStart{});
    REQUIRE(started.ok);
    REQUIRE(e.waitScanFinished());
    CHECK(e.sawRunning);
    CHECK(e.scannerDeltas >= 2);

    const auto& scanner = e.state.at("scanner");
    CHECK(scanner.at("running") == false);
    CHECK(scanner.at("filesTotal") == 3);
    CHECK(scanner.at("filesDone") == 3);
    CHECK(scanner.at("currentFile").is_null());
    CHECK(scanner.at("lastSummary").at("found") == 3);
    CHECK(scanner.at("lastSummary").at("fromCache") == 0);
    CHECK(scanner.at("lastSummary").at("cancelled") == false);
    CHECK(scanner.at("lastSummary").at("failures").empty());

    const auto catalog = e.send(PluginsCatalog{});
    REQUIRE(catalog.ok);
    const auto plugins = json::parse(catalog.data).at("plugins");
    REQUIRE(plugins.size() == 3);
    CHECK(plugins[0].at("format") == "VST3");
    CHECK(plugins[0].at("vendor") == "FakeVendor");
    CHECK(plugins[0].at("absolutePath").get<std::string>().find(".vst3") != std::string::npos); // WS-089

    // plugins.list es el alias de plugins.catalog.
    CHECK(json::parse(e.send(PluginsList{}).data).at("plugins").size() == 3);

    // El plugin del fixture no esta en el catalogo ya escaneado: se marca como faltante, sin cargar nada.
    CHECK(e.state.at("plugins").at("pl2").at("missing") == true);

    // El estado local, reconstruido solo con deltas, coincide con un state.full recien pedido.
    const auto id = e.client.sendCommand(StateGet{});
    for (int i = 0; i < 20; ++i)
    {
        const auto message = e.client.receive(500ms);
        if (!message)
            continue;
        if (const auto* full = std::get_if<StateFull>(&*message))
        {
            CHECK(json::parse(full->state) == e.state);
            break;
        }
        e.absorb({*message});
    }
    (void)id;
}

TEST_CASE("Engine: a second scanner.start is refused while scanning and scanner.cancel stops it", "[engine][scanner]")
{
    const FakeRules rules("hang:b.vst3");
    ScannerEngine e;

    REQUIRE(e.send(ScannerStart{}).ok);
    const auto busy = e.send(ScannerStart{});
    CHECK_FALSE(busy.ok);
    REQUIRE(busy.error.has_value());
    CHECK(toString(busy.error->code) == "engine.busy");

    // Esperar a que el hijo llegue al archivo colgado, y cancelar.
    for (int i = 0; i < 100 && e.state.at("scanner").at("currentFile").is_null(); ++i)
        if (const auto message = e.client.receive(200ms))
            e.absorb({*message});
    CHECK(e.state.at("scanner").at("running") == true);
    REQUIRE(e.send(ScannerCancel{}).ok);
    REQUIRE(e.waitScanFinished());
    CHECK(e.state.at("scanner").at("lastSummary").at("cancelled") == true);
    CHECK(e.state.at("scanner").at("running") == false);

    // Cancelar sin escaneo en curso es inofensivo.
    CHECK(e.send(ScannerCancel{}).ok);
}

TEST_CASE("Engine: a crashing plugin shows up in lastSummary.failures", "[engine][scanner]")
{
    const FakeRules rules("crash:b.vst3");
    ScannerEngine e;
    REQUIRE(e.send(ScannerStart{}).ok);
    REQUIRE(e.waitScanFinished());
    const auto& summary = e.state.at("scanner").at("lastSummary");
    CHECK(summary.at("found") == 2);
    REQUIRE(summary.at("failures").size() == 1);
    CHECK(summary.at("failures")[0].at("reason") == "crashed");
    CHECK(summary.at("failures")[0].at("file").get<std::string>().find("b.vst3") != std::string::npos);
}

// --- WS-025 (b) ---
TEST_CASE("ws025b scanner: lastSummary.failures lists every kind of failure", "[engine][scanner][ws025b]")
{
    const FakeRules rules("notplugin:a.vst3;error:b.vst3;crash:c.vst3");
    ScannerEngine e;
    REQUIRE(e.send(ScannerStart{}).ok);
    REQUIRE(e.waitScanFinished());
    const auto& summary = e.state.at("scanner").at("lastSummary");
    CHECK(summary.at("found") == 0);
    REQUIRE(summary.at("failures").size() == 3);
    std::map<std::string, std::string> reasonByFile;
    for (const auto& failure : summary.at("failures"))
    {
        const auto file = failure.at("file").get<std::string>();
        reasonByFile[file.substr(file.find_last_of("/\\") + 1)] = failure.at("reason").get<std::string>();
    }
    CHECK(reasonByFile.at("a.vst3") == "notAPlugin");
    CHECK(reasonByFile.at("b.vst3") == "loadError");
    CHECK(reasonByFile.at("c.vst3") == "crashed");

    // Solo el que tira el proceso entra en la lista negra, con la misma grafia.
    const auto blacklist = json::parse(e.send(ScannerBlacklist{}).data).at("files");
    REQUIRE(blacklist.size() == 1);
    CHECK(blacklist[0].at("reason") == "crashed");
}

TEST_CASE("ws025b scanner: plugins that the scan cannot find are announced with a notice", "[engine][scanner][ws025b]")
{
    ScannerEngine e;
    REQUIRE(e.send(ScannerStart{}).ok);
    REQUIRE(e.waitScanFinished());
    // Los avisos viajan por el mismo socket: unos instantes mas para que lleguen si aun no estan.
    for (int i = 0; i < 4; ++i)
        if (const auto message = e.client.receive(200ms))
            e.absorb({*message});
    int missing = 0;
    for (const auto& notice : e.notices)
        if (notice.code == "session.pluginMissing")
        {
            ++missing;
            CHECK(notice.level == NoticeLevel::Warning);
            CHECK(notice.message.find("Falta ") == 0);
        }
    CHECK(missing == 2); // pl1 y pl2 del fixture no estan en el catalogo del escaneo de prueba
}
// --- fin WS-025 (b) ---
