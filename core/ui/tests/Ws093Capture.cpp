// WS-093: capturas SIN ventana. (1) El cajón de la biblioteca con miniaturas REALES: el motor real en proceso (carpeta
// de datos temporal, puertos propios, audio simulado, escáner de mentira con cinco plugins sintéticos) sirve por
// `plugin.thumbnail {ref}` los JPEG de catálogo que se dejaron antes en `<datos>/thumbnails/` (lo que guarda el motor
// al ver el editor de un plugin). (2) Ajustes › Apariencia con «Reducir movimiento», sobre el motor simulado. No roba
// el primer plano, no abre dispositivos reales ni simula entrada. No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws093-capture <directorio-de-salida>

#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/plugins/PluginFormat.h"
#include "backlinedsp/protocol/ProtocolServer.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "plugins/ScannerInternal.h"
#include "plugins/ThumbnailStore.h"
#include "protocol/Env.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>
#include <thread>

#ifndef WS_FAKE_WORKER_EXE
#define WS_FAKE_WORKER_EXE ""
#endif
#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace fs = std::filesystem;

namespace
{
void save(juce::Component& c, const juce::File& file)
{
    const auto image = c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << "\n";
}

std::string fakeUid(const std::string& stem)
{
    const std::string format(toString(PluginFormatId::Vst3));
    const auto a = std::hash<std::string>{}(stem + format);
    const auto b = std::hash<std::string>{}(format + "#" + stem);
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%016llX%016llX", static_cast<unsigned long long>(a),
                  static_cast<unsigned long long>(b));
    return buffer;
}

/// Una «ventana de plugin» sintética (4:3): barra de título, un par de perillas y un medidor, con el tono de cada
/// semilla.
std::string makeJpeg(int seed)
{
    const int w = 640;
    const int h = 480;
    juce::Image image(juce::Image::RGB, w, h, true);
    {
        juce::Graphics g(image);
        const float hue = static_cast<float>(seed) * 0.17f;
        g.fillAll(juce::Colour::fromHSV(hue, 0.35f, 0.22f, 1.0f));
        g.setColour(juce::Colour::fromHSV(hue, 0.6f, 0.45f, 1.0f));
        g.fillRect(0, 0, w, 44);
        g.setColour(juce::Colours::white.withAlpha(0.85f));
        g.setFont(24.0f);
        g.drawText("Plugin " + juce::String(seed), 16, 6, 300, 32, juce::Justification::centredLeft);
        for (int i = 0; i < 4; ++i)
        {
            const float cx = 110.0f + 140.0f * static_cast<float>(i);
            g.setColour(juce::Colour::fromHSV(hue + 0.08f * static_cast<float>(i), 0.7f, 0.85f, 1.0f));
            g.fillEllipse(cx - 46.0f, 150.0f, 92.0f, 92.0f);
            g.setColour(juce::Colours::black.withAlpha(0.6f));
            g.drawLine(cx, 196.0f, cx + 30.0f * static_cast<float>(i - 1), 160.0f, 5.0f);
        }
        g.setColour(juce::Colours::white.withAlpha(0.25f));
        g.fillRoundedRectangle(60.0f, 330.0f, 520.0f, 60.0f, 8.0f);
        g.setColour(juce::Colour::fromHSV(hue + 0.3f, 0.8f, 0.9f, 1.0f));
        g.fillRoundedRectangle(60.0f, 330.0f, 120.0f + 60.0f * static_cast<float>(seed % 5), 60.0f, 8.0f);
    }
    juce::MemoryOutputStream out;
    juce::JPEGImageFormat format;
    format.setQuality(0.8f);
    format.writeImageToStream(image, out);
    return {static_cast<const char*>(out.getData()), out.getDataSize()};
}

struct InProcessEngine
{
    explicit InProcessEngine(const fs::path& scratch)
    {
        fs::create_directories(scratch / "data" / "thumbnails");
        fs::create_directories(scratch / "vst3");
        setEnv("BACKLINEDSP_DATA_DIR", (scratch / "data").string());
        const char* names[] = {"Pro-Q 3@FabFilter@3.2", "TDR Nova@Tokyo Dawn Labs@2.0", "Rev Plate@Valhalla DSP@1.4",
                               "Comp 76@Arturia@1.0", "Delay Tape@Soundtoys@5.1"};
        int seed = 1;
        for (const auto* stem : names)
        {
            std::ofstream(scratch / "vst3" / (std::string(stem) + ".vst3"), std::ios::binary) << "plugin";
            if (seed != 4) // «Comp 76» no tiene miniatura guardada: se queda con el glifo
            {
                const auto file = scratch / "data" / "thumbnails" /
                                  (plugins_detail::thumbnailFileStem(PluginFormatId::Vst3, fakeUid(stem)) + ".jpg");
                std::ofstream(file, std::ios::binary) << makeJpeg(seed);
            }
            ++seed;
        }
        EngineOptions options;
        options.product = "BacklineDSP Free";
        options.appVersion = "0.1.0";
        options.sessionFile = fs::path(BACKLINEDSP_RACK_FIXTURE);
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = [] { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
        options.pluginFormats = [] { return std::vector<std::unique_ptr<PluginFormat>>{}; };
        options.remoteUiDirectory = fs::path{};
        options.firstPort = 38910;
        options.lastPort = 38919;
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = EditionLimits::unlimited();
        const auto dir = scratch / "vst3";
        options.scannerFactory = [dir](PluginCatalog& catalog)
        {
            scan_detail::ScannerOptions scanner;
            scanner.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
            scanner.formats = {{PluginFormatId::Vst3, {dir}}};
            return scan_detail::createScannerWith(catalog, std::move(scanner));
        };
        engine = createEngine(options);
        started = engine->start();
        if (started.ok)
            discovery = readDiscoveryFile();
    }
    ~InProcessEngine()
    {
        if (engine)
            engine->stop();
    }
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
};

bool pumpUntil(InProcessEngine& engine, ProtocolRackSource& source, double& clock, const std::function<bool()>& done,
               int seconds = 20)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (std::chrono::steady_clock::now() < deadline)
    {
        engine.engine->pump();
        juce::MessageManager::getInstance()->runDispatchLoopUntil(1);
        clock += 0.01;
        source.update(clock);
        if (done())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
    return false;
}

int captureDrawer(const juce::File& out)
{
    const auto scratch = fs::temp_directory_path() / "ws093-capture";
    std::error_code ignored;
    fs::remove_all(scratch, ignored);
    InProcessEngine engine(scratch);
    if (!engine.started.ok || !engine.discovery)
    {
        std::cerr << "el motor de prueba no arranco\n";
        return 1;
    }
    ProtocolRackSource source;
    source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
    double clock = 0.0;
    if (!pumpUntil(engine, source, clock, [&] { return source.hasState(); }, 30))
    {
        std::cerr << "no hubo estado\n";
        return 1;
    }
    source.startScan(false);
    if (!pumpUntil(
            engine, source, clock,
            [&] { return source.scanner().lastSummary.has_value() && source.catalog().size() >= 5; }, 30))
    {
        std::cerr << "el escaneo no termino\n";
        return 1;
    }
    int withImage = 0;
    for (const auto& p : source.catalog())
        if (source.catalogThumbnailRevision(p.ref) != 0)
            ++withImage;
    std::cout << "catalogo: " << source.catalog().size() << " tipos, " << withImage << " con miniatura publicada\n";

    for (const auto density : {Density::Normal, Density::Touch})
    {
        RackViewOptions options;
        options.density = density;
        options.theme = ThemeMode::Dark;
        options.animate = false;
        RackView rack(source, options);
        rack.setPluginLibrary(&source, {});
        rack.setSize(1366, density == Density::Touch ? 900 : 800);
        rack.showPlugins(true);
        auto* library = rack.pluginsView();
        library->refresh();
        const juce::String tag = density == Density::Touch ? "touch" : "normal";
        const auto settle = [&] { pumpUntil(engine, source, clock, [] { return false; }, 1); };
        settle();
        save(rack, out.getChildFile("05-cajon-motor-real-" + tag + ".png"));
        for (int row = 0; row < library->rowCount(); ++row) // la primera con miniatura publicada
            if (source.catalogThumbnailRevision(library->rowPlugin(row)->ref) != 0)
            {
                library->selectRow(row);
                break;
            }
        settle();
        save(rack, out.getChildFile("05-cajon-motor-real-vista-previa-" + tag + ".png"));
    }
    source.disconnect();
    return 0;
}

int captureSettings(const juce::File& out)
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        std::unique_ptr<MockEngine> mock;
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, mock, error))
        {
            std::cerr << "no se pudo cargar el fixture: " << error << "\n";
            return 1;
        }
        AppShellOptions options;
        options.density = density;
        options.animate = false;
        options.autoRefresh = false;
        AppShell shell(*mock, options);
        shell.setSize(1280, density == Density::Touch ? 900 : 800);
        shell.refresh(0);
        shell.openSettings(SettingsSection::Appearance);
        shell.refresh(1000);
        shell.settings().scrollToEnd();
        const juce::String tag = density == Density::Touch ? "touch" : "normal";
        save(shell, out.getChildFile("05-ajustes-apariencia-reducir-movimiento-off-" + tag + ".png"));
        shell.settings().reduceMotionButton(true)->onClick();
        shell.refresh(1100);
        shell.settings().scrollToEnd();
        save(shell, out.getChildFile("05-ajustes-apariencia-reducir-movimiento-on-" + tag + ".png"));
    }
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws093-capture <directorio-de-salida>\n";
        return 2;
    }
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile(argv[1]);
    const int a = captureSettings(out);
    const int b = captureDrawer(out);
    return a != 0 ? a : b;
}
