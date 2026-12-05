// WS-252 (c): recorrido de la escucha sobre el MOTOR REAL en proceso con el dispositivo de audio SIMULADO, sin ventana
// real: el motor (carpeta de datos dentro del repositorio, puertos propios, escáner de mentira que no toca ningún
// plugin), la fuente ProtocolRackSource y AppShell viven en este proceso y la interfaz se pinta fuera del escritorio
// (imagen). No roba el primer plano, no abre ningún dispositivo de audio real ni simula entrada. No forma parte de
// ctest; se lanza a mano.
//
// El recorrido: designar la escucha (con el «Abriendo…» transitorio), un solo por la escucha con su medidor, un solo en
// la PA (sin escucha), los solos quitados al cambiar la salida (aviso del motor real) y SHOW.
//
// Uso: backlinedsp-ws252c-real-capture <directorio-de-salida> <directorio-de-trabajo-dentro-del-repo>

#include "AlertsProbe.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/protocol/ProtocolServer.h"
#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/IoView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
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
int failures = 0;
std::ofstream logFile;

void say(const std::string& line)
{
    std::cout << line << "\n";
    if (logFile)
        logFile << line << "\n";
}

void check(bool ok, const std::string& what)
{
    say(std::string(ok ? "  [ok] " : "  [FALLO] ") + what);
    if (!ok)
        ++failures;
}

void savePng(const juce::Image& image, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    say("  guardado " + file.getFileName().toStdString());
}

/// Motor real con el dispositivo simulado (8 entradas y 8 salidas) y la sesión del fixture.
struct InProcessEngine
{
    InProcessEngine(const fs::path& scratch, std::uint16_t firstPort)
    {
        fs::create_directories(scratch / "data");
        fs::create_directories(scratch / "vst3");
        setEnv("BACKLINEDSP_DATA_DIR", (scratch / "data").string());
        EngineOptions options;
        options.product = "BacklineDSP Free";
        options.appVersion = "0.10.0-beta.26";
        auto loaded = loadSessionFile(fs::path(BACKLINEDSP_RACK_FIXTURE));
        if (!loaded.session)
            return;
        auto session = std::move(*loaded.session);
        session.audio.sampleRate = 48000.0;
        session.audio.bufferSize = 64;
        session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
        session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
        // Como en la maqueta 1: la Sal 3-4 queda libre para la escucha (el tercer canal pasa a la 7).
        for (auto& channel : session.channels)
            if (channel.out == std::vector<int>{3})
                channel.out = {7};
        options.sessionFile = scratch / "session-sim.backline";
        if (!saveSessionFile(options.sessionFile, session, false).ok)
            return;
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = [this]() -> std::unique_ptr<AudioEngine>
        {
            auto created = std::make_unique<audio_detail::SimulatedAudioEngine>();
            sim = created.get();
            return created;
        };
        options.firstPort = firstPort;
        options.lastPort = static_cast<std::uint16_t>(firstPort + 9);
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = EditionLimits::unlimited();
        const auto dir = scratch / "vst3";
        options.scannerFactory = [dir](PluginCatalog& catalog)
        {
            scan_detail::ScannerOptions scanner;
            scanner.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
            scanner.formats = {
                {PluginFormatId::Vst3, {dir}}}; // carpeta vacía de la tarea: no se escanea nada del equipo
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
    audio_detail::SimulatedAudioEngine* sim = nullptr;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
};

struct Flow
{
    Flow(InProcessEngine& e, Density d, ThemeMode m, const juce::File& outDir, const std::string& tagText)
        : engine(e), out(outDir), tag(tagText)
    {
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        AppShellOptions options;
        options.density = d;
        options.theme = m;
        options.animate = false;
        options.autoRefresh = false;
        shell = std::make_unique<AppShell>(source, options);
        shell->setSize(1280, 800);
        shell->setInputsProvider([this] { return ShellInputs{source.state().connection, source.hasState(), {}}; });
        source.setOutcomeListener(
            [this](const CommandOutcome& outcome)
            {
                if (outcome.type == "notice")
                    say("  aviso del motor: " + outcome.errorCode + " (" + outcome.level + ")");
                shell->showOutcome(outcome);
            });
    }
    ~Flow()
    {
        source.setOutcomeListener({});
        source.disconnect();
    }

    void tick()
    {
        engine.engine->pump();
        juce::MessageManager::getInstance()->runDispatchLoopUntil(1);
        clock += 0.01;
        source.update(clock);
        now += 10;
        shell->refresh(now);
        if (auto* io = shell->rack().ioView(); io != nullptr && io->isVisible())
        {
            io->tickMeters();
        }
    }
    bool pump(const std::function<bool()>& done, int seconds = 20)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
        while (std::chrono::steady_clock::now() < deadline)
        {
            tick();
            if (done())
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        return false;
    }
    void settle(int ms = 600)
    {
        pump([] { return false; }, 0);
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < until)
        {
            tick();
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        if (auto* io = shell->rack().ioView(); io != nullptr && io->isVisible())
        {
            io->refresh();
            io->scrollLeftTo(std::max(0, io->listenBlockTop() - 12));
            io->tickMeters();
        }
    }
    void snap(const std::string& name)
    {
        settle(300);
        savePng(shell->createComponentSnapshot(shell->getLocalBounds(), true, 1.0f),
                out.getChildFile("08-" + name + "-" + tag + ".png"));
    }
    void describe(const std::string& what)
    {
        const auto& l = source.state().listen;
        std::ostringstream s;
        s << what << ": designada=" << l.designated << " salidas=";
        for (const int o : l.outputs)
            s << o << ",";
        s << " punto=" << (l.afl ? "AFL" : "PFL") << " nivel=" << l.levelDb << " disponible=" << l.available
          << " motivo=" << l.reason << " solos=" << l.soloActive.size() << " enLaEscucha=" << l.soloOnListen
          << " libres=";
        for (const int o : l.freeOutputs)
            s << o << ",";
        say(s.str());
    }

    InProcessEngine& engine;
    juce::File out;
    std::string tag;
    ProtocolRackSource source;
    std::unique_ptr<AppShell> shell;
    double clock = 0.0;
    juce::uint32 now = 1000;
};

int runFlow(const fs::path& scratch, std::uint16_t port, Density density, ThemeMode theme, const juce::File& out)
{
    const std::string tag = std::string(density == Density::Touch ? "tactil" : "normal") + "-" +
                            (theme == ThemeMode::Dark ? "oscuro" : "claro");
    say("");
    say("=== Recorrido " + tag + " (motor real en proceso, dispositivo simulado, puerto " + std::to_string(port) +
        ") ===");
    InProcessEngine engine(scratch, port);
    if (!engine.started.ok || !engine.discovery)
    {
        say("el motor de prueba no arrancó");
        return 1;
    }
    Flow f(engine, density, theme, out, tag);
    const auto running = [&] { return f.source.hasState() && f.source.state().io.engine == EngineState::Running; };
    if (!f.pump(running, 40))
    {
        say("el motor no llegó a En marcha");
        return 1;
    }
    say("motor: " + engineStateText(f.source.state().io.engine) + ", dispositivo " + f.source.state().io.deviceName +
        " (" + std::to_string(f.source.state().io.outputNames.size()) + " salidas)");
    check(f.source.state().listen.known, "el motor real publica `listen` y `solo`");
    const auto channels = f.source.state().channels;
    check(channels.size() >= 3, "la sesión trae canales");
    f.shell->rack().runAction("view:io");
    f.settle();

    // 1. Sin escucha designada.
    f.describe("1. sin escucha");
    check(!f.source.state().listen.designated, "1. sin escucha designada");
    f.snap("1-sin-escucha");

    // 2. Designar la escucha por la interfaz (la orden `listen.set` real). Designar salidas que el dispositivo tiene
    // pero
    //    aún no abrió reabre el dispositivo (P3): el bloque dice «Abriendo…» y luego queda disponible.
    auto* io = f.shell->rack().ioView();
    check(io != nullptr && io->listenBlockVisible(), "2. el bloque está a la vista");
    io->chooseListenOutputs({3, 4});
    f.settle(150);
    f.describe("2. justo tras designar Sal 3-4");
    f.snap("2a-designando");
    const bool available = f.pump([&] { return f.source.state().listen.available; }, 30);
    f.describe("2. tras la reapertura");
    check(available, "2. la escucha queda disponible (Sal 3-4)");
    f.snap("2b-designada");

    // 3. Un solo en «Voz»: suena por la escucha (barra ámbar) y el medidor del nivel se mueve.
    check(f.source.setSolo(channels[0].id, true) == CommandResult::Ok, "3. solo en el primer canal");
    f.pump([&] { return f.source.state().listen.soloOnListen && !f.source.state().listen.soloActive.empty(); }, 10);
    f.describe("3. solo por la escucha");
    check(f.source.state().listen.soloOnListen, "3. el motor dice que el solo suena por la escucha");
    check(f.shell->rack().topBar().soloIndicator().chip().onListen, "3. la barra dice ESCUCHA");
    f.settle(800);
    const auto meter = f.source.listenMeter();
    check(meter.has_value() && meter->peakDb > -59.0f, "3. el medidor de la escucha lee señal (`meters.listen`)");
    say("  medidor de la escucha: pico " + std::to_string(meter ? meter->peakDb : -99.0f) + " dB, rms " +
        std::to_string(meter ? meter->rmsDb : -99.0f) + " dB");
    f.snap("3-solo-por-la-escucha");
    io->chooseListenPoint(true);
    f.pump([&] { return f.source.state().listen.afl; }, 5);
    f.describe("3. punto AFL");
    io->chooseListenLevel(-20.0f);
    f.pump([&] { return f.source.state().listen.levelDb == -20.0f; }, 5);
    f.describe("3. nivel -20 dB");
    io->chooseListenPoint(false);
    f.pump([&] { return !f.source.state().listen.afl; }, 5);

    // 4. Cambiar la salida con un solo puesto: el motor quita los solos y avisa (`solo.cleared`).
    f.shell->rack().ioView()->chooseListenOutputs({4});
    // (el aviso persistente convive con los avisos de paso de las órdenes anteriores: se busca por su clave)
    const auto soloClearedIndex = [&]() -> int
    {
        const auto items = alertsprobe::AlertsProbe(*f.shell).queue().items();
        for (std::size_t i = 0; i < items.size(); ++i)
            if (items[i].key == "solo.cleared")
                return static_cast<int>(i);
        return -1;
    };
    f.pump([&] { return f.source.state().listen.soloActive.empty() && soloClearedIndex() >= 0; }, 30);
    f.describe("4. tras cambiar la salida con un solo puesto");
    check(f.source.state().listen.soloActive.empty(), "4. los solos se quitaron");
    check(soloClearedIndex() >= 0, "4. el aviso «Se han quitado los solos…» está a la vista");
    f.settle(400);
    f.snap("4-solos-quitados");
    // Su acceso lleva a Canales › Dispositivo (aquí ya estamos; el botón cierra la lista).
    if (const int index = soloClearedIndex(); index >= 0)
        if (auto* action = alertsprobe::AlertsProbe(*f.shell).actionButton(index))
            action->onClick();
    f.settle(200);
    check(!f.shell->alertListOpen() && soloClearedIndex() >= 0,
          "4. «Canales › Dispositivo» cierra la lista y la entrada queda en el historial");

    // 5. Sin escucha: el solo suena en la PA (barra roja).
    f.shell->rack().ioView()->chooseListenOutputs({});
    f.pump([&] { return !f.source.state().listen.designated; }, 20);
    f.describe("5. escucha quitada");
    check(f.source.setSolo(channels[1].id, true) == CommandResult::Ok, "5. solo en el segundo canal");
    f.pump([&] { return !f.source.state().listen.soloActive.empty(); }, 10);
    f.describe("5. solo en la PA");
    check(!f.source.state().listen.soloOnListen, "5. el motor dice que el solo suena en la PA");
    check(!f.shell->rack().topBar().soloIndicator().chip().onListen, "5. la barra dice SOLO EN LA PA");
    f.snap("5-solo-en-la-pa");
    // Tocar el aviso quita todos los solos.
    f.shell->rack().topBar().soloIndicator().onClick();
    f.pump([&] { return f.source.state().listen.soloActive.empty(); }, 10);
    check(f.source.state().listen.soloActive.empty(), "5. tocar el aviso rojo quita todos los solos");

    // 6. SHOW: la salida de escucha no se cambia; el nivel y el punto, sí.
    f.shell->rack().ioView()->chooseListenOutputs({3, 4});
    f.pump([&] { return f.source.state().listen.available; }, 30);
    check(f.source.setShowMode(true) == CommandResult::Ok, "6. modo SHOW");
    f.pump([&] { return f.source.state().showMode; }, 5);
    ListenRequest outputs;
    outputs.outputs = std::vector<int>{7, 8};
    check(f.source.setListen(outputs) == CommandResult::Locked, "6. cambiar la salida con SHOW: bloqueado");
    check(f.source.clearListen() == CommandResult::Locked, "6. quitar la escucha con SHOW: bloqueado");
    ListenRequest level;
    level.levelDb = -14.0f;
    check(f.source.setListen(level) == CommandResult::Ok, "6. el nivel con SHOW: permitido");
    f.pump([&] { return f.source.state().listen.levelDb == -14.0f; }, 5);
    check(f.source.state().listen.levelDb == -14.0f, "6. el motor aplicó el nivel");
    check(f.source.setSolo(channels[0].id, true) == CommandResult::Ok, "6. un solo con SHOW: permitido");
    f.pump([&] { return !f.source.state().listen.soloActive.empty(); }, 10);
    f.describe("6. SHOW con solo");
    f.snap("6-show");
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::cerr << "uso: backlinedsp-ws252c-real-capture <directorio-de-salida> <directorio-de-trabajo-en-el-repo>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    FontRegistry::instance().ensureLoaded();
    const juce::File out(juce::String::fromUTF8(argv[1]));
    out.createDirectory();
    logFile.open(out.getChildFile("08-recorrido.log").getFullPathName().toStdString(), std::ios::binary);
    const fs::path work(argv[2]);
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    int result = 0;
    result |= runFlow(work / "normal-oscuro", 39440, Density::Normal, ThemeMode::Dark, out);
    result |= runFlow(work / "tactil-claro", 39460, Density::Touch, ThemeMode::Light, out);
    check(juce::Desktop::getInstance().getNumComponents() == desktopBefore, "no se creó ninguna ventana de escritorio");
    say(failures == 0 && result == 0 ? "TODO OK" : "HAY FALLOS");
    return failures == 0 && result == 0 ? 0 : 1;
}
