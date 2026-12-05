// WS-013: catálogo, escáner y proceso hijo. Sin plugins reales: el hijo es backlinedsp-scan-fake-worker, que habla el
// mismo protocolo que `--scan-worker` pero describe archivos sintéticos y puede simular un crash o un cuelgue con la
// variable de entorno WS_SCAN_FAKE (ver FakeScanWorker.cpp). Sin dispositivos de audio ni ventanas.

#include "TestPlugin.h"
#include "TestTmp.h" // WS-278
#include "backlinedsp/plugins/ScanWorker.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"
#include "plugins/ScannerInternal.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <thread>

#if !defined(_WIN32)
#include <sys/stat.h>
#endif

using namespace backlinedsp;
using namespace backlinedsp::scan_detail;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace
{
/// WS_SCAN_FAKE mientras viva; los hijos lo heredan.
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
    FakeRules(const FakeRules&) = delete;
    FakeRules& operator=(const FakeRules&) = delete;
};

struct Listener final : ScanListener
{
    std::vector<ScanProgress> progress;
    std::optional<ScanSummary> summary;
    int finishedCalls = 0;

    void onScanProgress(const ScanProgress& p) override
    {
        progress.push_back(p);
    }
    void onScanFinished(const ScanSummary& s) override
    {
        summary = s;
        ++finishedCalls;
    }
};

struct Fixture
{
    Fixture()
    {
        static std::atomic<int> counter{0};
        root = fs::temp_directory_path() /
               ("ws013-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                std::to_string(counter++));
        pluginDir = root / "plugins";
        dataDir = root / "data";
        fs::create_directories(pluginDir);
        fs::create_directories(dataDir);
        reopen();
    }

    ~Fixture()
    {
        scanner.reset();
        catalog.reset();
        std::error_code ec;
        fs::remove_all(root, ec);
    }

    /// Catálogo y escáner nuevos sobre la misma carpeta de datos (como tras reiniciar la app).
    void reopen(std::chrono::milliseconds timeout = 30s)
    {
        scanner.reset();
        catalog = createPluginCatalog(dataDir);
        catalog->load();
        ScannerOptions options;
        options.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
        options.fileTimeout = timeout;
        options.formats = {{PluginFormatId::Vst3, {pluginDir}}};
        scanner = createScannerWith(*catalog, std::move(options));
        REQUIRE(scanner != nullptr);
    }

    fs::path touch(const std::string& relative, const std::string& content = "plugin")
    {
        const auto path = pluginDir / relative;
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary | std::ios::trunc) << content;
        return path;
    }

    CatalogImpl& impl()
    {
        return dynamic_cast<CatalogImpl&>(*catalog);
    }

    /// Bombea el escáner hasta que avisa del fin (o 60 s).
    static void waitFinished(PluginScanner& s, Listener& listener)
    {
        const auto deadline = std::chrono::steady_clock::now() + 60s;
        while (listener.finishedCalls == 0 && std::chrono::steady_clock::now() < deadline)
        {
            s.pump();
            std::this_thread::sleep_for(5ms);
        }
    }

    ScanSummary scan(ScanRequest request = {}, Listener* outListener = nullptr)
    {
        Listener local;
        Listener& listener = outListener ? *outListener : local;
        REQUIRE(scanner->start(request, listener));
        waitFinished(*scanner, listener);
        REQUIRE(listener.summary.has_value());
        CHECK_FALSE(scanner->isRunning());
        return *listener.summary;
    }

    static bool failed(const ScanSummary& summary, const fs::path& file, ScanFailure failure)
    {
        for (const auto& [path, reason] : summary.failures)
            if (path.filename() == file.filename() && reason == failure)
                return true;
        return false;
    }

    fs::path root;
    fs::path pluginDir;
    fs::path dataDir;
    std::unique_ptr<PluginCatalog> catalog;
    std::unique_ptr<PluginScanner> scanner;
};

PluginDescription synthetic(PluginFormatId format, const std::string& uid, const std::string& name,
                            const std::string& vendor, const std::string& version)
{
    PluginDescription d;
    d.ref.format = format;
    d.ref.uid = uid;
    d.ref.name = name;
    d.ref.vendor = vendor;
    d.ref.version = version;
    return d;
}
} // namespace

TEST_CASE("Scanner: the first scan describes every file and the second comes from the cache", "[scanner]")
{
    Fixture f;
    f.touch("a.vst3");
    f.touch("b.vst3");
    f.touch("Sub/c.vst3");
    f.touch("Sub/notes.txt");

    const auto first = f.scan();
    CHECK(first.found == 3);
    CHECK(first.fromCache == 0);
    CHECK(first.failures.empty());
    CHECK_FALSE(first.cancelled);
    CHECK(f.catalog->all().size() == 3);
    CHECK(fs::exists(f.dataDir / "catalog.json"));
    CHECK(fs::exists(f.dataDir / "catalog.key"));

    // Reinicio de la app: el catálogo se carga de disco y el hijo ni siquiera hace falta.
    f.reopen();
    {
        const FakeRules rules("crash:a.vst3;crash:b.vst3;crash:c.vst3");
        const auto second = f.scan();
        CHECK(second.found == 3);
        CHECK(second.fromCache == 3);
        CHECK(second.failures.empty());
    }
}

TEST_CASE("Scanner: a modified file is described again while the others come from the cache", "[scanner]")
{
    Fixture f;
    f.touch("a.vst3");
    const auto b = f.touch("b.vst3");
    f.touch("c.vst3");
    CHECK(f.scan().found == 3);

    f.touch("b.vst3", "plugin with a different size");
    const auto second = f.scan();
    CHECK(second.found == 3);
    CHECK(second.fromCache == 2);

    // El catalogo guarda la firma nueva: un tercer escaneo ya lo sirve de la cache.
    CHECK(f.scan().fromCache == 3);
    CHECK(fileSignature(b).size == static_cast<std::int64_t>(std::string("plugin with a different size").size()));
}

TEST_CASE("Scanner: a bundle folder is one plugin and changes when a file inside changes", "[scanner]")
{
    Fixture f;
    f.touch("Bundle.vst3/Contents/x86_64-win/Bundle.vst3", "binary");
    f.touch("Other.vst3");
    const auto first = f.scan();
    CHECK(first.found == 2);

    f.touch("Bundle.vst3/Contents/x86_64-win/Bundle.vst3", "binary changed");
    const auto second = f.scan();
    CHECK(second.found == 2);
    CHECK(second.fromCache == 1);
}

TEST_CASE("Scanner: rescanAll ignores the cache but keeps the blacklist", "[scanner]")
{
    Fixture f;
    f.touch("a.vst3");
    const auto bad = f.touch("bad.vst3");
    {
        const FakeRules rules("crash:bad.vst3");
        const auto first = f.scan();
        CHECK(first.found == 1);
        CHECK(Fixture::failed(first, bad, ScanFailure::Crashed));
    }
    REQUIRE(f.catalog->isBlacklisted(bad));

    ScanRequest request;
    request.rescanAll = true;
    const auto second = f.scan(request);
    CHECK(second.found == 1);
    CHECK(second.fromCache == 0);   // se volvio a describir a.vst3
    CHECK(second.failures.empty()); // bad.vst3 no se carga: sigue en la lista negra

    f.catalog->unblacklist(bad);
    request.rescanAll = false;
    const auto third = f.scan(request);
    CHECK(third.found == 2);
    CHECK(third.fromCache == 1);
}

TEST_CASE("Catalog: a broken signature discards the cache and a rescan rebuilds it", "[scanner][catalog]")
{
    Fixture f;
    f.touch("a.vst3");
    f.touch("b.vst3");
    CHECK(f.scan().found == 2);

    // Alguien edita catalog.json a mano: la firma ya no cuadra.
    auto catalogFile = f.dataDir / "catalog.json";
    std::string text;
    {
        std::ifstream in(catalogFile, std::ios::binary);
        std::ostringstream buffer;
        buffer << in.rdbuf();
        text = buffer.str();
    }
    const auto at = text.find("FakeVendor");
    REQUIRE(at != std::string::npos);
    text.replace(at, 10, "EvilVendor");
    std::ofstream(catalogFile, std::ios::binary | std::ios::trunc) << text;

    auto tampered = createPluginCatalog(f.dataDir);
    CHECK_FALSE(tampered->load());
    CHECK(tampered->all().empty());

    f.reopen();
    const auto rebuilt = f.scan();
    CHECK(rebuilt.found == 2);
    CHECK(rebuilt.fromCache == 0);
    for (const auto& d : f.catalog->all())
        CHECK(d.ref.vendor == "FakeVendor");

    // Sin la clave de instalacion tampoco se confia en la cache.
    f.scan(); // deja la cache valida
    fs::remove(f.dataDir / "catalog.key");
    auto withoutKey = createPluginCatalog(f.dataDir);
    CHECK_FALSE(withoutKey->load());
    CHECK(withoutKey->all().empty());
}

TEST_CASE("Scanner: a crashing plugin is Crashed and blacklisted and the scan goes on", "[scanner]")
{
    Fixture f;
    f.touch("a.vst3");
    const auto bad = f.touch("b-bad.vst3");
    f.touch("c.vst3");
    f.touch("d.vst3");

    const FakeRules rules("crash:b-bad.vst3");
    Listener listener;
    const auto summary = f.scan({}, &listener);
    CHECK(listener.finishedCalls == 1);
    CHECK(summary.found == 3);
    CHECK(summary.failures.size() == 1);
    CHECK(Fixture::failed(summary, bad, ScanFailure::Crashed));
    CHECK_FALSE(summary.cancelled);
    CHECK(f.catalog->isBlacklisted(bad));
    CHECK(f.catalog->all().size() == 3);
    REQUIRE_FALSE(listener.progress.empty());
    CHECK(listener.progress.back().filesDone == listener.progress.back().filesTotal);
    CHECK(listener.progress.back().filesTotal == 4);
}

TEST_CASE("Scanner: a hanging plugin is TimedOut after the limit and the scan goes on", "[scanner]")
{
    Fixture f;
    f.reopen(3000ms);
    f.touch("a.vst3");
    const auto hung = f.touch("z-hang.vst3");
    f.touch("b.vst3");

    const FakeRules rules("hang:z-hang.vst3");
    const auto t0 = std::chrono::steady_clock::now();
    const auto summary = f.scan();
    const auto elapsed = std::chrono::steady_clock::now() - t0;
    CHECK(summary.found == 2);
    CHECK(Fixture::failed(summary, hung, ScanFailure::TimedOut));
    CHECK(f.catalog->isBlacklisted(hung));
    CHECK(elapsed < 30s);
}

TEST_CASE("Catalog: the blacklist persists across instances and unblacklist saves", "[scanner][catalog]")
{
    Fixture f;
    const auto bad = f.touch("bad.vst3");
    f.touch("ok.vst3");
    {
        const FakeRules rules("crash:bad.vst3");
        f.scan();
    }
    CHECK(f.catalog->isBlacklisted(bad));
    CHECK(fs::exists(f.dataDir / "blacklist.json"));

    auto second = createPluginCatalog(f.dataDir);
    second->load();
    CHECK(second->isBlacklisted(bad));
    CHECK_FALSE(second->isBlacklisted(f.pluginDir / "ok.vst3"));

    second->unblacklist(bad);
    CHECK_FALSE(second->isBlacklisted(bad));
    auto third = createPluginCatalog(f.dataDir);
    third->load();
    CHECK_FALSE(third->isBlacklisted(bad));
}

TEST_CASE("Catalog: find looks up by format and uid", "[scanner][catalog]")
{
    Fixture f;
    f.touch("a.vst3");
    f.touch("b.vst3");
    f.scan();

    const auto all = f.catalog->all();
    REQUIRE(all.size() == 2);
    const auto found = f.catalog->find(PluginFormatId::Vst3, all[1].ref.uid);
    REQUIRE(found.has_value());
    CHECK(found->ref.name == all[1].ref.name);
    CHECK(found->absolutePath == all[1].absolutePath);
    CHECK_FALSE(f.catalog->find(PluginFormatId::Clap, all[1].ref.uid).has_value());
    CHECK_FALSE(f.catalog->find(PluginFormatId::Vst3, "no-such-uid").has_value());
}

TEST_CASE("Catalog: substitutesFor prefers the same format by version, then CLAP, VST3, AU", "[scanner][catalog]")
{
    Fixture f;
    auto& catalog = f.impl();
    const FileSignature sig{10, 10, true};
    catalog.store(f.pluginDir / "1.clap", sig, {synthetic(PluginFormatId::Clap, "clap-1", "Comp", "Acme", "1.0")});
    catalog.store(f.pluginDir / "2.vst3", sig, {synthetic(PluginFormatId::Vst3, "vst-20", "Comp", "Acme", "2.0")});
    catalog.store(f.pluginDir / "3.vst3", sig, {synthetic(PluginFormatId::Vst3, "vst-15", "Comp", "Acme", "1.5")});
    catalog.store(f.pluginDir / "4.component", sig,
                  {synthetic(PluginFormatId::AudioUnit, "au-1", "Comp", "Acme", "1.0")});
    catalog.store(f.pluginDir / "5.vst3", sig, {synthetic(PluginFormatId::Vst3, "vst-other", "Other", "Acme", "1.0")});
    catalog.store(f.pluginDir / "6.vst3", sig,
                  {synthetic(PluginFormatId::Vst3, "vst-vendor", "Comp", "Other Inc", "1.0")});

    PluginRef missing;
    missing.format = PluginFormatId::Vst3;
    missing.uid = "gone";
    missing.name = " comp ";
    missing.vendor = "ACME";
    missing.version = "1.0";

    const auto candidates = f.catalog->substitutesFor(missing);
    REQUIRE(candidates.size() == 4);
    CHECK(candidates[0].ref.uid == "vst-20"); // mismo formato, version mas nueva
    CHECK(candidates[1].ref.uid == "vst-15");
    CHECK(candidates[2].ref.uid == "clap-1"); // otro formato: CLAP > VST3 > AU
    CHECK(candidates[3].ref.uid == "au-1");

    // El propio plugin (mismo formato y uid) no es un sustituto: eso lo resuelve find().
    missing.uid = "vst-20";
    const auto others = f.catalog->substitutesFor(missing);
    REQUIRE(others.size() == 3);
    CHECK(others[0].ref.uid == "vst-15");
}

TEST_CASE("Scanner: cancel finishes with cancelled and does not blacklist the plugin in progress", "[scanner]")
{
    Fixture f;
    const auto slow = f.touch("a-hang.vst3");
    f.touch("b.vst3");

    const FakeRules rules("hang:a-hang.vst3");
    Listener listener;
    REQUIRE(f.scanner->start({}, listener));
    const auto deadline = std::chrono::steady_clock::now() + 30s;
    while (std::chrono::steady_clock::now() < deadline &&
           (listener.progress.empty() || listener.progress.back().currentFile.empty()))
    {
        f.scanner->pump();
        std::this_thread::sleep_for(5ms);
    }
    REQUIRE_FALSE(listener.progress.empty());
    CHECK(listener.progress.back().currentFile.find("a-hang.vst3") != std::string::npos);

    f.scanner->cancel();
    Fixture::waitFinished(*f.scanner, listener);
    REQUIRE(listener.summary.has_value());
    CHECK(listener.finishedCalls == 1);
    CHECK(listener.summary->cancelled);
    CHECK(listener.summary->failures.empty());
    CHECK_FALSE(f.catalog->isBlacklisted(slow));
    CHECK_FALSE(f.scanner->isRunning());
}

TEST_CASE("Scanner: onlyFiles scans just those files", "[scanner]")
{
    Fixture f;
    const auto a = f.touch("a.vst3");
    f.touch("b.vst3");
    const auto c = f.touch("c.vst3");

    ScanRequest request;
    request.onlyFiles = {a, c, f.pluginDir / "missing.vst3"};
    const auto summary = f.scan(request);
    CHECK(summary.found == 2);
    CHECK(f.catalog->all().size() == 2);
    // El archivo inexistente cuenta como fallo de carga, sin lista negra.
    CHECK(Fixture::failed(summary, f.pluginDir / "missing.vst3", ScanFailure::LoadError));
    CHECK_FALSE(f.catalog->isBlacklisted(f.pluginDir / "missing.vst3"));
}

TEST_CASE("Scanner: progress never goes backwards and ends at the total", "[scanner]")
{
    Fixture f;
    for (int i = 0; i < 6; ++i)
        f.touch("p" + std::to_string(i) + ".vst3");
    f.scan(); // cachea 6
    f.touch("p0.vst3", "changed 0");
    f.touch("p3.vst3", "changed 3");

    Listener listener;
    const FakeRules rules("slow:p0.vst3:50");
    f.scan({}, &listener);
    REQUIRE_FALSE(listener.progress.empty());
    int last = -1;
    for (const auto& p : listener.progress)
    {
        CHECK(p.filesDone >= last);
        CHECK(p.filesDone <= p.filesTotal);
        CHECK(p.filesTotal == 6);
        last = p.filesDone;
    }
    CHECK(listener.progress.back().filesDone == 6);
}

TEST_CASE("Scanner: a second start while scanning is refused", "[scanner]")
{
    Fixture f;
    f.touch("a-slow.vst3");
    const FakeRules rules("slow:a-slow.vst3:400");
    Listener listener;
    REQUIRE(f.scanner->start({}, listener));
    Listener other;
    CHECK_FALSE(f.scanner->start({}, other));
    CHECK(f.scanner->isRunning());
    Fixture::waitFinished(*f.scanner, listener);
    CHECK(listener.finishedCalls == 1);
    CHECK(other.finishedCalls == 0);
    CHECK(f.scan().found == 1); // y despues de terminar se puede lanzar otro
}

TEST_CASE("Scanner: files that are not plugins are cached and a load error is not", "[scanner]")
{
    Fixture f;
    const auto nope = f.touch("nope.vst3");
    const auto broken = f.touch("broken.vst3");
    f.touch("fine.vst3");
    {
        const FakeRules rules("notplugin:nope.vst3;error:broken.vst3");
        const auto first = f.scan();
        CHECK(first.found == 1);
        CHECK(Fixture::failed(first, nope, ScanFailure::NotAPlugin));
        CHECK(Fixture::failed(first, broken, ScanFailure::LoadError));
        CHECK_FALSE(f.catalog->isBlacklisted(nope));
        CHECK_FALSE(f.catalog->isBlacklisted(broken));
    }
    // nope.vst3 se sirve de la cache (sin cargarlo); broken.vst3 se reintenta y esta vez crashea.
    const FakeRules rules("crash:nope.vst3;crash:broken.vst3");
    const auto second = f.scan();
    CHECK_FALSE(Fixture::failed(second, nope, ScanFailure::Crashed));
    CHECK(Fixture::failed(second, broken, ScanFailure::Crashed));
}

TEST_CASE("Scanner: a worker that dies before it starts does not blacklist anything", "[scanner]")
{
    Fixture f;
    f.touch("a.vst3");
    f.touch("b.vst3");
    const FakeRules rules("startfail");
    const auto summary = f.scan();
    CHECK(summary.found == 0);
    CHECK(summary.failures.size() == 2);
    for (const auto& [path, reason] : summary.failures)
    {
        CHECK(reason == ScanFailure::LoadError);
        CHECK_FALSE(f.catalog->isBlacklisted(path));
    }
}

TEST_CASE("Scanner: garbage on stdout is ignored", "[scanner]")
{
    Fixture f;
    f.touch("a-noise.vst3");
    f.touch("b.vst3");
    const FakeRules rules("noise:a-noise.vst3");
    const auto summary = f.scan();
    CHECK(summary.found == 2);
    CHECK(summary.failures.empty());
}

TEST_CASE("Scanner: a missing worker executable fails the files without blacklisting", "[scanner]")
{
    Fixture f;
    f.touch("a.vst3");
    ScannerOptions options;
    options.workerExecutable = f.root / "no-such-worker.exe";
    options.formats = {{PluginFormatId::Vst3, {f.pluginDir}}};
    f.scanner = createScannerWith(*f.catalog, std::move(options));
    const auto summary = f.scan();
    CHECK(summary.found == 0);
    CHECK(summary.failures.size() == 1);
    CHECK_FALSE(f.catalog->isBlacklisted(f.pluginDir / "a.vst3"));
}

// --- WS-193 ---

TEST_CASE("ws193 scanner: a message with a wrong-typed field fails only that file and the scan goes on",
          "[scanner][ws193]")
{
    // 1 failure numerico, 2 lista, 3 objeto, 4 descriptions que no es lista, 5 failure nulo (ver FakeScanWorker.cpp).
    for (int kind = 1; kind <= 5; ++kind)
    {
        INFO("kind = " << kind);
        Fixture f;
        f.touch("a.vst3");
        const auto bad = f.touch("bad.vst3");
        f.touch("c.vst3");
        f.touch("d.vst3");
        const FakeRules rules("badmsg:bad.vst3:" + std::to_string(kind));
        Listener listener;
        const auto summary = f.scan({}, &listener);
        CHECK(summary.found == 3);
        CHECK_FALSE(summary.cancelled);
        CHECK(summary.failures.size() == 1);
        CHECK(Fixture::failed(summary, bad, ScanFailure::LoadError));
        CHECK_FALSE(f.catalog->isBlacklisted(bad));
        CHECK(f.catalog->all().size() == 3);
        CHECK(listener.progress.back().filesDone == 4);
    }
}

TEST_CASE("ws193 scanner: a damaged catalog gets one copy before the first scan overwrites it", "[scanner][ws193]")
{
    Fixture f;
    f.touch("a.vst3");
    const std::string damaged = "{\"version\":2,\"entries\":[{\"pa";
    std::ofstream(f.dataDir / "catalog.json", std::ios::binary | std::ios::trunc) << damaged;
    f.reopen(); // load() devuelve false y deja el archivo como estaba
    const auto copiesOf = [&]
    {
        std::vector<fs::path> result;
        for (const auto& entry : fs::directory_iterator(f.dataDir))
            if (entry.path().filename().string().rfind("catalog.json.damaged-", 0) == 0)
                result.push_back(entry.path());
        return result;
    };
    CHECK(copiesOf().empty());

    CHECK(f.scan().found == 1);
    const auto copies = copiesOf();
    REQUIRE(copies.size() == 1);
    {
        std::ifstream in(copies[0], std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        CHECK(text.str() == damaged);
    }
    CHECK(f.impl().loadWarnings().size() >= 2); // el aviso de carga y el de la copia

    // El catalogo nuevo es valido y un segundo escaneo no crea otra copia.
    auto reloaded = createPluginCatalog(f.dataDir);
    CHECK(reloaded->load());
    f.touch("b.vst3");
    CHECK(f.scan().found == 2);
    CHECK(copiesOf().size() == 1);
}

TEST_CASE("ws193 scanner: a healthy catalog never gets a damaged copy", "[scanner][ws193]")
{
    Fixture f;
    f.touch("a.vst3");
    CHECK(f.scan().found == 1);
    f.reopen();
    f.touch("b.vst3");
    CHECK(f.scan().found == 2);
    for (const auto& entry : fs::directory_iterator(f.dataDir))
        CHECK(entry.path().filename().string().find(".damaged-") == std::string::npos);
}

TEST_CASE("Worker: the TestPlugin is described correctly in process", "[scanner][worker]")
{
    const auto dir = fs::temp_directory_path() / "ws013-worker";
    fs::create_directories(dir);
    const auto list = dir / "list.txt";
    std::ofstream(list, std::ios::binary | std::ios::trunc) << "VST3\t" << (dir / "ws-test-plugin").string() << "\n"
                                                            << "VST3\t" << (dir / "other-file").string() << "\n";

    test::TestPluginFormat format;
    std::ostringstream out;
    const auto code =
        runScanWorkerWith(list, out, [&](PluginFormatId, const fs::path& file) { return format.describeFile(file); });
    CHECK(code == 0);

    std::vector<json> messages;
    std::istringstream lines(out.str());
    for (std::string line; std::getline(lines, line);)
        if (line.rfind(std::string(kLinePrefix), 0) == 0)
            messages.push_back(json::parse(line.substr(kLinePrefix.size())));
    REQUIRE(messages.size() == 6);
    CHECK(messages[0].contains("ready"));
    CHECK(messages[1].at("begin") == 0);
    REQUIRE(messages[2].contains("descriptions"));
    const auto description = descriptionFromJson(messages[2].at("descriptions").at(0));
    REQUIRE(description.has_value());
    CHECK(description->ref.uid == test::kTestPluginUid);
    CHECK(description->ref.name == "WS TestPlugin");
    CHECK(description->ref.vendor == "BacklineDSP");
    CHECK(description->ref.format == PluginFormatId::Vst3);
    CHECK(description->numInputs == 2);
    CHECK(description->numOutputs == 2);
    CHECK(messages[3].at("begin") == 1);
    CHECK(messages[4].at("failure") == "NotAPlugin");
    CHECK(messages[5].contains("done"));

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("Worker: an unreadable list returns 2 and writes nothing", "[scanner][worker]")
{
    std::ostringstream out;
    const auto code =
        runScanWorkerWith(fs::temp_directory_path() / "ws013-no-such-list.txt", out,
                          [](PluginFormatId, const fs::path&) { return std::vector<PluginDescription>{}; });
    CHECK(code == 2);
    CHECK(out.str().empty());
}

TEST_CASE("Catalog: description JSON round-trips and HMAC matches RFC 4231", "[scanner][catalog]")
{
    PluginDescription d = synthetic(PluginFormatId::Clap, "uid-1", "Nombre \xC3\xA1", "Vendor", "1.2.3");
    d.ref.path = "$CLAP/x.clap";
    d.category = "audio-effect";
    d.numInputs = 2;
    d.numOutputs = 2;
    d.hasEditor = true;
    d.isInstrument = true;
    d.acceptsMidi = true;
    d.absolutePath = "C:/x.clap";
    d.fileSize = 1234567890123LL;
    d.fileModifiedUnixMs = 1700000000000LL;
    d.sidechainChannels = 2;
    const auto back = descriptionFromJson(descriptionToJson(d));
    REQUIRE(back.has_value());
    CHECK(back->ref.format == d.ref.format);
    CHECK(back->ref.uid == d.ref.uid);
    CHECK(back->ref.name == d.ref.name);
    CHECK(back->ref.path == d.ref.path);
    CHECK(back->category == d.category);
    CHECK(back->hasEditor);
    CHECK(back->isInstrument);
    CHECK(back->acceptsMidi);
    CHECK(back->fileSize == d.fileSize);
    CHECK(back->fileModifiedUnixMs == d.fileModifiedUnixMs);
    CHECK(back->sidechainChannels == 2);

    // RFC 4231, caso 2.
    CHECK(hmacSha256Hex("Jefe", "what do ya want for nothing?") ==
          "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
}

// WS-240: las fechas de archivo del escáner (firma de la caché y fileModifiedUnixMs de CLAP) son milisegundos Unix
// reales también con libc++ (macOS), que no tiene clock_cast y antes caía en la rama sin conversión.
TEST_CASE("scan: file times are real Unix milliseconds", "[scanner][signature]")
{
    const auto unixNowMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    const auto fileNowMs = fileTimeToUnixMs(fs::file_time_type::clock::now());
    INFO("file_clock ahora -> " << fileNowMs << " ms; system_clock ahora -> " << unixNowMs << " ms");
    CHECK(std::llabs(fileNowMs - unixNowMs) < 5000);

    // Un archivo real: la firma da la fecha de modificación en ms Unix (en POSIX, la misma que stat()).
    const fs::path source(__FILE__);
    REQUIRE(fs::exists(source));
    const auto signature = fileSignature(source);
    REQUIRE(signature.exists);
    CHECK(signature.modifiedMs > 1577836800000LL); // posterior a 2020-01-01
    CHECK(signature.modifiedMs <= unixNowMs + 60000);
#if !defined(_WIN32)
    struct stat info{};
    REQUIRE(::stat(source.c_str(), &info) == 0);
#if defined(__APPLE__)
    const auto& modified = info.st_mtimespec;
#else
    const auto& modified = info.st_mtim;
#endif
    const auto statMs = static_cast<std::int64_t>(modified.tv_sec) * 1000 + modified.tv_nsec / 1000000;
    CHECK(signature.modifiedMs == statMs);
#endif
}

// WS-278: la lista de candidatos del escáner se escribe en BACKLINEDSP_SCRATCH_DIR (y el hijo hereda la variable).
TEST_CASE("Scanner: ws278 the candidate list goes to the scratch folder and not to the system temp folder",
          "[scanner][ws278]")
{
    const backlinedsp::testing::ScratchDir arena("ws278scan");
    const auto scratch = arena.folder("trabajo");
    const auto sys = backlinedsp::testing::testTmpSys();
    const auto previous = getEnv("BACKLINEDSP_SCRATCH_DIR");
    setEnv("BACKLINEDSP_SCRATCH_DIR", scratch.string());

    Fixture f;
    f.touch("a.vst3");
    f.touch("b.vst3");
    std::atomic<bool> stop{false};
    std::atomic<bool> inScratch{false};
    std::atomic<bool> inSystem{false};
    const auto has = [](const fs::path& dir)
    {
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
            if (it->path().filename().string().rfind("backlinedsp-scan-", 0) == 0)
                return true;
        return false;
    };
    std::thread watcher(
        [&]
        {
            while (!stop)
            {
                if (has(scratch))
                    inScratch = true;
                if (has(sys))
                    inSystem = true;
                std::this_thread::sleep_for(1ms);
            }
        });
    const auto result = f.scan();
    stop = true;
    watcher.join();
    if (previous.empty())
        unsetEnv("BACKLINEDSP_SCRATCH_DIR");
    else
        setEnv("BACKLINEDSP_SCRATCH_DIR", previous);

    CHECK(result.found == 2);
    CHECK(inScratch);
    CHECK_FALSE(inSystem);
    CHECK_FALSE(has(scratch)); // borra su lista al terminar
}
