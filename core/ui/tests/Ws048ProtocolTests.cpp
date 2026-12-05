// WS-048 (b): la fuente del protocolo contra el motor real (audio simulado, en el propio proceso): el presupuesto de
// latencia (session.set), el catálogo con latencia y plugin.load con la latencia real y el aviso plugin.latencyDiffers.
// El catálogo se siembra en la carpeta de datos del test con ws-test.clap (nunca los plugins del usuario). Sin
// hardware, sin ventanas y sin entrada simulada. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "Ws060aSupport.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "plugins/PluginCatalogImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace fs = std::filesystem;

namespace
{
constexpr const char* kStereoUid = "ws.test.clap.stereo"; // ws-test.clap: efecto estéreo con 32 muestras de latencia

/// Motor real con audio simulado, el catálogo sembrado con ws-test.clap y la fuente conectada.
struct LatencyRig
{
    explicit LatencyRig(int catalogLatency48k = 32, bool varies = false)
    {
        auto session = ws060a::simulatedSession();
        // El canal 1 pasa a estéreo: ws.test.clap.stereo no acepta un canal mono.
        REQUIRE_FALSE(session.channels.empty());
        session.channels.front().in = {1, 2};
        session.channels.front().out = {1, 2};
        const auto file = dataDir.path / "ws048b.wstage";
        REQUIRE(saveSessionFile(file, session, false).ok);

        // Catálogo en la carpeta de datos antes de arrancar el motor (el mismo formato que escribe el escáner).
        fs::create_directories(dataDir.path / "plugins");
        {
            scan_detail::CatalogImpl catalog(dataDir.path / "plugins");
            PluginDescription description;
            description.ref = {PluginFormatId::Clap, kStereoUid, "WS TestClap Stereo",
                               "BacklineDSP",        "1.0",      fs::path(WS_TEST_CLAP).string()};
            description.absolutePath = fs::path(WS_TEST_CLAP).string();
            description.numInputs = 2;
            description.numOutputs = 2;
            description.latencySamples48k = catalogLatency48k;
            description.latencyVariesWithBuffer = varies;
            catalog.store(fs::path(WS_TEST_CLAP), {1, 2, true}, {description});
            REQUIRE(catalog.save());
        }

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = ws060a::nextPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = fs::path{};
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = []() -> std::unique_ptr<AudioEngine>
        { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());

        source.setOutcomeListener([this](const CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.connect("127.0.0.1", started.port, discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
        REQUIRE(waitFor([&] { return !source.catalog().empty(); }));
    }

    ~LatencyRig()
    {
        source.disconnect();
        engine->stop();
        engine.reset();
    }

    LatencyRig(const LatencyRig&) = delete;
    LatencyRig& operator=(const LatencyRig&) = delete;

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = std::chrono::seconds(10))
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline)
        {
            engine->pump();
            juce.runFor(1);
            clock += 0.01;
            source.update(clock);
            if (done())
                return true;
        }
        return false;
    }

    /// Deja pasar `ms` bombeando (por si llega algo que no se espera).
    void settle(int ms = 300)
    {
        (void)waitFor([] { return false; }, std::chrono::milliseconds(ms));
    }

    const CommandOutcome* outcomeOf(const std::string& type) const
    {
        for (auto it = outcomes.rbegin(); it != outcomes.rend(); ++it)
            if (it->type == type)
                return &*it;
        return nullptr;
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el último en destruirse
    testing::DataDirGuard dataDir;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    ProtocolRackSource source;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
};
} // namespace

TEST_CASE("ws048b sim: the catalog carries the measured latency and the varies flag", "[ws048b][protocol][library]")
{
    LatencyRig rig(192, true);
    REQUIRE(rig.source.catalog().size() == 1);
    const auto& plugin = rig.source.catalog().front();
    CHECK(plugin.ref.uid == kStereoUid);
    CHECK(plugin.latencySamples48k == 192);
    CHECK(plugin.latencyVariesWithBuffer);
    CHECK(latencyLabel(plugin) == "4,0 ms");
}

TEST_CASE("ws048b sim: setLatencyBudgetMs sends session.set and the budget comes back in the state",
          "[ws048b][protocol][budget]")
{
    LatencyRig rig;
    CHECK(rig.source.state().latencyBudgetMs == 0.0f);
    REQUIRE(rig.source.setLatencyBudgetMs(5.0f) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().latencyBudgetMs == 5.0f; }));
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("session.set") != nullptr; }));
    CHECK(rig.outcomeOf("session.set")->result == CommandResult::Ok);

    // Mismo valor: la fuente lo dice sin molestar al motor. Fuera de rango: no sale.
    CHECK(rig.source.setLatencyBudgetMs(5.0f) == CommandResult::NoChange);
    CHECK(rig.source.setLatencyBudgetMs(-2.0f) == CommandResult::Invalid);
    CHECK(rig.source.setLatencyBudgetMs(5000.0f) == CommandResult::Invalid);

    REQUIRE(rig.source.setLatencyBudgetMs(0.0f) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().latencyBudgetMs == 0.0f; }));
}

TEST_CASE("ws048b sim: the budget is read-only in SHOW mode and editable again after it", "[ws048b][protocol][budget]")
{
    LatencyRig rig;
    REQUIRE(rig.source.setLatencyBudgetMs(3.0f) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().latencyBudgetMs == 3.0f; }));

    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    CHECK(rig.source.setLatencyBudgetMs(8.0f) == CommandResult::Locked);
    rig.settle(150);
    CHECK(rig.source.state().latencyBudgetMs == 3.0f);

    REQUIRE(rig.source.setShowMode(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().showMode; }));
    CHECK(rig.source.setLatencyBudgetMs(8.0f) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().latencyBudgetMs == 8.0f; }));
}

TEST_CASE("ws048b sim: plugin.load answers with the real latency and stays quiet when the catalog agrees",
          "[ws048b][protocol][load]")
{
    LatencyRig rig(32);
    const auto ref = rig.source.catalog().front().ref;
    REQUIRE(rig.source.addPlugin(ChannelId{1}, ref, 0) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("plugin.load") != nullptr; }));
    const auto* load = rig.outcomeOf("plugin.load");
    INFO(load->errorCode << ": " << load->message);
    REQUIRE(load->result == CommandResult::Ok);
    const auto data = nlohmann::json::parse(load->data);
    CHECK(data.at("latencySamples") == 32);
    rig.settle();
    CHECK(rig.outcomeOf("notice") == nullptr);
}

TEST_CASE("ws048b sim: a catalog latency far from the real one reaches the UI as a notice outcome",
          "[ws048b][protocol][load]")
{
    LatencyRig rig(500);
    const auto ref = rig.source.catalog().front().ref;
    REQUIRE(rig.source.addPlugin(ChannelId{1}, ref, 0) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("plugin.load") != nullptr; }));
    INFO(rig.outcomeOf("plugin.load")->errorCode << ": " << rig.outcomeOf("plugin.load")->message);
    REQUIRE(rig.outcomeOf("plugin.load")->result == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("notice") != nullptr; }));
    const auto* notice = rig.outcomeOf("notice");
    CHECK(notice->errorCode == "plugin.latencyDiffers");
    CHECK(notice->result == CommandResult::NoChange);
    CHECK(notice->message.find("32") != std::string::npos);
    CHECK(notice->message.find("500") != std::string::npos);
    // El result del comando sigue su camino con la latencia real, no con la del catálogo.
    const auto* load = rig.outcomeOf("plugin.load");
    REQUIRE(load != nullptr);
    CHECK(nlohmann::json::parse(load->data).at("latencySamples") == 32);
}
