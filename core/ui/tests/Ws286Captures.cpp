// WS-286: capturas reales de la aplicación (beta.30) para la web, sin ventana en el escritorio. Se lanzan a mano con
// WS_286_OUT=<carpeta> (sin esa variable los casos hacen SKIP, así no cuentan en las suites normales).
//
//  - Caso 1 (sin plugins reales): IMG-01 Rack, IMG-02 Cadena e IMG-04 Canales con la app completa (AppShell) sobre el
//    motor simulado y la sesión de ejemplo del repositorio (canales «Voz principal», «Voz 2», «Bajo DI», «Bus FX»,
//    «Ambiente»; cues «Balada», «Rock», «Acústica»). Lienzo lógico de 1366 px a 2x.
//  - Caso 2 (WS_PLUGIN_TESTS=1): IMG-03 Canal y plugins con el motor REAL en proceso (audio simulado) y TDR Nova
//  (gratuito):
//    la app con la ventana real del editor, capturada con PrintWindow en la pantalla virtual del host de editores,
//    compuesta en el hueco del panel (el mismo método que WS-124/WS-131). Nunca la vista de parámetros.
// Sin entrada simulada, sin ventanas en el escritorio real, sin dispositivo de audio real. Nombres de TEST_CASE sólo
// ASCII.
//
// WS-302 (y1): BACKLINEDSP_CAPTURE_FROZEN=1 congela lo que cambia solo entre pasadas, desde el test (con el punto de
// inyección `ProtocolRackSource::setFrozenLevels`, sólo para capturas): (1) da niveles fijos (por canal, salidas,
// plugin y CPU) a las vistas, sin depender del reloj de bloques del motor; (2) justo antes de cada foto la barra
// superior recibe el estado con el contador de cortes a cero y la cifra de CPU fija (kFrozenCpuPercent). Sin la
// variable todo queda como antes. (3) Con BACKLINEDSP_TEST_LANG=en la sesión de ejemplo usa los nombres en inglés de
// `kSessionNames` (WS-302 y3).

#include "CaptureLanguage.h"
#include "ChainTestSupport.h"
#include "Ws124RealSupport.h"
#include <cmath>
#include <set>

#include "backlinedsp/ui/ThumbnailCache.h"
#include "backlinedsp/ui/rack/MockEngine.h"

namespace
{
fs::path outputDir()
{
    const auto v = envText("WS_286_OUT");
    return v.empty() ? fs::path{} : fs::path(v);
}

juce::Image snapshot2x(juce::Component& c)
{
    return c.createComponentSnapshot(c.getLocalBounds(), true, 2.0f);
}

/// R3-1: lienzo SOFTWARE donde se compone la captura. `createComponentSnapshot` devuelve una imagen del tipo nativo del
/// sistema (Direct2D en JUCE 8): pintar sobre ella con un `Graphics` nuevo (transformación x2 + recorte) no dejaba
/// el editor pegado. Se copia a una imagen de software y se compone ahí.
juce::Image composeOnSoftware(const juce::Image& base, const backlinedsp::ws131::WindowShot& shot,
                              juce::Point<int> origin, juce::Rectangle<int> body)
{
    juce::Image canvas(juce::Image::ARGB, base.getWidth(), base.getHeight(), true, juce::SoftwareImageType());
    juce::Graphics g(canvas);
    g.drawImageAt(base, 0, 0);
    g.addTransform(juce::AffineTransform::scale(2.0f));
    backlinedsp::ws131::pasteLogical(g, shot, origin, body.withPosition(origin));
    return canvas;
}

// ---- WS-302: modo determinista y nombres de la sesión de ejemplo por idioma
// ------------------------------------------------------------ UNA tabla español -> inglés. Con
// BACKLINEDSP_TEST_LANG=en `sessionName()` devuelve el inglés; con cualquier otro idioma (o sin la variable), el
// español de siempre. Lo que no está en la tabla (Kick, Snare, Hi-hat, Tom n, OH L/R, De-esser, Rock...) no se traduce.
struct SessionName
{
    const char* es;
    const char* en;
};
constexpr SessionName kSessionNames[] = {
    // WS-337: alineada con la lista elegida del vocabulario de escenario en inglés
    {"Voz principal", "Lead Vox"}, {"Voz 2", "Vox 2"},          {"Bajo DI", "Bass DI"},
    {"Ambiente", "Room Mic"},      {"Bus FX", "FX Bus"},        {"Guitarra 1", "Gtr 1"},
    {"Guitarra 2", "Gtr 2"},       {"Acústica", "Acoustic"},    {"Teclas L", "Keys L"},
    {"Teclas R", "Keys R"},        {"Coro 1", "BGV 1"},         {"Coro 2", "BGV 2"},
    {"Coro 3", "BGV 3"},           {"Percusión", "Percussion"}, {"Batería", "Drums"},
    {"Balada", "Ballad"},          {"EQ voz", "Vox EQ"},        {"EQ voz 2", "Vox EQ 2"},
    {"Dinámica voz", "Vox Comp"},  {"Comp bajo", "DI Comp"},    {"Reverb ambiente", "Room Reverb"},
    {"Reverb bus", "Bus Reverb"},  {"EQ bus", "Bus EQ"},        {"Bar La Ruta - viernes", "The Anchor - Friday"},
};

/// ¿Se pidió inglés (`BACKLINEDSP_TEST_LANG=en` o `en-XX`)? Se lee la variable y no el idioma resultante: mientras no
/// exista el catálogo `en` la interfaz se queda en español, pero los nombres de la sesión ya salen en inglés.
bool captureInEnglish()
{
    const auto code = backlinedsp::getAppEnv("BACKLINEDSP_TEST_LANG");
    return code == "en" || code.rfind("en-", 0) == 0 || code.rfind("en_", 0) == 0;
}

/// Nombre de la sesión de ejemplo en el idioma de la captura (la clave es el español).
std::string sessionName(const std::string& es)
{
    if (captureInEnglish())
        for (const auto& row : kSessionNames)
            if (es == row.es)
                return row.en;
    return es;
}

/// Ruta del archivo de sesión de la captura: su nombre es el de la sesión en la barra superior.
fs::path sessionFilePath()
{
    return std::filesystem::temp_directory_path() / (sessionName("Bar La Ruta - viernes") + ".backline");
}

/// Renombra al idioma de la captura los canales del estado cuyo nombre está en la tabla (sesión del archivo de
/// ejemplo).
void renameChannelsForLanguage(ui::IRackSource& source)
{
    if (!captureInEnglish())
        return;
    for (const auto& channel : std::vector<ui::ChannelView>(source.state().channels))
    {
        const auto name = sessionName(channel.name);
        if (name != channel.name)
            (void)source.renameChannel(channel.id, name);
    }
}

/// WS-302 (y1): ¿modo determinista? (`BACKLINEDSP_CAPTURE_FROZEN=1`)
bool captureFrozen()
{
    return envText("BACKLINEDSP_CAPTURE_FROZEN") == "1";
}

/// CPU que enseña la barra superior en el modo determinista (un valor realista de un portátil con la sesión cargada).
constexpr float kFrozenCpuPercent = 7.0f;

/// Niveles fijos del modo determinista (ProtocolRackSource::setFrozenLevels, WS-302): por canal, un RMS entre -34 y -14
/// dBFS según su id y un pico 3 dB por encima; los canales de `clipping` saturan (pico sobre 0 dBFS). Salidas: seis,
/// entre -26 y -12 dB. Valores realistas de una sesión en marcha, fijos entre pasadas.
FrozenLevels frozenLevels(std::set<std::uint32_t> clipping)
{
    FrozenLevels levels;
    levels.channel = [clipping = std::move(clipping)](ChannelId id)
    {
        ChannelMeters m;
        if (clipping.count(id.value) != 0)
            m.in = MeterLevels{1.5f, -6.0f};
        else
        {
            const float rms = -34.0f + 2.0f * static_cast<float>((id.value * 7U) % 11U);
            m.in = MeterLevels{rms + 3.0f, rms};
        }
        m.out = m.in;
        return m;
    };
    for (int i = 0; i < 6; ++i)
    {
        const float rms = -26.0f + 2.5f * static_cast<float>((i * 3) % 6);
        levels.outputs.push_back(MeterLevels{rms + 3.0f, rms});
    }
    levels.plugin = MeterLevels{-12.0f, -18.0f};
    levels.cpuPercent = kFrozenCpuPercent;
    return levels;
}

constexpr int kWidth = 1366;
constexpr int kHeight = 900;
} // namespace

// ---- Ronda 2: una sola sesión REAL para el escritorio y el remoto
// ------------------------------------------------------------ `SampleRig` es una copia de `EditorRig`
// (Ws032bSupport.h) con una única diferencia: el motor sirve el remoto web
// (`remoteUiDirectory`), para que el remoto muestre la MISMA sesión, plugins, miniaturas y cue que el escritorio. Sin
// ella no se puede dar el remoto desde el motor de `EditorRig`, que lo desactiva. `SampleApp` es la parte de `App`
// (Ws124RealSupport.h) que hace falta (la app completa fuera del escritorio y la apertura de editores tras la guarda de
// seguridad).
namespace
{
struct SampleRig
{
    /// WS-113: con `realVst3Dir` el motor carga plugins VST3 REALES de esa carpeta (formato JUCE y el escáner real de
    /// `backlinedsp-free --scan-worker`, WS_SCAN_WORKER_APP) en vez de los de prueba; sólo para los casos que se
    /// activan con WS_PLUGIN_TESTS=1. WS-114 (d): con `midiInbox` el motor lee el MIDI de esa cola
    /// (`EngineOptions::midiInbox`), que el test llena sin dispositivo MIDI real; sin ella, como siempre.
    explicit SampleRig(const fs::path& realVst3Dir, const fs::path& remoteDist,
                       std::shared_ptr<MidiInbox> midiInbox = nullptr, audio_detail::SimulatedInputFn inputFn = {})
        : real_(!realVst3Dir.empty())
    {
        auto session = testing::routingSession();
        session.audio.sampleRate = 48000.0;
        session.audio.bufferSize = 64;
        session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
        session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
        const auto file = dataDir.path / "ws032b.wstage";
        REQUIRE(saveSessionFile(file, session, false).ok);
        pluginDir = dataDir.path / "plugins-src";
        fs::create_directories(pluginDir);
        if (!real_)
            for (const auto* name : {kEditorPlugin, kSecondEditorPlugin, kNoGuiPlugin})
                std::ofstream(pluginDir / (std::string(name) + ".vst3"), std::ios::binary) << "plugin " << name;

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = nextPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = EditionLimits{};
        options.remoteUiDirectory =
            remoteDist; // el motor sirve el remoto web (WS-286 r2): el mismo motor que el escritorio
        options.midiInbox = std::move(midiInbox);
        options.audio = EngineAudioMode::Device;
        // Pantallas virtuales fuera del escritorio real: `fullscreen=true` ocupa una de ellas, nunca una real (WS-068).
        const auto virtualDisplays = makeVirtualDisplays();
        for (const auto& d : virtualDisplays) // aserción previa: ninguna toca el escritorio real
        {
            const auto desktop = juce::Desktop::getInstance().getDisplays().getTotalBounds(false).expanded(16);
            REQUIRE_FALSE(juce::Rectangle<int>(d.x, d.y, d.width, d.height).intersects(desktop));
        }
        options.editorDisplayProvider = [virtualDisplays] { return virtualDisplays; };
        options.audioEngineFactory = [inputFn]
        {
            audio_detail::SimulatedAudioOptions simulated;
            simulated.input = inputFn; // vacío = la senoide de siempre; R3-6 da picos en dos entradas
            return std::make_unique<audio_detail::SimulatedAudioEngine>(simulated);
        };
        const bool real = real_;
        options.pluginFormats = [real]
        {
            std::vector<std::unique_ptr<PluginFormat>> formats;
            if (real)
                formats.push_back(plugins_detail::createJuceVst3Format());
            else
                formats.push_back(std::make_unique<ProbeFormat>());
            return formats;
        };
        const auto dir = real ? realVst3Dir : pluginDir;
        options.scannerFactory = [dir, real](PluginCatalog& catalog)
        {
            scan_detail::ScannerOptions scanner;
#ifdef WS_SCAN_WORKER_APP
            scanner.workerExecutable = real ? fs::path(WS_SCAN_WORKER_APP) : fs::path(WS_FAKE_WORKER_EXE);
#else
            (void)real;
            scanner.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
#endif
            scanner.formats = {{PluginFormatId::Vst3, {dir}}};
            return scan_detail::createScannerWith(catalog, std::move(scanner));
        };
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());

        source.setOutcomeListener([this](const ui::CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.connect("127.0.0.1", started.port, discovery->token);
        REQUIRE(
            waitFor([&] { return source.hasState() && source.state().connection == ui::ConnectionStatus::Connected; }));
    }

    ~SampleRig()
    {
        screen.reset();
        rack.reset();
        source.disconnect();
        client.close();
        engine->stop();
        engine.reset();
        std::error_code ignored;
        fs::remove_all(pluginDir, ignored);
    }

    SampleRig(const SampleRig&) = delete;
    SampleRig& operator=(const SampleRig&) = delete;

    void pumpOnce()
    {
        engine->pump();
        juceRuntime.runFor(1);
        clock += 0.01;
        source.update(clock);
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = std::chrono::seconds(15))
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline)
        {
            pumpOnce();
            if (done())
                return true;
        }
        return false;
    }

    /// Deja pasar `ms` sin esperar nada (deltas pendientes).
    void settle(int ms = 150)
    {
        (void)waitFor([] { return false; }, std::chrono::milliseconds(ms));
    }

    const ui::CommandOutcome* outcomeOf(const std::string& type) const
    {
        for (auto it = outcomes.rbegin(); it != outcomes.rend(); ++it)
            if (it->type == type)
                return &*it;
        return nullptr;
    }

    /// Escanea los archivos de mentira y espera al catálogo.
    bool scan()
    {
        if (source.startScan(false) != ui::CommandResult::Ok)
            return false;
        return waitFor(
            [&]
            {
                return source.scanner().lastSummary.has_value() && !source.scanner().running &&
                       source.catalog().size() >= (real_ ? std::size_t{1} : std::size_t{3});
            });
    }

    /// Añade al final de la cadena del canal un plugin del catálogo por nombre y espera a que el motor lo instancie.
    /// Devuelve su id (value 0 si falla).
    PluginId addPlugin(const std::string& name, std::uint32_t channel = 1)
    {
        if (source.catalog().empty() && !scan())
        {
            std::cerr << "[dbg] scan fallo: catalogo=" << source.catalog().size() << "\n";
            return {};
        }
        const auto it = std::find_if(source.catalog().begin(), source.catalog().end(),
                                     [&](const PluginDescription& d) { return d.ref.name == name; });
        if (it == source.catalog().end())
        {
            std::cerr << "[dbg] no esta en el catalogo\n";
            return {};
        }
        std::vector<PluginId> before;
        for (const auto& c : source.state().channels)
            for (const auto& s : c.slots)
                before.push_back(s.id);
        const int gap = [&]
        {
            for (const auto& c : source.state().channels)
                if (c.id == ChannelId{channel})
                    return static_cast<int>(c.slots.size());
            return 0;
        }();
        if (source.addPlugin(ChannelId{channel}, it->ref, gap) != ui::CommandResult::Ok)
        {
            std::cerr << "[dbg] addPlugin no Ok\n";
            return {};
        }
        PluginId added;
        const bool appeared = waitFor(
            [&]
            {
                for (const auto& c : source.state().channels)
                    for (const auto& s : c.slots)
                        if (std::find(before.begin(), before.end(), s.id) == before.end())
                            added = s.id;
                return added.value != 0;
            });
        if (!appeared)
        {
            for (const auto& o : outcomes)
                std::cerr << "[dbg] outcome " << o.type << " " << o.errorCode << " " << o.message << "\n";
            return {};
        }
        // Instancia lista: el motor publica `hasEditor` y los parámetros cuando carga el plugin.
        (void)waitFor([&] { return !source.pluginDetail(added).params.empty(); });
        return added;
    }

    /// Pantalla del plugin enlazada a la fuente, en una raíz que NO está en el escritorio.
    /// El `display` que manda es la pantalla virtual 0 del motor (WS-068): `fullscreen=true` ocupa esa pantalla
    /// virtual, nunca una real. Con `pinAll` los plugins del rack quedan «Fijados» (`fullscreen=false` con los bounds
    /// del hueco).
    /// WS-113: el editor se abre solo al entrar; para que ninguna prueba abra una ventana sin pasar antes la guarda
    /// (primer plano e inactividad), la pantalla parte con la apertura automática DESACTIVADA. `autoOpen` la activa
    /// ya (sólo tras la guarda); si no, el test llama a `screen.setAutoOpenAllowed(true)` cuando toque.
    ui::PluginScreen& makeScreen(PluginId plugin, juce::Point<int> origin = {0, 0}, bool autoOpen = false)
    {
        root = std::make_unique<juce::Component>();
        screen = std::make_unique<ui::PluginScreen>(source);
        root->addAndMakeVisible(*screen);
        root->setBounds(origin.x, origin.y, 1280, 800);
        screen->setBounds(0, 0, 1280, 800);
        screen->setForegroundRequests(false); // una ventana de prueba nunca pide el primer plano
        screen->setDisplayOverride(0);        // la pantalla virtual 0 del motor, no un indice de las reales
        screen->setAutoOpenAllowed(false);    // WS-113: la apertura automática sólo con `autoOpen`
        screen->onClose = [this] { ++closed; };
        screen->onStatus = [this](const juce::String& s, ui::NoticeClass) { status = s; };
        source.setListener([this](const ui::RackChange&) { screen->refresh(); });
        screen->showPlugin(plugin);
        screen->setAutoOpenAllowed(autoOpen);
        return *screen;
    }

    /// WS-134: HWND vigente del editor (el del estado, no el del comando) para capturarlo; lo registra en el log.
    std::int64_t editorWindowNow(PluginId id, const std::string& where)
    {
        const auto detail = source.pluginDetail(id);
        return ws131::currentEditorWindow(toString(id), where, detail.placement.window, detail.editorWindow);
    }

    /// Documento de estado crudo (`state.get` por un cliente propio, para comparar con la proyección).
    nlohmann::json rawState()
    {
        if (!clientConnected)
        {
            EngineClient::Options clientOptions;
            clientOptions.port = started.port;
            clientOptions.token = discovery->token;
            std::atomic<bool> done{false};
            std::thread connector(
                [&]
                {
                    clientConnected = client.connect(clientOptions, std::chrono::seconds(5));
                    done = true;
                });
            while (!done)
                pumpOnce();
            connector.join();
            REQUIRE(clientConnected);
        }
        const auto id = client.sendCommand(StateGet{});
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        nlohmann::json doc;
        while (std::chrono::steady_clock::now() < deadline)
        {
            pumpOnce();
            while (auto message = client.receive(std::chrono::milliseconds(0)))
            {
                if (const auto* full = std::get_if<StateFull>(&*message))
                    doc = nlohmann::json::parse(full->state);
                if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                    return doc;
            }
        }
        FAIL("state.get sin respuesta");
        return doc;
    }

    /// Un origen para la raíz de la pantalla fuera de la zona visible del escritorio (píxeles lógicos de JUCE).
    static juce::Point<int> offscreenOrigin()
    {
        const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds(false);
        return {total.getRight() + 400, total.getY() + 100};
    }

    bool real_ = false;                          ///< WS-113: plugins reales en vez de los de prueba
    audio_detail::ScopedJuceRuntime juceRuntime; ///< primero: el último en destruirse
    testing::DataDirGuard dataDir;
    fs::path pluginDir;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    EngineClient client;
    bool clientConnected = false;
    ui::ProtocolRackSource source;
    std::unique_ptr<juce::Component> root;
    std::unique_ptr<ui::PluginScreen> screen;
    std::unique_ptr<ui::RackView> rack;
    double clock = 0.0;
    int closed = 0;
    juce::String status;
    std::vector<ui::CommandOutcome> outcomes;
};

struct SampleApp
{
    SampleApp(SampleRig& rigIn, fs::path outDir) : rig(rigIn), out(std::move(outDir))
    {
        AppShellOptions o;
        o.animate =
            true; // WS-286 r2: con animate el Rack pinta los medidores (el motor simulado da una senoide de -18 dBFS)
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(rig.source, o);
        shell->setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
        shell->setTextFocusProbe([] { return false; });
        shell->rack().setPluginLibrary(&rig.source, {}); // la biblioteca real del motor, sólo en memoria
        root.addAndMakeVisible(*shell);
        const auto origin = SampleRig::offscreenOrigin();
        root.setBounds(origin.x, origin.y, 1366, 768);
        shell->setBounds(0, 0, 1366, 768);
        // Las flotantes caen en la pantalla virtual 0 del motor, nunca en el escritorio real, y sin primer plano
        const auto virtualDisplay = makeVirtualDisplays()[0];
        auto& floats = shell->rack().floatingEditors();
        floats.setAreasOverride(
            {{virtualDisplay.userX, virtualDisplay.userY, virtualDisplay.userWidth, virtualDisplay.userHeight}});
        floats.setDisplayOverride(0);
        floats.setForegroundRequests(false);
        // El panel del plugin nace sin apertura automática, en la pantalla virtual 0 y sin pedir el primer plano
        shell->rack().onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        tick();
    }
    ~SampleApp()
    {
        shell.reset();
    }
    void tick()
    {
        shell->refresh(juce::Time::getMillisecondCounter());
    }
    void settle(int ms)
    {
        rig.settle(ms);
        tick();
    }
    /// WS-302 (y1): con BACKLINEDSP_CAPTURE_FROZEN=1 deja la barra superior con el contador de cortes a cero y la CPU
    /// fija. Se llama JUSTO antes de la foto, sin bombear el motor entre medias (el temporizador del Rack las
    /// reescribiría).
    void freezeReadouts()
    {
        if (!captureFrozen())
            return;
        auto state = rig.source.state();
        state.io.xruns = 0;
        auto& cuts = state.io.cuts;
        cuts.total = cuts.overload = cuts.late = cuts.driver = cuts.startup = cuts.interruptions = 0;
        cuts.last.reset();
        cuts.lastSeq = 0;
        rack().topBar().setState(state);
        rack().topBar().setCpuPercent(kFrozenCpuPercent);
    }
    /// La foto de la aplicación a 2x, con las lecturas congeladas si toca.
    juce::Image shot2x()
    {
        freezeReadouts();
        return snapshot2x(*shell);
    }
    RackView& rack()
    {
        return shell->rack();
    }
    /// Abre el editor del panel que ya está en pantalla, tras la guarda de seguridad. SKIP si no se puede ahora.
    void openGuarded(PluginId plugin, const char* what)
    {
        auto* screen = rack().pluginScreen();
        REQUIRE(screen != nullptr);
        REQUIRE(rack().pluginScreenVisible());
        WS032B_BEFORE_OPEN(*screen);
        screen->setAutoOpenAllowed(true); // tras la guarda
        const bool opened = rig.waitFor([&] { return rig.source.pluginDetail(plugin).editor == EditorStatus::Visible; },
                                        std::chrono::seconds(30));
        screen->setAutoOpenAllowed(false); // la siguiente apertura vuelve a pasar la guarda
        INFO(what);
        REQUIRE(opened);
        settle(1500); // primer pintado del editor
    }
    SampleRig& rig;
    fs::path out;
    juce::Component root;
    std::unique_ptr<AppShell> shell;
};

std::int64_t editorWindow(SampleRig& rig, PluginId id, const std::string& where)
{
    return rig.editorWindowNow(id, where);
}
} // namespace

TEST_CASE("ws286 r2 captures: one real session for the desktop and the remote web",
          "[ws286][r2][real][window][plugins]")
{
    const auto out = outputDir();
    if (out.empty())
        SKIP("WS_286_OUT vacío: capturas de la web desactivadas");
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-295 (d): BACKLINEDSP_TEST_LANG; sin ella, español
    if (envText("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    WS_NO_FOREGROUND_STEAL();
    namespace fsx = std::filesystem;
    const fsx::path repoRoot = fsx::path(BACKLINEDSP_TEST_FIXTURES_DIR).parent_path().parent_path().parent_path();
    const fsx::path dist = repoRoot / "remote-ui" / "dist";
    REQUIRE(fsx::exists(dist / "index.html"));
    const fsx::path source = envText("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3");
    const auto names =
        test::real_plugins::allowedVst3(); // TDR Nova y ValhallaSupermassive: los únicos gratuitos permitidos
    // Carpeta propia (dentro del repositorio, WS-250) con copias de los dos .vst3: el escáner no recorre ninguna otra
    // carpeta
    const auto dir = fsx::temp_directory_path() / ("ws286r2-vst3-" + std::to_string(std::random_device{}()));
    fsx::create_directories(dir);
    struct Cleanup
    {
        fsx::path path;
        ~Cleanup()
        {
            std::error_code ignored;
            fsx::remove_all(path, ignored);
        }
    } cleanup{dir};
    if (const auto why = copyAllowedRealVst3(source, names, dir); !why.empty())
        SKIP(why);
    SampleRig rig(dir, dist);
    if (captureFrozen())
        rig.source.setFrozenLevels(frozenLevels({}));
    REQUIRE(rig.scan());
    const auto find = [&](const std::string& token)
    {
        const auto& catalog = rig.source.catalog();
        const auto it = std::find_if(catalog.begin(), catalog.end(), [&](const PluginDescription& d)
                                     { return d.ref.name.find(token) != std::string::npos; });
        REQUIRE(it != catalog.end());
        return it->ref.name;
    };
    const auto novaName = find("Nova");
    const auto superName = find("Supermassive");
    auto& src = rig.source;
    const auto ok = [&](CommandResult r, const char* what)
    {
        INFO(what);
        REQUIRE((r == CommandResult::Ok || r == CommandResult::NoChange));
        rig.settle(100);
    };

    // ---- La sesión: cinco canales, los plugins gratuitos reales en todos y tres cues
    for (const std::uint32_t id :
         {1U, 2U}) // los plugins del archivo de ejemplo (referencias a plugins que no están aquí)
        ok(src.removePlugin(PluginId{id}), "quitar plugin de ejemplo");
    renameChannelsForLanguage(src); // WS-302: canales del archivo de ejemplo al idioma de la captura
    ok(src.renameChannel(ChannelId{4}, sessionName("Ambiente")), "renombrar canal 4");
    ok(src.renameChannel(ChannelId{5}, sessionName("Bus FX")), "renombrar bus");
    // «Ambiente» pasa a estéreo (entrada y salida 5-6) para admitir ValhallaSupermassive, que sólo es estéreo
    ok(src.setChannelPatch(ChannelId{4}, true, {5, 6}), "Ambiente estéreo: entrada");
    ok(src.setChannelPatch(ChannelId{4}, false, {5, 6}), "Ambiente estéreo: salida");
    ok(src.moveChannel(ChannelId{5}, 3), "Bus FX en cuarto lugar");
    const auto p1 = rig.addPlugin(novaName, 1);
    const auto p2 = rig.addPlugin(novaName, 1);
    const auto p3 = rig.addPlugin(novaName, 2);
    const auto p4 = rig.addPlugin(novaName, 3);
    const auto p5 = rig.addPlugin(superName, 4); // Ambiente
    const auto p6 = rig.addPlugin(superName, 5); // Bus FX
    const auto p7 = rig.addPlugin(novaName, 5);
    for (const auto id : {p1, p2, p3, p4, p5, p6, p7})
        REQUIRE(id.value != 0);
    const std::vector<PluginId> all{p1, p2, p3, p4, p5, p6, p7};
    for (const auto id : all)
        REQUIRE(src.pluginDetail(id).hasEditor);
    // Etiqueta por instancia (`plugin.rename`, que `IRackSource` no expone: se manda por el cliente del rig, como
    // `rawState`): la misma etiqueta la pintan el Rack, la Cadena, la pantalla de plugin y el remoto.
    {
        (void)rig.rawState(); // conecta el cliente propio
        const std::pair<PluginId, std::string> labels[] = {
            {p1, sessionName("EQ voz")},    {p2, sessionName("De-esser")},        {p3, sessionName("EQ voz 2")},
            {p4, sessionName("Comp bajo")}, {p5, sessionName("Reverb ambiente")}, {p6, sessionName("Reverb bus")},
            {p7, sessionName("EQ bus")}};
        for (const auto& [id, label] : labels)
        {
            (void)rig.client.sendCommand(PluginRename{id, label});
            rig.settle(150);
        }
    }
    // «Voz principal»: dos ramas en paralelo que se unen, la entrada de «Voz 2» como key de la segunda y un envío al
    // bus
    ok(src.disconnect(ChannelId{1}, chain_test::epPlugin(p1.value), chain_test::epPlugin(p2.value), InputPort::Main),
       "desconectar la cadena lineal");
    ok(src.connect(ChannelId{1}, chain_test::epIn(), chain_test::epPlugin(p2.value), InputPort::Main),
       "entrada a la rama 2");
    ok(src.connect(ChannelId{1}, chain_test::epPlugin(p1.value), chain_test::epPre(), InputPort::Main),
       "rama 1 a la unión");
    const auto key =
        src.connect(ChannelId{1}, chain_test::epOther(2), chain_test::epPlugin(p2.value), InputPort::Sidechain);
    std::cout << "[286] key de Voz 2 a la rama 2: resultado " << static_cast<int>(key) << std::endl;
    ok(src.addSend(ChannelId{1}, SendTarget::toBus(ChannelId{5}), false, -6.0f, std::nullopt), "envío al Bus FX");
    // Valores del cue «Balada»: «Bajo DI» a −3 dB, «Voz 2» en mute
    ok(src.setTrimDb(ChannelId{3}, -3.0f), "Bajo DI a -3 dB");
    ok(src.setMute(ChannelId{2}, true), "Voz 2 en mute");
    ok(src.setMute(ChannelId{4}, false), "Ambiente abierto");
    ok(src.setMute(ChannelId{5}, false), "Bus FX abierto");
    // Cues: «Balada» (la de la sesión, actualizada con el estado actual), «Rock» y «Acústica»
    const auto balada = src.state().snapshots.front().id;
    ok(src.updateSnapshot(balada), "actualizar Balada");
    ok(src.renameSnapshot(balada, sessionName("Balada")), "renombrar Balada");
    ok(src.setTrimDb(ChannelId{1}, 2.0f), "Rock: Voz principal a +2 dB");
    ok(src.setMute(ChannelId{2}, false), "Rock: Voz 2 abierta");
    ok(src.saveSnapshot("Rock"), "guardar Rock");
    ok(src.setTrimDb(ChannelId{1}, -2.0f), "Acustica: Voz principal a -2 dB");
    ok(src.setTrimDb(ChannelId{3}, -6.0f), "Acustica: Bajo DI a -6 dB");
    ok(src.saveSnapshot(sessionName("Ac\xC3\xBAstica")), "guardar Acustica");
    ok(src.recallSnapshot(balada), "volver a Balada");
    // R3-6/7: tecla y Program Change de cada cue por la API del modelo (no por entrada simulada): F5/F6/F7 y PC 1/2/3
    // canal 1
    {
        const std::vector<std::string> keys{"F5", "F6", "F7"};
        const auto cues = src.state().snapshots;
        for (std::size_t i = 0; i < cues.size() && i < keys.size(); ++i)
        {
            ok(src.setSnapshotKeyTrigger(cues[i].id, keys[i]), "tecla del cue");
            ok(src.setSnapshotTrigger(cues[i].id, MidiProgramChange{1, static_cast<int>(i) + 1}), "PC del cue");
            const std::size_t palette[] = {5, 0, 3}; // azul, rojo, verde
            ok(src.setSnapshotColour(cues[i].id, kSnapshotColours[palette[i]]), "color del cue");
        }
    }
    rig.settle(500);
    {
        const auto& snaps = src.state().snapshots;
        std::cout << "[286] cues:";
        for (const auto& sn : snaps)
            std::cout << " «" << sn.name << "»";
        std::cout << " activo=" << src.state().activeSnapshotIndex << std::endl;
        REQUIRE(snaps.size() >= 3);
    }

    ForegroundLog fg;
    fg.note("inicio ws286 r2");
    const auto initialPid = fg.last.pid;
    SampleApp app(rig, {});
    app.root.setSize(kWidth, kHeight);
    app.shell->setBounds(0, 0, kWidth, kHeight);
    app.settle(300);
    auto& rack = app.rack();
    // «Guardar como»: el nombre de la sesión es el del archivo y queda limpia (sin el punto de «sin guardar»)
    const auto sessionFile = sessionFilePath();

    // ---- Miniaturas reales: el motor captura la del editor a los 0,8 s de abrirlo; se abren los siete (uno tras otro,
    // cada apertura tras la guarda de primer plano e inactividad)
    const auto thumbnailPublished = [&](PluginId id)
    {
        for (const auto& channel : src.state().channels)
            for (const auto& slot : channel.slots)
                if (slot.id == id)
                    return slot.thumbnail.present();
        return false;
    };
    bool firstOpen = true;
    for (const auto id : all)
    {
        if (firstOpen)
            rack.showPluginScreen(true, id);
        else
            rack.pluginScreen()->showPlugin(id);
        firstOpen = false;
        REQUIRE(rack.pluginScreenVisible());
        app.openGuarded(id, "panel del plugin");
        REQUIRE(rig.waitFor([&] { return thumbnailPublished(id); }, std::chrono::seconds(30)));
        app.settle(900);
        fg.note("editor abierto " + toString(id));
    }
    ok(src.recallSnapshot(balada), "Balada activo");
    REQUIRE(src.saveSessionAs(sessionFile.string()) == CommandResult::Ok);
    rig.settle(600);

    const auto shootShell = [&](const char* name, int height)
    {
        app.root.setSize(kWidth, height);
        app.shell->setBounds(0, 0, kWidth, height);
        app.settle(900);
        app.tick();
        const auto image = app.shot2x();
        savePng(image, out / name);
        std::cout << "[286] " << name << " " << image.getWidth() << "x" << image.getHeight() << std::endl;
    };

    // ---- IMG-03: «Bus FX» con TDR Nova (su editor real) y ValhallaSupermassive; el editor se captura con PrintWindow
    rack.pluginScreen()->showPlugin(p7);
    app.openGuarded(p7, "IMG-03");
    app.root.setSize(kWidth, kHeight);
    app.shell->setBounds(0, 0, kWidth, kHeight);
    app.settle(1500);
    rack.pluginScreen()->refresh();
    app.settle(900);
    app.tick();
    {
        auto image = app.shot2x();
        const auto shot = backlinedsp::ws131::captureLogical(editorWindow(rig, p7, "IMG-03"));
        REQUIRE(shot.isValid());
        REQUIRE(nonBlackPercent(shot.image) > 20.0);
        auto* screen = rack.pluginScreen();
        const auto body = screen->bodyBounds();
        const auto origin = app.shell->getLocalPoint(screen, body.getPosition());
        std::cout << "[286] IMG-03: hueco " << body.getWidth() << "x" << body.getHeight() << " logicos, editor "
                  << shot.logicalWidth() << "x" << shot.logicalHeight() << " logicos (DPI x" << shot.dpiScale << ")"
                  << std::endl;
        (void)src.resetXruns(); // el corte de abrir editores no es de la sesion
        rig.settle(300);
        app.tick();
        image = app.shot2x();
        savePng(shot.image, out / "IMG-03-editor-crudo.png"); // lo que devuelve PrintWindow, sin componer
        image = composeOnSoftware(image, shot, origin, body);
        savePng(image, out / "IMG-03-canal-y-plugins.png");
        std::cout << "[286] IMG-03-canal-y-plugins.png " << image.getWidth() << "x" << image.getHeight() << std::endl;
    }
    REQUIRE(rack.pluginScreen()->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    app.settle(400);
    for (const auto id : all) // ninguna ventana de editor visible durante el resto
        (void)src.hideEditor(id);
    app.settle(600);

    // ---- IMG-01 Rack, IMG-02 Cadena, IMG-04 Canales
    shootShell("IMG-01-rack.png", 900);
    rack.showMode(Mode::Chain);
    REQUIRE(rack.chainView() != nullptr);
    rack.chainView()->setChannel(ChannelId{1});
    rack.chainView()->setChainThumbnails(true);
    app.settle(1200);
    rack.chainView()->refresh();
    shootShell("IMG-02-cadena.png", 720);
    rack.showMode(Mode::Channels);
    REQUIRE(rack.channelsView() != nullptr);
    rack.channelsView()->selectChannel(ChannelId{1});
    (void)src.resetXruns(); // R3-5: el corte lo provoca la propia captura (cambio de vista), no la sesión
    rig.settle(300);
    shootShell("IMG-04-canales.png", 900);
    // R3-4: pestaña CUES de la misma sesión (cue activo «Balada»)
    rack.showMode(Mode::Cues);
    app.settle(600);
    (void)src.resetXruns();
    rig.settle(300);
    shootShell("IMG-06-cues.png", 900);
    // R3-7: pestaña MAPPING con las mismas teclas y PC
    rack.showMode(Mode::Mapping);
    app.settle(600);
    (void)src.resetXruns();
    rig.settle(300);
    shootShell("IMG-08-mapping.png", 900);
    rack.showMode(Mode::Rack);
    app.settle(300);

    // ---- Remoto: el MISMO motor lo sirve; se lanza Chromium headless (Node) y mientras tanto se bombea el motor
    {
        (void)src.resetXruns(); // los cortes de la apertura de editores no son del remoto
        rig.settle(500);
        const auto script = (repoRoot / "remote-ui" / "scripts" / "capture-ws286-attach.mjs").string();
        juce::StringArray args;
        args.add("node");
        args.add(juce::String(script));
        args.add(juce::String(std::to_string(rig.started.port)));
        args.add(juce::String(rig.discovery->token));
        args.add(juce::String(out.string()));
        juce::ChildProcess node;
        REQUIRE(node.start(args));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(180);
        // R3-2: los cortes los provoca la propia captura (Chromium compite por CPU con el motor simulado): se reinician
        // cada 100 ms para que ninguna captura del remoto enseñe uno
        auto lastReset = std::chrono::steady_clock::now();
        while (node.isRunning() && std::chrono::steady_clock::now() < deadline)
        {
            rig.pumpOnce();
            if (std::chrono::steady_clock::now() - lastReset > std::chrono::milliseconds(100))
            {
                (void)src.resetXruns();
                lastReset = std::chrono::steady_clock::now();
            }
        }
        const bool timedOut = node.isRunning();
        if (timedOut)
            node.kill();
        std::cout << "[286] remoto: " << node.readAllProcessOutput().toStdString() << std::endl;
        REQUIRE_FALSE(timedOut);
        CHECK(node.getExitCode() == 0);
    }

    // ---- Limpieza: nada de ventanas vivas al terminar
    for (const auto id : all)
        (void)src.closeEditor(id);
    const bool clean = rig.waitFor([&] { return rig.rawState()["editors"].empty(); }, std::chrono::seconds(30));
    REQUIRE(clean);
    fg.note("fin ws286 r2");
    CHECK_FALSE((fg.last.pid == ownPid() && initialPid != ownPid()));
}

// ---- R3-6: el Rack con muchos canales y la vista general («Todos») con picos en dos canales
TEST_CASE("ws286 r3 captures: the rack with 22 channels and the overview", "[ws286][r2][r3big][window]")
{
    const auto out = outputDir();
    if (out.empty())
        SKIP("WS_286_OUT vacío: capturas de la web desactivadas");
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-295 (d): BACKLINEDSP_TEST_LANG; sin ella, español
    WS_NO_FOREGROUND_STEAL();
    namespace fsx = std::filesystem;
    const fsx::path repoRoot = fsx::path(BACKLINEDSP_TEST_FIXTURES_DIR).parent_path().parent_path().parent_path();
    const fsx::path dist = repoRoot / "remote-ui" / "dist";
    REQUIRE(fsx::exists(dist / "index.html"));
    // Entradas 1-6: senoides suaves de nivel distinto; 7 y 8: sobre 0 dBFS (pico). Sin plugins: sólo canales.
    const auto input = [](int channel, std::int64_t sample) -> float
    {
        const double amp = channel >= 7 ? 1.2 : 0.08 + 0.05 * channel;
        return static_cast<float>(
            amp * std::sin(6.283185307179586 * (110.0 * channel) * static_cast<double>(sample) / 48000.0));
    };
    SampleRig rig(fs::path{}, dist, nullptr, input);
    auto& src = rig.source;
    const auto ok = [&](CommandResult r, const char* what)
    {
        INFO(what);
        REQUIRE((r == CommandResult::Ok || r == CommandResult::NoChange));
        rig.settle(100);
    };
    for (const std::uint32_t id : {1U, 2U})
        ok(src.removePlugin(PluginId{id}), "quitar plugin de ejemplo");
    ok(src.renameChannel(ChannelId{1}, sessionName("Voz principal")), "n1");
    ok(src.renameChannel(ChannelId{2}, sessionName("Voz 2")), "n2");
    ok(src.renameChannel(ChannelId{3}, sessionName("Bajo DI")), "n3");
    ok(src.renameChannel(ChannelId{4}, sessionName("Guitarra 1")), "n4");
    ok(src.renameChannel(ChannelId{5}, sessionName("Reverb")), "n5");
    const std::vector<std::string> names{"Kick",   "Snare",  "Hi-hat",     "Tom 1",    "Tom 2",    "Tom 3",
                                         "OH L",   "OH R",   "Guitarra 2", "Acústica", "Teclas L", "Teclas R",
                                         "Coro 1", "Coro 2", "Coro 3",     "Percusión"};
    std::vector<ChannelId> added;
    std::set<std::uint32_t> saturating; // WS-302: los dos canales que saturan en el modo determinista
    for (std::size_t i = 0; i < names.size(); ++i)
    {
        ok(src.addChannel(sessionName(names[i])), "añadir canal");
        const auto id = src.state().channels.back().id;
        added.push_back(id);
        if (names[i] == "Snare" || names[i] == "Guitarra 2")
            saturating.insert(id.value);
        // «Snare» (entrada 7) y «Guitarra 2» (entrada 8) son los dos que saturan; el resto, entradas 1-6
        const int port = names[i] == "Snare" ? 7 : names[i] == "Guitarra 2" ? 8 : static_cast<int>(i % 6) + 1;
        ok(src.setChannelPatch(id, true, {port}), "entrada del canal");
    }
    ok(src.addGroupFrom(added.front(), sessionName("Batería")), "grupo Batería");
    ok(src.renameChannel(src.state().channels.back().id, sessionName("Batería")), "nombre del grupo");
    ok(src.setMute(ChannelId{4}, false), "Guitarra 1 abierta");
    ok(src.renameSnapshot(src.state().snapshots.front().id, sessionName("Balada")), "nombre del cue");
    ok(src.saveSessionAs(sessionFilePath().string()), "guardar como: nombre de sesion de escenario");
    rig.settle(500);
    std::cout << "[286] canales en la sesion grande: " << src.state().channels.size() << std::endl;

    ForegroundLog fg;
    fg.note("inicio ws286 r3big");
    if (captureFrozen())
        src.setFrozenLevels(frozenLevels(saturating)); // WS-302 (y1)
    SampleApp app(rig, {});
    app.root.setSize(kWidth, 900);
    app.shell->setBounds(0, 0, kWidth, 900);
    app.settle(600);
    auto& rack = app.rack();
    app.settle(2500); // con señal: los picos retenidos de los dos canales
    app.tick();
    const auto shoot = [&](const char* name)
    {
        (void)src.resetXruns();
        rig.settle(300);
        app.settle(300);
        const auto image = app.shot2x();
        savePng(image, out / name);
        std::cout << "[286] " << name << " " << image.getWidth() << "x" << image.getHeight() << std::endl;
    };
    const auto banks = computeBanks(src.state().channels);
    std::string allId;
    std::string firstGroup;
    for (const auto& b : banks)
    {
        if (b.kind == BankKind::All)
            allId = b.id;
        else if (b.kind == BankKind::Group && firstGroup.empty())
            firstGroup = b.id;
    }
    REQUIRE_FALSE(allId.empty());
    std::cout << "[286] bancos: " << banks.size() << " barra=" << rack.bankBarShown() << std::endl;
    // IMG-07b (opcional): un banco con la barra
    if (!firstGroup.empty())
    {
        rack.selectBank(firstGroup);
        app.settle(1200);
        shoot("IMG-07b-bancos.png");
    }
    rack.selectBank(allId);
    app.settle(1500);
    std::cout << "[286] vista general: " << rack.overviewMode() << std::endl;
    shoot("IMG-07-vista-general.png");
    fg.note("fin ws286 r3big");
}

TEST_CASE("ws286 captures: rack, chain and channels of the sample session on the simulated engine", "[ws286][capture]")
{
    const auto out = outputDir();
    if (out.empty())
        SKIP("WS_286_OUT vacío: capturas de la web desactivadas");
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-295 (d): BACKLINEDSP_TEST_LANG; sin ella, español
    auto loaded = loadSessionFile(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline");
    REQUIRE(loaded.session.has_value());
    auto session = std::move(*loaded.session);
    MockEngine::applyScenario(session, MockScenario::Demo);
    // «Bus FX» es un bus de verdad (estéreo, sin entrada física) para que el envío de «Voz principal» tenga a dónde ir.
    for (auto& channel : session.channels)
        if (channel.id == ChannelId{4})
        {
            channel.kind = ChannelKind::Bus;
            channel.busWidth = 2;
            channel.in.clear();
        }
    auto engine = std::make_unique<MockEngine>(std::move(session), EditionLimits::unlimited());
    renameChannelsForLanguage(*engine); // WS-302 (y3): canales del archivo de ejemplo al idioma de la captura
    // Cues de la web: «Balada», «Rock», «Acústica»; la activa es la primera.
    {
        const auto snaps = engine->state().snapshots;
        REQUIRE(snaps.size() >= 2);
        REQUIRE(engine->renameSnapshot(snaps[0].id, sessionName("Balada")) == CommandResult::Ok);
        REQUIRE(engine->renameSnapshot(snaps[1].id, "Rock") == CommandResult::Ok);
        const auto firstId = snaps[0].id;
        if (snaps.size() >= 3)
            REQUIRE(engine->renameSnapshot(snaps[2].id, sessionName("Ac\xC3\xBAstica")) == CommandResult::Ok);
        else
            REQUIRE(engine->saveSnapshot(sessionName("Ac\xC3\xBAstica")) == CommandResult::Ok);
        (void)firstId; // el cue activo ya es el primero: no se llama a `recall` (recolocaría el bypass de la demo)
        for (const auto& s : engine->state().snapshots)
            std::cout << "[286] cue " << s.name << std::endl;
        std::cout << "[286] cue activo: " << engine->state().activeSnapshotIndex << std::endl;
    }
    // Cadena de «Voz principal»: dos ramas en paralelo que se unen (EQ y Dinámica), la entrada de «Voz 2» como key de
    // la Dinámica y un envío post-fader al bus; la latencia del canal sale de las ramas.
    using namespace chain_test;
    engine->disconnect(ch(1), epPlugin(1), epPlugin(2), InputPort::Main);
    engine->connect(ch(1), epIn(), epPlugin(2), InputPort::Main);
    engine->connect(ch(1), epPlugin(1), epPre(), InputPort::Main);
    engine->connect(ch(1), epOther(2), epPlugin(2), InputPort::Sidechain);
    engine->addSend(ch(1), SendTarget::toBus(ch(4)), false);
    const auto sends = engine->chainState(ch(1)).sends;
    if (!sends.empty())
        engine->setSendLevel(ch(1), sends.front().id, -6.0f, false);

    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    AppShell shell(*engine, options);
    shell.setSize(kWidth, kHeight);
    shell.setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
    const auto shoot = [&](const char* name, int height)
    {
        shell.setSize(kWidth, height);
        shell.refresh(juce::Time::getMillisecondCounter());
        const auto image = snapshot2x(shell);
        savePng(image, out / name);
        std::cout << "[286] " << name << " " << image.getWidth() << "x" << image.getHeight() << std::endl;
    };
    shoot("IMG-01-rack.png", 900);
    shell.rack().showMode(Mode::Chain);
    REQUIRE(shell.rack().chainView() != nullptr);
    shell.rack().chainView()->setChannel(ch(1));
    shell.rack().chainView()->setChainThumbnails(true); // botón «Miniaturas» encendido
    shoot("IMG-02-cadena.png", 720);
    shell.rack().showMode(Mode::Channels);
    REQUIRE(shell.rack().channelsView() != nullptr);
    shell.rack().channelsView()->selectChannel(ch(1));
    shoot("IMG-04-canales.png", 900);
}

TEST_CASE("ws286 captures: plugin screen with the real TDR Nova editor", "[ws286][capture][real][window][plugins]")
{
    const auto out = outputDir();
    if (out.empty())
        SKIP("WS_286_OUT vacío: capturas de la web desactivadas");
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-295 (d): BACKLINEDSP_TEST_LANG; sin ella, español
    if (envText("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    WS_NO_FOREGROUND_STEAL();
    namespace fsx = std::filesystem;
    const fsx::path source = envText("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3");
    const auto names = test::real_plugins::allowedVst3(); // TDR Nova y Supermassive: los únicos gratuitos permitidos
    // Carpeta propia (dentro del repositorio, WS-250) con copias de los dos .vst3: el escáner no recorre los demás
    // plugins
    const auto dir = fsx::temp_directory_path() / ("ws286-vst3-" + std::to_string(std::random_device{}()));
    fsx::create_directories(dir);
    struct Cleanup
    {
        fsx::path path;
        ~Cleanup()
        {
            std::error_code ignored;
            fsx::remove_all(path, ignored);
        }
    } cleanup{dir};
    if (const auto why = copyAllowedRealVst3(source, names, dir); !why.empty())
        SKIP(why);
    EditorRig rig(dir);
    REQUIRE(rig.scan());
    const auto find = [&](const std::string& token)
    {
        const auto& catalog = rig.source.catalog();
        const auto it = std::find_if(catalog.begin(), catalog.end(), [&](const PluginDescription& d)
                                     { return d.ref.name.find(token) != std::string::npos; });
        REQUIRE(it != catalog.end());
        return it->ref.name;
    };
    const auto novaName = find("Nova");
    const auto superName = find("Supermassive");
    // Nombres de la sesión de ejemplo: ch4 «Ambiente» (antes «Bus FX» en el archivo) y el bus ch5 «Bus FX».
    renameChannelsForLanguage(rig.source); // WS-302 (y3)
    REQUIRE(rig.source.renameChannel(ChannelId{4}, sessionName("Ambiente")) == CommandResult::Ok);
    REQUIRE(rig.source.renameChannel(ChannelId{5}, sessionName("Bus FX")) == CommandResult::Ok);
    rig.settle(300);
    // La sesión de ejemplo no lleva los plugins de su archivo (referencias a plugins que no están en este equipo):
    // fuera.
    for (const std::uint32_t id : {1U, 2U})
        (void)rig.source.removePlugin(PluginId{id});
    rig.settle(300);
    // Nombre y cue de la web: «Bar La Ruta - viernes» (nombre del archivo; «Guardar como» deja la sesión limpia) y
    // «Balada».
    {
        const auto snaps = rig.source.state().snapshots;
        REQUIRE_FALSE(snaps.empty());
        REQUIRE(rig.source.renameSnapshot(snaps[0].id, sessionName("Balada")) == CommandResult::Ok);
    }
    // Supermassive sólo es estéreo: los dos plugins van al bus (estéreo), como en los tests reales de WS-124.
    const auto first = rig.addPlugin(novaName, 5);
    const auto second = rig.addPlugin(superName, 5);
    REQUIRE(first.value != 0);
    REQUIRE(second.value != 0);
    REQUIRE(rig.source.pluginDetail(first).hasEditor);
    REQUIRE(rig.source.pluginDetail(second).hasEditor);

    ForegroundLog fg;
    fg.note("inicio ws286");
    const auto initialPid = fg.last.pid;
    App app(rig, {});
    app.root.setSize(kWidth, kHeight);
    app.shell->setBounds(0, 0, kWidth, kHeight);
    app.settle(300);
    auto& rack = app.rack();
    const auto thumbnailPublished = [&](PluginId id)
    {
        for (const auto& channel : rig.source.state().channels)
            for (const auto& slot : channel.slots)
                if (slot.id == id)
                    return slot.thumbnail.present();
        return false;
    };
    // El motor captura la miniatura del editor a los 0,8 s de abrirlo: se abren los dos (uno tras otro, cada apertura
    // tras la guarda) para que la columna de la cadena enseñe la captura real de cada plugin; se acaba en TDR Nova.
    for (const auto id : {second, first})
    {
        if (id == second)
            rack.showPluginScreen(true, id);
        else
            rack.pluginScreen()->showPlugin(id);
        REQUIRE(rack.pluginScreenVisible());
        app.openGuarded(id, "panel del plugin");
        fg.note("panel abierto");
        REQUIRE(rig.waitFor([&] { return thumbnailPublished(id); }, std::chrono::seconds(30)));
        app.settle(1200);
    }
    app.settle(1500); // la ventana sin marco tarda en pintar, y la columna pide las miniaturas
    app.tick();
    // «Guardar como»: el nombre de la sesión es el del archivo y la sesión queda limpia (sin el punto de «sin
    // guardar»).
    REQUIRE(rig.source.saveSessionAs(sessionFilePath().string()) == CommandResult::Ok);
    rig.settle(600);
    rack.pluginScreen()->refresh(); // la columna de la cadena relee las miniaturas ya publicadas
    app.settle(800);
    app.tick();

    for (const auto id : {first, second})
        for (const auto& channel : rig.source.state().channels)
            for (const auto& slot : channel.slots)
                if (slot.id == id)
                {
                    const auto payload = rig.source.thumbnailPayload(id);
                    std::cout << "[286] miniatura de " << slot.label << ": presente=" << slot.thumbnail.present()
                              << " viva=" << slot.thumbnail.live << " ancho=" << slot.thumbnail.width << " payload="
                              << (payload ? (payload->none ? "none" : std::to_string(payload->bytes.size()) + " bytes")
                                          : "nulo")
                              << std::endl;
                    if (payload && !payload->none)
                    {
                        ThumbnailCache probe;
                        const auto img = probe.imageFor(id, payload);
                        std::cout << "[286]   decodificada: "
                                  << (img.isValid() ? std::to_string(img.getWidth()) + "x" +
                                                          std::to_string(img.getHeight()) + " centro=" +
                                                          img.getPixelAt(img.getWidth() / 2, img.getHeight() / 2)
                                                              .toString()
                                                              .toStdString()
                                                    : std::string("invalida"))
                                  << std::endl;
                    }
                }
    auto image = snapshot2x(*app.shell);
    const auto hw = freshWindow(rig, first, "IMG-03");
    const auto shot = backlinedsp::ws131::captureLogical(hw);
    std::cout << "[286] editor: "
              << (shot.isValid() ? std::to_string(shot.image.getWidth()) + "x" + std::to_string(shot.image.getHeight())
                                 : "sin imagen")
              << " fisicos, DPI x" << shot.dpiScale << ", no negros " << nonBlackPercent(shot.image) << " %"
              << std::endl;
    REQUIRE(shot.isValid());
    REQUIRE(nonBlackPercent(shot.image) > 20.0);
    auto* screen = rack.pluginScreen();
    REQUIRE(screen != nullptr);
    const auto body = screen->bodyBounds();
    const auto origin = app.shell->getLocalPoint(screen, body.getPosition());
    std::cout << "[286] hueco del editor " << body.getWidth() << "x" << body.getHeight() << " lógicos; editor "
              << shot.logicalWidth() << "x" << shot.logicalHeight() << " lógicos" << std::endl;
    image = composeOnSoftware(image, shot, origin, body);
    savePng(image, out / "IMG-03-canal-y-plugins.png");
    std::cout << "[286] IMG-03-canal-y-plugins.png " << image.getWidth() << "x" << image.getHeight() << std::endl;

    // Limpieza: nada de ventanas vivas al terminar
    REQUIRE(rack.pluginScreen()->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    app.settle(300);
    (void)rig.source.closeEditor(first);
    (void)rig.source.closeEditor(second);
    const bool clean = rig.waitFor([&] { return rig.rawState()["editors"].empty(); }, std::chrono::seconds(30));
    REQUIRE(clean);
    fg.note("fin ws286");
    CHECK_FALSE((fg.last.pid == ownPid() && initialPid != ownPid()));
}
