// WS-039 (c): capturas sin ventana real de la barra superior en modo SHOW (antes/despues del arreglo), del panel de
// confirmacion al cerrar y de la biblioteca de plugins con el catalogo de un motor real en proceso. Monta los
// componentes fuera del escritorio y guarda PNG con createComponentSnapshot. No roba el primer plano, no abre
// dispositivos de audio ni simula entrada. No forma parte de ctest; se lanza a mano.
//
// Uso:
//   backlinedsp-appshell-c-capture top <directorio-de-salida> <prefijo>   (p. ej. "07-top-show-antes")
//   backlinedsp-appshell-c-capture close <directorio-de-salida>           (paneles de cierre: 08-*)
//   backlinedsp-appshell-c-capture library <directorio-de-salida>         (biblioteca con catalogo real: 09-*)

#include "CaptureLanguage.h" // WS-328
#include "CaptureSession.h"  // WS-333
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/protocol/ProtocolServer.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "plugins/ScannerInternal.h"
#include "protocol/Env.h"

#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif
#ifndef WS_FAKE_WORKER_EXE
#define WS_FAKE_WORKER_EXE ""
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

std::unique_ptr<MockEngine> loadMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!backlinedsp::ui::capture_lang::loadMockEngine(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits,
                                                       engine, error))
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
    return engine;
}

/// Solo la barra superior, con el modo SHOW activo, a un ancho dado.
void topBar(MockEngine& engine, Density density, int width, const juce::File& file)
{
    engine.setShowMode(true);
    RackTopBar bar;
    bar.setStyle(Theme(ThemeMode::Dark), density);
    bar.setSize(width, RackTopBar::preferredHeight(density));
    bar.setState(engine.state());
    save(bar, file);
    engine.setShowMode(false);
}

int captureTop(const juce::File& out, const juce::String& prefix)
{
    auto engine = loadMock();
    if (!engine)
        return 1;
    topBar(*engine, Density::Normal, 1280, out.getChildFile(prefix + "-normal-1280.png"));
    topBar(*engine, Density::Normal, 1024, out.getChildFile(prefix + "-normal-1024.png"));
    topBar(*engine, Density::Touch, 1280, out.getChildFile(prefix + "-tactil-1280.png"));
    topBar(*engine, Density::Touch, 1024, out.getChildFile(prefix + "-tactil-1024.png"));
    return 0;
}

int captureClose(const juce::File& out)
{
    auto engine = loadMock();
    if (!engine)
        return 1;
    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    AppShell shell(*engine, options);
    shell.setSize(1280, 760);

    CloseInputs dirty;
    dirty.dirty = true;
    dirty.sessionName = "Bar La Ruta - viernes";
    shell.showCloseView(describeClose(dirty));
    save(shell, out.getChildFile("08-close-dirty.png"));

    CloseInputs show;
    show.showMode = true;
    show.dirty = true;
    show.sessionName = "Bar La Ruta - viernes";
    engine->setShowMode(true);
    shell.showCloseView(describeClose(show));
    save(shell, out.getChildFile("08-close-show.png"));
    engine->setShowMode(false);

    shell.showSaving();
    save(shell, out.getChildFile("08-close-saving.png"));

    shell.showSaveFailure("No se pudo guardar la sesi\xC3\xB3n: el disco est\xC3\xA1 lleno");
    save(shell, out.getChildFile("08-close-failure.png"));
    return 0;
}

/// Motor real en este proceso con tres plugins de mentira descritos por el hijo de prueba del escaner.
struct InProcessEngine
{
    explicit InProcessEngine(const fs::path& scratch)
    {
        fs::create_directories(scratch / "data");
        fs::create_directories(scratch / "vst3");
        setEnv("BACKLINEDSP_DATA_DIR", (scratch / "data").string());
        // Nombre@Fabricante@Version.vst3: el hijo de prueba fija esos tres campos.
        for (const auto* name :
             {"Pro-Q 3@FabFilter@3.2.vst3", "TDR Nova@Tokyo Dawn Labs@2.0.vst3", "Rev Plate@Valhalla DSP@1.4.vst3"})
            std::ofstream(scratch / "vst3" / name, std::ios::binary) << "plugin";

        EngineOptions options;
        options.product = "BacklineDSP Free";
        options.appVersion = "0.1.0";
        options.sessionFile = fs::path(BACKLINEDSP_RACK_FIXTURE);
        options.firstPort = 37890;
        options.lastPort = 37899;
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = kReferenceLimits;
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
        if (!started.ok)
            return;
        pump = std::thread(
            [this]
            {
                while (!stop)
                {
                    engine->pump();
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
            });
        discovery = readDiscoveryFile();
    }

    ~InProcessEngine()
    {
        stop = true;
        if (pump.joinable())
            pump.join();
        if (engine)
            engine->stop();
    }

    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    std::thread pump;
    std::atomic<bool> stop{false};
};

int captureLibrary(const juce::File& out)
{
    const auto scratch = fs::temp_directory_path() / "ws039c-capture";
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

    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    AppShell shell(source, options);
    shell.setSize(1280, 760);
    shell.setInputsProvider([&] { return ShellInputs{source.state().connection, source.hasState(), {}}; });
    shell.rack().setPluginLibrary(&source, (scratch / "prefs").string());

    const auto pump = [&](const std::function<bool()>& done)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        double clock = 0.0;
        while (std::chrono::steady_clock::now() < deadline)
        {
            clock += 0.01;
            source.update(clock);
            if (done())
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        return false;
    };
    if (!pump([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }))
    {
        std::cerr << "no se conecto al motor\n";
        return 1;
    }
    shell.refresh(juce::Time::getMillisecondCounter());
    shell.rack().runAction("view:plugins");
    save(shell, out.getChildFile("09-library-empty.png")); // sin escaneo automatico: catalogo vacio

    source.startScan(false);
    if (!pump([&] { return source.catalog().size() == 3; }))
    {
        std::cerr << "el catalogo no llego\n";
        return 1;
    }
    shell.refresh(juce::Time::getMillisecondCounter());
    save(shell, out.getChildFile("09-library-catalog.png"));

    // Anadir el primero al canal 2 (vacio en el fixture): la cadena del canal lo muestra al volver al Rack.
    source.addPlugin(ChannelId{2}, source.catalog()[0].ref, 0);
    pump([&] { return !source.state().channels[1].slots.empty(); });
    shell.rack().showPlugins(false);
    shell.refresh(juce::Time::getMillisecondCounter());
    save(shell, out.getChildFile("09-library-added.png"));

    source.disconnect();
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::cerr << "uso: backlinedsp-appshell-c-capture top|close|library <directorio-de-salida> [prefijo]\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-328: BACKLINEDSP_TEST_LANG (sin ella, español)
    const juce::String mode(argv[1]);
    const juce::File out(juce::String::fromUTF8(argv[2]));
    if (mode == "top")
        return captureTop(out, argc > 3 ? juce::String(argv[3]) : juce::String("07-top-show"));
    if (mode == "close")
        return captureClose(out);
    if (mode == "library")
        return captureLibrary(out);
    std::cerr << "modo desconocido: " << argv[1] << "\n";
    return 2;
}
