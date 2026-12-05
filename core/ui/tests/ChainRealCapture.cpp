// WS-044 (b): capturas de la vista Cadena sobre el MOTOR REAL en proceso, sin ventana real: el motor (carpeta de datos
// temporal, puertos propios, escaner de mentira con tres plugins sinteticos) y la fuente ProtocolRackSource viven en
// este proceso y RackView se monta fuera del escritorio; se guarda PNG con createComponentSnapshot. No roba el
// primer plano, no abre dispositivos de audio ni simula entrada. No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-chain-real-capture <directorio-de-salida>
//      backlinedsp-chain-real-capture <directorio-de-salida> --simulated   (WS-060 a: motor con audio simulado;
//      pantalla I/O real, fallo real de audio.setDevice y vista Cadena con latencia por ruta y PDC del motor; capturas
//      -a)

#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/protocol/ProtocolServer.h"
#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "backlinedsp/ui/rack/StateProjection.h"
#include "plugins/ScannerInternal.h"
#include "protocol/Env.h"

#include <atomic>
#include <chrono>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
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

/// Motor real en este proceso con tres plugins de mentira descritos por el hijo de prueba del escaner.
struct InProcessEngine
{
    explicit InProcessEngine(const fs::path& scratch, bool simulated = false)
    {
        fs::create_directories(scratch / "data");
        fs::create_directories(scratch / "vst3");
        setEnv("BACKLINEDSP_DATA_DIR", (scratch / "data").string());
        for (const auto* name :
             {"Pro-Q 3@FabFilter@3.2.vst3", "TDR Nova@Tokyo Dawn Labs@2.0.vst3", "Rev Plate@Valhalla DSP@1.4.vst3"})
            std::ofstream(scratch / "vst3" / name, std::ios::binary) << "plugin";

        EngineOptions options;
        options.product = "BacklineDSP Pro";
        options.appVersion = "0.1.0";
        options.sessionFile = fs::path(BACKLINEDSP_RACK_FIXTURE);
        if (simulated)
        {
            // WS-060 (a): la sesion del fixture con el dispositivo simulado, y el audio real del motor sobre el.
            auto loaded = loadSessionFile(fs::path(BACKLINEDSP_RACK_FIXTURE));
            if (!loaded.session)
                return;
            auto session = std::move(*loaded.session);
            session.audio.sampleRate = 48000.0;
            session.audio.bufferSize = 64;
            session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
            session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
            options.sessionFile = scratch / "session-sim.wstage";
            if (!saveSessionFile(options.sessionFile, session, false).ok)
                return;
            options.audio = EngineAudioMode::Device;
            options.audioEngineFactory = [this]() -> std::unique_ptr<AudioEngine>
            {
                auto created = std::make_unique<audio_detail::SimulatedAudioEngine>();
                sim = created.get();
                return created;
            };
        }
        options.firstPort = 38890;
        options.lastPort = 38899;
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
        if (!started.ok)
            return;
        discovery = readDiscoveryFile();
        if (simulated)
            return; // el hilo principal hace de main del motor (Capture::pump), como el bucle de JUCE en la app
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
    audio_detail::SimulatedAudioEngine* sim = nullptr;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    std::thread pump;
    std::atomic<bool> stop{false};
};

struct Capture
{
    Capture(const juce::File& outDir, ProtocolRackSource& s) : out(outDir), source(s)
    {
    }

    bool pump(const std::function<bool()>& done, int seconds = 20)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (tick)
                tick();
            clock += 0.01;
            source.update(clock);
            if (done())
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        return false;
    }

    juce::File out;
    ProtocolRackSource& source;
    double clock = 0.0;
    std::function<void()> tick; ///< motor con audio simulado: bombea el motor y los mensajes de JUCE desde este hilo
};

/// WS-060 (a): pantalla I/O y vista Cadena sobre el motor con audio simulado. La latencia que da el motor simulado es
/// cero (no hay plugin con latencia), asi que la vista Cadena con latencia por ruta y PDC se pinta con la fixture
/// derivada (`ws060a-state-latency.json`: la forma exacta del motor con un plugin de 64 muestras en ch1 y su PDC en
/// ch2).
int runSimulated(const juce::File& out)
{
    const auto scratch = fs::temp_directory_path() / "ws060a-capture";
    std::error_code ignored;
    fs::remove_all(scratch, ignored);
    InProcessEngine engine(scratch, true);
    if (!engine.started.ok || !engine.discovery)
    {
        std::cerr << "el motor de prueba no arranco\n";
        return 1;
    }
    ProtocolRackSource source;
    source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
    Capture cap(out, source);
    cap.tick = [&]
    {
        engine.engine->pump();
        juce::MessageManager::getInstance()->runDispatchLoopUntil(1);
    };
    const auto running = [&] { return source.state().io.engine == EngineState::Running; };
    if (!cap.pump([&] { return source.hasState() && running(); }, 30))
    {
        std::cerr << "el motor no llego a En marcha\n";
        return 1;
    }
    out.createDirectory();
    std::ofstream(out.getChildFile("05-engine-audio-a.txt").getFullPathName().toStdString())
        << "estado=" << engineStateText(source.state().io.engine) << " dispositivo=" << source.state().io.deviceName
        << " backend=" << source.state().io.backend << "\n";

    AudioDeviceDescription pair;
    pair.backend = std::string(audio_detail::kSimulatedBackend);
    pair.inputDevice = pair.outputDevice = std::string(audio_detail::kSimulatedDevice);
    pair.inputNames = {"Sim In 1", "Sim In 2"};
    pair.outputNames = {"Sim Out 1", "Sim Out 2"};
    pair.sampleRates = {48000.0};
    pair.bufferSizes = {64};
    pair.defaultSampleRate = 48000.0;
    pair.defaultBufferSize = 64;
    auto unsupported = pair;
    unsupported.sampleRates = {22050.0};
    unsupported.defaultSampleRate = 22050.0;

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const juce::String d = densityName(density);
        RackViewOptions options;
        options.density = density;
        options.theme = ThemeMode::Dark;
        options.animate = false;
        RackView rack(source, options);
        rack.setSize(1280, density == Density::Touch ? 900 : 800);
        const auto file = [&](const juce::String& name) { return out.getChildFile("05-" + name + "-" + d + "-a.png"); };
        const auto settle = [&]
        {
            cap.pump([] { return false; }, 1);
            if (rack.ioView() != nullptr)
                rack.ioView()->refresh();
        };

        // 1. I/O con el dispositivo simulado en marcha.
        rack.runAction("view:io");
        settle();
        save(rack, file("io-sim-en-marcha"));

        // 2. Fallo real de audio.setDevice (el dispositivo no admite 22,05 kHz): motivo del motor, no "Pendiente".
        source.selectAudioDevices(unsupported);
        cap.pump([&] { return source.state().io.engine == EngineState::Error; }, 10);
        settle();
        std::cout << d << ": estado " << engineStateText(source.state().io.engine) << " / "
                  << source.state().io.lastError << "\n";
        save(rack, file("io-sim-fallo-real"));

        // 3. De vuelta al dispositivo simulado.
        source.selectAudioDevices(pair);
        cap.pump(running, 10);
        settle();
        save(rack, file("io-sim-recuperado"));

        // 4. Cadena sobre el motor simulado: el informe llega y dice "(motor)" (latencia 0: no hay plugin con
        // latencia).
        rack.runAction("view:chain:ch1");
        settle();
        save(rack, file("chain-sim-motor"));
        rack.runAction("view:rack");
    }

    // 5. Cadena con latencia por ruta y PDC por conexion (fixture derivada), lienzo solo en las dos densidades.
    std::ifstream latencyFile(std::string(BACKLINEDSP_UI_FIXTURES_DIR) + "/ws060a-state-latency.json");
    std::stringstream text;
    text << latencyFile.rdbuf();
    StateMirror mirror;
    if (!mirror.applyFull(StateFull{10, text.str()}))
    {
        std::cerr << "no se pudo leer ws060a-state-latency.json\n";
        return 1;
    }
    const auto projected = mirror.project(kReferenceLimits);
    for (const auto density : {Density::Normal, Density::Touch})
        for (const std::uint32_t channel : {1u, 2u})
        {
            ChainCanvas canvas;
            canvas.setStyle(Theme(ThemeMode::Dark), density);
            const auto st = projectChainState(projected, ChannelId{channel});
            canvas.setState(st);
            canvas.setSize(canvas.contentWidth(), canvas.contentHeight());
            std::cout << densityName(density) << " ch" << channel << ": " << routeLatencyText(st, NodeId{}) << "\n";
            save(canvas, out.getChildFile("05-chain-latencia-ch" + juce::String(static_cast<int>(channel)) + "-" +
                                          densityName(density) + "-a.png"));
        }
    source.disconnect();
    return 0;
}

int run(const juce::File& out)
{
    const auto scratch = fs::temp_directory_path() / "ws044b-capture";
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
    Capture cap(out, source);
    if (!cap.pump([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }))
    {
        std::cerr << "no se conecto al motor\n";
        return 1;
    }

    // Escenario real: un bus, la lista de plugins del escaner, ch1 en paralelo con una key desde ch2 y dos envios.
    source.startScan(false);
    if (!cap.pump([&] { return source.catalog().size() == 3; }))
    {
        std::cerr << "el catalogo no llego\n";
        return 1;
    }
    source.addBus("Bus FX", 2);
    cap.pump([&] { return source.state().channels.size() == 5; });
    const ChannelId ch1{1}, ch2{2}, bus{5};
    source.connect(ch1, {EndpointKind::In, 0}, {EndpointKind::Plugin, 2}, InputPort::Main);
    source.connect(ch1, {EndpointKind::Plugin, 1}, {EndpointKind::Pre, 0}, InputPort::Main);
    cap.pump([&] { return source.chainState(ch1).shape == ChannelShape::Parallel; });
    source.addSend(ch1, SendTarget::toBus(bus), false);
    source.addSend(ch2, SendTarget::toSidechain(PluginId{2}), true);
    cap.pump([&] { return !source.chainState(ch1).sends.empty() && !source.chainState(ch2).sends.empty(); });
    const auto send = source.chainState(ch1).sends.front().id;
    source.setSendLevel(ch1, send, -6.0f, false);
    cap.pump([&] { return source.chainState(ch1).sends.front().gainDb == -6.0f; });

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const juce::String d = densityName(density);
        RackViewOptions options;
        options.density = density;
        options.theme = ThemeMode::Dark;
        options.animate = false;
        RackView rack(source, options);
        rack.setPluginLibrary(&source, {});
        rack.setSize(1280, density == Density::Touch ? 900 : 800);
        const auto file = [&](const juce::String& name)
        { return out.getChildFile("05-chain-b-" + name + "-" + d + "-b.png"); };
        const auto settle = [&] { cap.pump([] { return false; }, 1); };

        rack.runAction("view:chain:ch1");
        auto* chain = rack.chainView();
        settle();
        std::cout << d << ": lienzo " << chain->geometry().width << "x" << chain->geometry().height << "\n";

        // 1. Grafo real: id de sesion, latencia que da el motor y la que no.
        chain->clearSelection();
        save(rack, file("real-grafo"));

        // 2. Nodo seleccionado sin latencia por ruta: "sin dato del motor".
        chain->selectNode(makeNodeId(NodeSpace::ChannelPre, 1));
        save(rack, file("real-sin-dato-ruta"));

        // 3. Plugin seleccionado: panel con "Abrir".
        chain->selectNode(makeNodeId(NodeSpace::Plugin, 2));
        save(rack, file("real-panel-abrir"));

        // 4. Envio seleccionado: panel con la toma pre/post.
        chain->selectNode(send);
        save(rack, file("real-panel-envio-post"));
        chain->toggleSendPre(send);
        cap.pump([&] { return source.chainState(ch1).sends.front().pre; });
        settle();
        save(rack, file("real-panel-envio-pre"));
        chain->toggleSendPre(send);
        cap.pump([&] { return !source.chainState(ch1).sends.front().pre; });
        chain->clearSelection();

        // 5. "+ Plugin": la biblioteca real en modo elegir, y de vuelta con el plugin nuevo seleccionado y sin cables.
        chain->addPluginButton().onClick();
        settle();
        rack.runAction("plugins:select:1");
        save(rack, file("real-biblioteca-elegir"));
        rack.runAction("plugins:pick");
        cap.pump([&] { return chain->selectedNode().value != 0; });
        settle();
        save(rack, file("real-plugin-nuevo"));
        PluginId added;
        if (const auto* node = chain->state().findNode(chain->selectedNode()))
            added = node->plugin;

        // 6. Ajustar a pantalla.
        chain->clearSelection();
        chain->setZoomLevel(2);
        save(rack, file("real-zoom-150"));
        chain->fitToScreen();
        save(rack, file("real-ajustado"));
        chain->setZoomLevel(0);

        // 7. SHOW: "+ Plugin", "+ Suma", "+ Envio" y los cambios de toma atenuados.
        source.setShowMode(true);
        cap.pump([&] { return source.state().showMode; });
        settle();
        chain->selectNode(send);
        save(rack, file("real-show"));
        source.setShowMode(false);
        cap.pump([&] { return !source.state().showMode; });
        if (added.isValid())
        {
            source.removePlugin(added); // la pasada tactil parte del mismo escenario
            cap.pump([&] { return chain->state().findNode(makeNodeId(NodeSpace::Plugin, added.value)) == nullptr; });
        }
        rack.runAction("view:rack");
    }

    // 8. Ids de sesion: se quita ch2 y el bus ya no es el quinto canal del Rack; el titulo sigue diciendo ch5.
    source.removeChannel(ch2);
    cap.pump([&] { return source.state().channels.size() == 4; });
    {
        RackViewOptions options;
        options.animate = false;
        RackView rack(source, options);
        rack.setSize(1280, 800);
        rack.runAction("view:chain:ch5");
        cap.pump([] { return false; }, 1);
        save(rack, out.getChildFile("05-chain-b-real-id-sesion-normal-b.png"));
    }
    source.disconnect();
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-chain-real-capture <directorio-de-salida> [--simulated]\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File out(juce::String::fromUTF8(argv[1]));
    if (argc > 2 && std::string(argv[2]) == "--simulated")
        return runSimulated(out);
    return run(out);
}
