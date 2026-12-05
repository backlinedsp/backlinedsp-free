// WS-068 (a): EngineOptions::editorDisplayProvider llega al host de editores. Un EngineImpl en proceso con audio
// simulado, un escáner de mentira (worker falso) y un formato que envuelve el TestPlugin con editor abre el editor con
// fullscreen=true en una pantalla virtual y `state.editors` publica ese display y su área útil. La ventana se crea
// fuera del escritorio real (pantallas virtuales a la derecha de las reales). Antes de abrirla se comprueba el primer
// plano por pid y la inactividad del usuario (WindowTestGate.h), fuera de las aserciones: si no se cumple, SKIP con el
// motivo. Nunca se pide el primer plano ni se simula entrada (regla del proyecto). Nombres ASCII (ctest/Windows).

#include "../plugins/TestPlugin.h"
#include "../plugins/clap/WindowTestGate.h"
#include "../protocol/Ws025Support.h"

#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/plugins/EditorDisplay.h"
#include "plugins/ScannerInternal.h"
#include "protocol/EngineClient.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
namespace fs = std::filesystem;

namespace
{
/// Dos pantallas virtuales a la derecha de todas las reales (píxeles lógicos de JUCE): la 0 no es la principal.
std::vector<EditorDisplay> virtualDisplays()
{
    const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds(false);
    const int base = total.getRight() + 600;
    std::vector<EditorDisplay> displays(2);
    displays[0] = {base, 100, 1000, 700, base, 100, 1000, 660, 1.0, false};
    displays[1] = {base + 1100, 100, 1200, 800, base + 1100, 100, 1200, 760, 2.0, true};
    return displays;
}

/// Formato VST3 de prueba: cualquier uid del catálogo falso instancia el TestPlugin con editor 400x300.
class EditorTestFormat final : public PluginFormat
{
public:
    EditorTestFormat()
    {
        options_.editorWidth = 400;
        options_.editorHeight = 300;
        options_.editorResizable = true;
    }
    PluginFormatId id() const noexcept override
    {
        return PluginFormatId::Vst3;
    }
    std::vector<fs::path> defaultSearchPaths() const override
    {
        return {};
    }
    std::vector<PluginDescription> describeFile(const fs::path&) override
    {
        return {};
    }
    void instantiate(const PluginDescription& description, const ProcessSetup& setup, InstantiateCallback done) override
    {
        auto real = description;
        real.ref.uid = std::string(test::kTestPluginUid);
        test::TestPluginFormat inner(PluginFormatId::Vst3, options_);
        inner.instantiate(real, setup, std::move(done));
    }

private:
    test::TestPlugin::Options options_;
};

/// Motor real con audio simulado cuyo hilo de test es el de mensajes de JUCE (bombea motor y JUCE a la vez).
struct DisplayRig
{
    explicit DisplayRig(EditorDisplayProvider provider)
    {
        auto session = routingSession();
        session.audio.sampleRate = 48000.0;
        session.audio.bufferSize = 64;
        session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
        session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
        const auto file = dataDir.path / "ws068.wstage";
        REQUIRE(saveSessionFile(file, session, false).ok);
        pluginDir = dataDir.path / "plugins-src";
        fs::create_directories(pluginDir);
        std::ofstream(pluginDir / "WS Editor Probe.vst3", std::ios::binary) << "plugin";

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = fs::path{};
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = [] { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
        options.pluginFormats = []
        {
            std::vector<std::unique_ptr<PluginFormat>> formats;
            formats.push_back(std::make_unique<EditorTestFormat>());
            return formats;
        };
        const auto dir = pluginDir;
        options.scannerFactory = [dir](PluginCatalog& catalog)
        {
            scan_detail::ScannerOptions scanner;
            scanner.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
            scanner.formats = {{PluginFormatId::Vst3, {dir}}};
            return scan_detail::createScannerWith(catalog, std::move(scanner));
        };
        options.editorDisplayProvider = std::move(provider);
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());

        EngineClient::Options clientOptions;
        clientOptions.port = started.port;
        clientOptions.token = discovery->token;
        std::atomic<bool> done{false};
        bool connected = false;
        std::thread connector(
            [&]
            {
                connected = client.connect(clientOptions, std::chrono::seconds(5));
                done = true;
            });
        while (!done)
            pumpOnce();
        connector.join();
        REQUIRE(connected);
    }

    ~DisplayRig()
    {
        client.close();
        engine->stop();
        engine.reset();
    }

    DisplayRig(const DisplayRig&) = delete;
    DisplayRig& operator=(const DisplayRig&) = delete;

    void pumpOnce()
    {
        engine->pump();
        juceRuntime.runFor(1);
    }

    void pumpFor(int ms)
    {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < end)
            pumpOnce();
    }

    /// Envía el comando y bombea hasta su `result`; los mensajes anteriores van a `seen`.
    Result call(const Command& command, std::vector<ServerMessage>* seen = nullptr)
    {
        const auto id = client.sendCommand(command);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (std::chrono::steady_clock::now() < deadline)
        {
            pumpOnce();
            while (auto message = client.receive(std::chrono::milliseconds(0)))
            {
                if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                    return *result;
                if (seen)
                    seen->push_back(std::move(*message));
            }
        }
        FAIL("sin result");
        return {};
    }

    json state()
    {
        std::vector<ServerMessage> seen;
        call(StateGet{}, &seen);
        for (const auto& message : seen)
            if (const auto* full = std::get_if<StateFull>(&message))
                return json::parse(full->state);
        FAIL("state.get sin state.full");
        return {};
    }

    /// Escanea el archivo de mentira y devuelve el uid del plugin descubierto (vacío si falla).
    std::string scanAndFindUid()
    {
        if (!call(ScannerStart{}).ok)
            return {};
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (std::chrono::steady_clock::now() < deadline)
        {
            pumpFor(50);
            const auto data = json::parse(call(PluginsCatalog{}).data);
            if (data.contains("plugins") && !data.at("plugins").empty())
            {
                const auto& first = data.at("plugins").at(0);
                return first.contains("ref") ? first.at("ref").at("uid").get<std::string>()
                                             : first.at("uid").get<std::string>();
            }
        }
        return {};
    }

    audio_detail::ScopedJuceRuntime juceRuntime; ///< primero: el último en destruirse
    DataDirGuard dataDir;
    fs::path pluginDir;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    EngineClient client;
};
} // namespace

TEST_CASE("ws068 options: the display provider is empty by default", "[ws068][nowindow][engine]")
{
    const EngineOptions options;
    CHECK_FALSE(static_cast<bool>(options.editorDisplayProvider));
    const EditorDisplay display;
    CHECK(display.scale == 1.0);
    CHECK_FALSE(display.primary);
}

#if defined(_WIN32)
TEST_CASE("ws068 engine: fullscreen on a virtual display is published in editors[]", "[ws068][window][engine]")
{
    // Guarda de ventanas ANTES de construir nada y fuera de las aserciones (regla del proyecto).
    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);

    DisplayRig rig(virtualDisplays);
    const auto displays = virtualDisplays();

    const auto uid = rig.scanAndFindUid();
    REQUIRE_FALSE(uid.empty());
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = uid;
    const auto load = rig.call(PluginLoad{ChannelId{1}, std::nullopt, ref});
    REQUIRE(load.ok);
    const auto nodeId = json::parse(load.data).at("nodeId").get<std::string>();
    const PluginId id{static_cast<std::uint32_t>(std::stoul(nodeId.substr(2)))};

    // La instancia se carga en diferido: esperar a que el motor publique el editor del plugin.
    bool hasEditor = false;
    for (int i = 0; i < 300 && !hasEditor; ++i)
    {
        rig.pumpFor(20);
        const auto plugins = rig.state().at("plugins");
        hasEditor = plugins.contains(nodeId) && plugins.at(nodeId).value("hasEditor", false);
    }
    REQUIRE(hasEditor);

    if (const auto blocker = test::windowTestBlocker(); !blocker.empty()) // otra vez: justo antes de abrir
        SKIP("ventana de prueba no abierta: " << blocker);
    const auto before = test::foregroundPid();
    EditorPlacement placement;
    placement.display = 0; // la virtual secundaria
    placement.fullscreen = true;
    const auto opened = rig.call(EditorOpen{id, placement, EditorFocus{false, 0}});
    REQUIRE(opened.ok);
    rig.pumpFor(150);

    const auto editor = rig.state().at("editors").at(nodeId);
    CHECK(editor.at("visibility") == "visible");
    CHECK(editor.at("display") == 0);
    CHECK(editor.at("fullscreen") == true);
    const auto bx = editor.at("bounds").at("x").get<int>();
    const auto by = editor.at("bounds").at("y").get<int>();
    const auto bw = editor.at("bounds").at("width").get<int>();
    const auto bh = editor.at("bounds").at("height").get<int>();
    const auto& d = displays[0];
    CHECK(bx >= d.userX);
    CHECK(by >= d.userY);
    CHECK(bx + bw <= d.userX + d.userWidth);
    CHECK(by + bh <= d.userY + d.userHeight);
    CHECK(bw >= d.userWidth - 40); // el área útil menos el marco nativo
    CHECK(bh >= d.userHeight - 80);
    if (before != test::thisPid())
        CHECK(test::foregroundPid() != test::thisPid()); // no se robó el primer plano

    REQUIRE(rig.call(EditorClose{id}).ok);
}
#endif
