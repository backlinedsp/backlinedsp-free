// WS-048 (a): latencia medida por el escáner. La sonda con instancias de prueba (TestPlugin, un stub y ws-test.clap),
// el proceso escáner en proceso, el JSON de la descripción y la caché del catálogo (versión 2 y lectura de la 1).
// Sin plugins instalados, sin ventanas ni dispositivos. Nombres en ASCII (ctest/Windows).

#include "../graph/FakePlugin.h"
#include "TestPlugin.h"
#include "audio/JuceRuntime.h"
#include "backlinedsp/plugins/ScanWorker.h"
#include "plugins/LatencyProbe.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"
#include "plugins/clap/ClapPluginFormat.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <memory>
#include <sstream>

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using backlinedsp::audio_detail::ScopedJuceRuntime;
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace
{
/// Instancia mínima con latencia a medida: lo justo para probar la sonda sin JUCE.
class StubInstance final : public PluginInstance
{
public:
    struct Behaviour
    {
        bool rejectPrepare = false;
        bool latencyFollowsBlock = false; ///< la latencia es el tamaño de bloque preparado
        int latencyAfterPrepare = 0;
        int latencyAfterProcess = 0; ///< si es mayor, el plugin la publica tarde (tras el primer bloque)
    };

    explicit StubInstance(Behaviour behaviour) : behaviour_(behaviour)
    {
    }

    const PluginDescription& description() const noexcept override
    {
        return description_;
    }
    ParameterModel& parameters() noexcept override
    {
        return parameters_;
    }
    bool prepare(const ProcessSetup& setup) override
    {
        ++prepareCalls;
        lastBlock = setup.maxBlockSize;
        lastSidechain = setup.sidechainChannels;
        if (behaviour_.rejectPrepare)
            return false;
        processed_ = false;
        prepared_ = true;
        return true;
    }
    void release() override
    {
        prepared_ = false;
        ++releaseCalls;
    }
    void process(AudioBlock&, std::span<const ParamEvent>) noexcept override
    {
        processed_ = true;
    }
    int latencySamples() const noexcept override
    {
        if (!prepared_)
            return 0;
        const int base = behaviour_.latencyFollowsBlock ? lastBlock : behaviour_.latencyAfterPrepare;
        return processed_ ? std::max(base, behaviour_.latencyAfterProcess) : base;
    }
    std::optional<PluginState> getState() override
    {
        return std::nullopt;
    }
    bool setState(const PluginState&) override
    {
        return false;
    }
    bool hasEditor() const override
    {
        return false;
    }

    int prepareCalls = 0;
    int releaseCalls = 0;
    int lastBlock = 0;
    int lastSidechain = 0;
    [[nodiscard]] bool prepared() const noexcept
    {
        return prepared_;
    }

private:
    Behaviour behaviour_;
    PluginDescription description_;
    test::NullParameterModel parameters_;
    bool prepared_ = false;
    bool processed_ = false;
};

/// TestPlugin con las opciones dadas, ya envuelto como PluginInstance (como lo hace el formato real al describir).
std::unique_ptr<PluginInstance> makeTestPlugin(test::TestPlugin::Options options)
{
    test::TestPluginFormat format(PluginFormatId::Vst3, options);
    std::unique_ptr<PluginInstance> created;
    format.instantiate(test::testPluginDescription(), ProcessSetup{},
                       [&](std::unique_ptr<PluginInstance> instance, std::string) { created = std::move(instance); });
    REQUIRE(created != nullptr);
    return created;
}

PluginDescription sample(const std::string& uid, int latency)
{
    PluginDescription d;
    d.ref.format = PluginFormatId::Clap;
    d.ref.uid = uid;
    d.ref.name = uid;
    d.ref.vendor = "V";
    d.ref.version = "1";
    d.latencySamples48k = latency;
    return d;
}

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

struct TempDir
{
    TempDir()
    {
        static int counter = 0;
        path = fs::temp_directory_path() /
               ("ws048-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                std::to_string(counter++));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    fs::path path;
};

/// Reescribe catalog.json como lo habría dejado otra versión: `version` y firma recalculada con la clave de la
/// instalación. `strip` quita los campos de latencia de cada descripción (el formato 1 no los tenía).
void rewriteCatalog(const fs::path& dir, int version, bool strip)
{
    auto document = json::parse(readAll(dir / "catalog.json"));
    if (strip)
        for (auto& entry : document["entries"])
            for (auto& description : entry["descriptions"])
            {
                description.erase("latency48k");
                description.erase("latencyVaries");
            }
    auto key = readAll(dir / "catalog.key");
    while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back())))
        key.pop_back();
    const json signedPart{{"version", version}, {"entries", document["entries"]}};
    document["version"] = version;
    document["signature"] =
        scan_detail::hmacSha256Hex(key, signedPart.dump(-1, ' ', false, json::error_handler_t::replace));
    std::ofstream(dir / "catalog.json", std::ios::binary | std::ios::trunc)
        << document.dump(-1, ' ', false, json::error_handler_t::replace);
}

void storeTwo(scan_detail::CatalogImpl& catalog, const fs::path& dir)
{
    catalog.store(dir / "a.clap", {10, 20, true}, {sample("uid-a", 128)});
    catalog.store(dir / "b.clap", {11, 21, true}, {sample("uid-b1", 0), sample("uid-b2", -1)});
    REQUIRE(catalog.save());
}
} // namespace

TEST_CASE("ws048 probe: a TestPlugin with known latency is measured at 48k and left released", "[ws048][probe]")
{
    ScopedJuceRuntime runtime;
    test::TestPlugin::Options options;
    options.latencyAfterPrepare = 37;
    auto instance = makeTestPlugin(options);
    const auto result = probeLatency(*instance);
    CHECK(result.samples == 37);
    CHECK_FALSE(result.varies);

    test::TestPlugin::Options none;
    auto silent = makeTestPlugin(none);
    CHECK(probeLatency(*silent).samples == 0); // 0 es una medida valida, no "sin medir"
}

TEST_CASE("ws048 probe: a plugin that refuses the probe layout gives -1", "[ws048][probe]")
{
    StubInstance::Behaviour behaviour;
    behaviour.rejectPrepare = true;
    StubInstance stub(behaviour);
    const auto result = probeLatency(stub);
    CHECK(result.samples == -1);
    CHECK_FALSE(result.varies);
    CHECK(stub.prepareCalls == 1); // no insiste con el segundo tamano de bloque
}

TEST_CASE("ws048 probe: latency that follows the buffer size is flagged as varying", "[ws048][probe]")
{
    StubInstance::Behaviour behaviour;
    behaviour.latencyFollowsBlock = true;
    StubInstance stub(behaviour);
    const auto result = probeLatency(stub);
    CHECK(result.samples == kLatencyProbeBlock);
    CHECK(result.varies);
    CHECK(stub.prepareCalls == 2);
    CHECK(stub.releaseCalls == 2);
    CHECK_FALSE(stub.prepared());
}

TEST_CASE("ws048 probe: a latency published after the first block is picked up", "[ws048][probe]")
{
    StubInstance::Behaviour behaviour;
    behaviour.latencyAfterPrepare = 0;
    behaviour.latencyAfterProcess = 50;
    StubInstance stub(behaviour);
    const auto result = probeLatency(stub);
    CHECK(result.samples == 50);
    CHECK_FALSE(result.varies);
}

TEST_CASE("ws048 probe: a plugin with sidechain is prepared with its key bus", "[ws048][probe]")
{
    ScopedJuceRuntime runtime;
    test::TestPlugin::Options options;
    options.sidechain = true;
    options.latencyAfterPrepare = 21;
    auto instance = makeTestPlugin(options);
    auto description = test::testPluginDescription();
    description.sidechainChannels = 2;
    probeLatencyInto(*instance, description);
    CHECK(description.latencySamples48k == 21);
    CHECK_FALSE(description.latencyVariesWithBuffer);

    StubInstance stub({});
    probeLatency(stub, 2);
    CHECK(stub.lastSidechain == 2);
}

TEST_CASE("ws048 clap: ws-test.clap descriptions carry the measured latency", "[ws048][probe][clap]")
{
    const auto file = fs::path(WS_TEST_CLAP).lexically_normal();
    const auto described = describeClapFile(file, false);
    REQUIRE(described.size() == 3);
    CHECK(described[0].description.latencySamples48k == 0);
    CHECK(described[1].description.latencySamples48k == 0);
    CHECK(described[2].description.latencySamples48k == 32);
    for (const auto& item : described)
        CHECK_FALSE(item.description.latencyVariesWithBuffer);
}

TEST_CASE("ws048 worker: the scan worker line carries the latency of the described plugin", "[ws048][worker]")
{
    ScopedJuceRuntime runtime;
    TempDir dir;
    const auto list = dir.path / "list.txt";
    std::ofstream(list, std::ios::binary | std::ios::trunc)
        << "VST3\t" << (dir.path / "ws-test-plugin").string() << "\n";

    test::TestPlugin::Options options;
    options.latencyAfterPrepare = 96;
    auto instance = makeTestPlugin(options);
    std::ostringstream out;
    const auto code = runScanWorkerWith(list, out,
                                        [&](PluginFormatId, const fs::path&)
                                        {
                                            auto description = test::testPluginDescription();
                                            probeLatencyInto(*instance, description);
                                            return std::vector<PluginDescription>{description};
                                        });
    CHECK(code == 0);

    std::optional<PluginDescription> parsed;
    std::istringstream lines(out.str());
    for (std::string line; std::getline(lines, line);)
        if (line.rfind(std::string(scan_detail::kLinePrefix), 0) == 0)
        {
            const auto message = json::parse(line.substr(scan_detail::kLinePrefix.size()));
            if (message.contains("descriptions"))
                parsed = scan_detail::descriptionFromJson(message.at("descriptions").at(0));
        }
    REQUIRE(parsed.has_value());
    CHECK(parsed->latencySamples48k == 96);
    CHECK_FALSE(parsed->latencyVariesWithBuffer);
}

TEST_CASE("ws048 json: latency round-trips and a description without it reads as -1", "[ws048][catalog]")
{
    auto d = sample("uid-1", 256);
    d.latencyVariesWithBuffer = true;
    const auto back = scan_detail::descriptionFromJson(scan_detail::descriptionToJson(d));
    REQUIRE(back.has_value());
    CHECK(back->latencySamples48k == 256);
    CHECK(back->latencyVariesWithBuffer);

    auto old = scan_detail::descriptionToJson(d);
    old.erase("latency48k");
    old.erase("latencyVaries");
    const auto legacy = scan_detail::descriptionFromJson(old);
    REQUIRE(legacy.has_value());
    CHECK(legacy->latencySamples48k == -1);
    CHECK_FALSE(legacy->latencyVariesWithBuffer);

    CHECK(PluginDescription{}.latencySamples48k == -1); // por defecto: sin medir
}

TEST_CASE("ws048 catalog: the cache is written as version 2 and keeps the latency", "[ws048][catalog]")
{
    TempDir dir;
    {
        scan_detail::CatalogImpl catalog(dir.path);
        storeTwo(catalog, dir.path);
    }
    CHECK(json::parse(readAll(dir.path / "catalog.json")).at("version") == 2);

    scan_detail::CatalogImpl reopened(dir.path);
    REQUIRE(reopened.load());
    const auto b2 = reopened.find(PluginFormatId::Clap, "uid-b2");
    const auto a = reopened.find(PluginFormatId::Clap, "uid-a");
    REQUIRE(a.has_value());
    REQUIRE(b2.has_value());
    CHECK(a->latencySamples48k == 128);
    CHECK(reopened.find(PluginFormatId::Clap, "uid-b1")->latencySamples48k == 0);
    CHECK(b2->latencySamples48k == -1);
    CHECK(reopened.all().size() == 3);
}

TEST_CASE("ws048 catalog: a version 1 cache loads without losing entries and without forcing a rescan",
          "[ws048][catalog]")
{
    TempDir dir;
    {
        scan_detail::CatalogImpl catalog(dir.path);
        storeTwo(catalog, dir.path);
    }
    rewriteCatalog(dir.path, 1, true);

    scan_detail::CatalogImpl legacy(dir.path);
    REQUIRE(legacy.load()); // la firma de la version 1 sigue valiendo
    CHECK(legacy.all().size() == 3);
    for (const auto& description : legacy.all())
        CHECK(description.latencySamples48k == -1);

    // La firma de cada archivo sobrevive: el escaneo normal lo toma de la cache en vez de describirlo otra vez.
    const auto snapshot = legacy.cacheSnapshot();
    REQUIRE(snapshot.size() == 2);
    const auto at = snapshot.find(scan_detail::pathKey(dir.path / "a.clap"));
    REQUIRE(at != snapshot.end());
    CHECK(at->second.signature == scan_detail::FileSignature{10, 20, true});
    CHECK(at->second.plugins == 1);

    // Al guardar de nuevo queda en version 2 y se vuelve a leer.
    legacy.store(dir.path / "c.clap", {1, 2, true}, {sample("uid-c", 64)});
    REQUIRE(legacy.save());
    CHECK(json::parse(readAll(dir.path / "catalog.json")).at("version") == 2);
    scan_detail::CatalogImpl again(dir.path);
    REQUIRE(again.load());
    CHECK(again.all().size() == 4);
    CHECK(again.find(PluginFormatId::Clap, "uid-c")->latencySamples48k == 64);
}

TEST_CASE("ws048 catalog: a cache from a newer version or with a wrong signature is discarded", "[ws048][catalog]")
{
    TempDir dir;
    {
        scan_detail::CatalogImpl catalog(dir.path);
        storeTwo(catalog, dir.path);
    }
    rewriteCatalog(dir.path, 3, false);
    scan_detail::CatalogImpl future(dir.path);
    CHECK_FALSE(future.load());
    CHECK(future.all().empty());

    // Version 1 declarada pero firmada como 2: no cuadra.
    rewriteCatalog(dir.path, 2, false);
    auto document = json::parse(readAll(dir.path / "catalog.json"));
    document["version"] = 1;
    std::ofstream(dir.path / "catalog.json", std::ios::binary | std::ios::trunc) << document.dump();
    scan_detail::CatalogImpl mismatched(dir.path);
    CHECK_FALSE(mismatched.load());
}
