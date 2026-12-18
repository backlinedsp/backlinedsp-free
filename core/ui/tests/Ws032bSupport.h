#pragma once

// WS-032 (b): banco de pruebas de la pantalla del plugin sobre el motor real (audio simulado, en el propio proceso) con
// un formato de plugin de prueba que SI tiene editor (ProbeEditor) y otro que no (ProbeNoGui, como un CLAP sin GUI).
// El hilo del test hace de main del motor y de hilo de mensajes de JUCE. Sin dispositivos de audio ni MIDI reales y sin
// entrada simulada. Las ventanas reales (las crea el motor al hacer editor.open) sólo se abren tras comprobar el primer
// plano y la inactividad del usuario (WindowTestGate.h) y siempre FUERA de la zona visible del escritorio.

#include "../../tests/support/RealPluginAllowList.h" // WS-255
#include "CaptureCompose.h"
#include "TestTmp.h" // WS-366
#include "WindowTestGate.h"
#include "Ws025Support.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/control/MidiInput.h"
#include "backlinedsp/plugins/EditorDisplay.h"
#include "backlinedsp/plugins/PluginFormat.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "plugins/JucePluginFormats.h"
#include "plugins/JucePluginInstance.h"
#include "plugins/ScannerInternal.h"
#include "protocol/EngineClient.h"

#include <cstdlib>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <random>
#include <thread>

namespace backlinedsp::ws032b
{
namespace fs = std::filesystem;

inline constexpr const char* kEditorPlugin = "ProbeEditor"; ///< con editor nativo
inline constexpr const char* kNoGuiPlugin = "ProbeNoGui";   ///< sin editor (CLAP sin clap.gui)
inline constexpr const char* kSecondEditorPlugin = "ProbeEditorTwo";

/// WS-255: copia a `dir` (la carpeta propia que recorre el escáner real) los VST3 reales `names` de `source`, sólo si
/// están en la lista de plugins gratuitos (core/tests/support/RealPluginAllowList.h). Devuelve por qué no se pudo
/// (para el SKIP) o vacío si se copiaron todos.
inline std::string copyAllowedRealVst3(const fs::path& source, const std::vector<std::string>& names,
                                       const fs::path& dir)
{
    for (const auto& name : names)
    {
        if (!test::real_plugins::allowed(name))
            return test::real_plugins::rejection(name);
        const auto file = source / (name + ".vst3");
        if (!fs::exists(file))
            return "no esta instalado: " + file.string();
        fs::copy(file, dir / file.filename(), fs::copy_options::recursive | fs::copy_options::overwrite_existing);
    }
    return {};
}

class ProbeEditorComponent final : public juce::AudioProcessorEditor
{
public:
    ProbeEditorComponent(juce::AudioProcessor& processor, bool resizable) : juce::AudioProcessorEditor(processor)
    {
        setSize(480, 320);
        setResizable(resizable, false); // WS-063: sólo un editor redimensionable se estira a la pantalla completa
    }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colours::darkslateblue);
    }
};

/// WS-073: con true, los ProbePlugin que se creen a partir de ahora llevan tres parámetros más (Threshold, Ratio, Mix),
/// los que hacen falta para que el mini-panel de la tarjeta tenga al menos dos claves. Por defecto false: los demás
/// tests no cambian. Lo activa `ProbeExtraParams`.
/// WS-123 (UI): milisegundos que tarda `ProbeFormat::instantiate` en devolver el plugin (0 = al instante). Simula un
/// plugin lento: el motor lo instancia en su hilo main, que queda bloqueado todo ese tiempo.
inline std::atomic<int>& probeInstantiateDelayMs()
{
    static std::atomic<int> delay{0};
    return delay;
}

inline bool& probeExtraParams()
{
    static bool enabled = false;
    return enabled;
}
struct ProbeExtraParams
{
    ProbeExtraParams()
    {
        probeExtraParams() = true;
    }
    ~ProbeExtraParams()
    {
        probeExtraParams() = false;
    }
};

/// WS-083: con un texto no vacío, los ProbePlugin que se creen a partir de ahora guardan ese texto como estado
/// (`getStateInformation`) y registran en `probeStatesReceived()` cada estado que reciben (`setStateInformation`). Por
/// defecto vacío: los demás tests no cambian. Lo activa `ProbeInitialState`.
inline std::string& probeInitialState()
{
    static std::string state;
    return state;
}
inline std::vector<std::string>& probeStatesReceived()
{
    static std::vector<std::string> received;
    return received;
}
inline std::mutex& probeStateMutex()
{
    static std::mutex mutex;
    return mutex;
}
/// WS-083: las instancias vivas de ProbePlugin, para que un test cambie un parámetro "desde el plugin" (como haría su
/// editor) y el motor marque su estado como pendiente de capturar. Se toca sólo desde el hilo del test.
class ProbePlugin;
inline std::vector<ProbePlugin*>& probeInstances()
{
    static std::vector<ProbePlugin*> instances;
    return instances;
}
struct ProbeInitialState
{
    explicit ProbeInitialState(std::string state)
    {
        probeInitialState() = std::move(state);
        const std::lock_guard lock(probeStateMutex());
        probeStatesReceived().clear();
    }
    ~ProbeInitialState()
    {
        probeInitialState().clear();
    }
};

/// Efecto de paso con un parámetro y, según `withEditor`, un editor de 480 x 320.
class ProbePlugin final : public juce::AudioPluginInstance
{
public:
    ProbePlugin(std::string name, bool withEditor)
        : juce::AudioPluginInstance(juce::AudioProcessor::BusesProperties()
                                        .withInput("In", juce::AudioChannelSet::stereo(), true)
                                        .withOutput("Out", juce::AudioChannelSet::stereo(), true)),
          name_(std::move(name)), withEditor_(withEditor)
    {
        juce::AudioProcessor::addParameter(new juce::AudioParameterFloat(
            juce::ParameterID{"1001", 1}, "Gain", juce::NormalisableRange<float>(0.0f, 1.0f), 0.5f));
        probeInstances().push_back(this); // WS-083
        if (probeExtraParams())           // WS-073
        {
            juce::AudioProcessor::addParameter(new juce::AudioParameterFloat(
                juce::ParameterID{"1002", 1}, "Threshold", juce::NormalisableRange<float>(0.0f, 1.0f), 0.6f));
            juce::AudioProcessor::addParameter(new juce::AudioParameterFloat(
                juce::ParameterID{"1003", 1}, "Ratio", juce::NormalisableRange<float>(0.0f, 1.0f), 0.3f));
            juce::AudioProcessor::addParameter(new juce::AudioParameterFloat(
                juce::ParameterID{"1004", 1}, "Mix", juce::NormalisableRange<float>(0.0f, 1.0f), 1.0f));
        }
    }

    ~ProbePlugin() override
    {
        std::erase(probeInstances(), this); // WS-083
    }
    /// WS-083: mueve el primer parámetro como lo haría el editor del plugin (cambio de origen «plugin»).
    void tweakFromPlugin()
    {
        auto& params = getParameters();
        if (!params.isEmpty())
            params[0]->setValueNotifyingHost(params[0]->getValue() > 0.5f ? 0.2f : 0.8f);
    }

    void fillInPluginDescription(juce::PluginDescription& d) const override
    {
        d.name = name_;
        d.descriptiveName = name_;
        d.pluginFormatName = "Internal";
        d.manufacturerName = "BacklineDSP";
        d.version = "1.0.0";
        d.fileOrIdentifier = name_;
        d.uniqueId = 0x57533332;
        d.numInputChannels = 2;
        d.numOutputChannels = 2;
    }
    const juce::String getName() const override
    {
        return name_;
    }
    void prepareToPlay(double, int) override
    {
    }
    void releaseResources() override
    {
    }
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override
    {
    }
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override
    {
        const auto out = layouts.getMainOutputChannelSet();
        return layouts.getMainInputChannelSet() == out &&
               (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
    }
    double getTailLengthSeconds() const override
    {
        return 0.0;
    }
    bool acceptsMidi() const override
    {
        return false;
    }
    bool producesMidi() const override
    {
        return false;
    }
    juce::AudioProcessorEditor* createEditor() override
    {
        return withEditor_ ? new ProbeEditorComponent(*this, name_ == kEditorPlugin) : nullptr;
    }
    bool hasEditor() const override
    {
        return withEditor_;
    }
    int getNumPrograms() override
    {
        return 1;
    }
    int getCurrentProgram() override
    {
        return 0;
    }
    void setCurrentProgram(int) override
    {
    }
    const juce::String getProgramName(int) override
    {
        return {};
    }
    void changeProgramName(int, const juce::String&) override
    {
    }
    void getStateInformation(juce::MemoryBlock& block) override
    {
        if (!stateText_.empty()) // WS-083
            block.append(stateText_.data(), stateText_.size());
    }
    void setStateInformation(const void* data, int size) override
    {
        if (data == nullptr || size <= 0) // WS-083
            return;
        stateText_.assign(static_cast<const char*>(data), static_cast<std::size_t>(size));
        const std::lock_guard lock(probeStateMutex());
        probeStatesReceived().push_back(stateText_);
    }

private:
    std::string name_;
    bool withEditor_;
    std::string stateText_ = probeInitialState(); // WS-083
};

/// Formato de prueba (VST3 para el motor): instancia cualquier descripción; el nombre decide si hay editor.
class ProbeFormat final : public PluginFormat
{
public:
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
    void instantiate(const PluginDescription& description, const ProcessSetup&, InstantiateCallback done) override
    {
        const bool editor = description.ref.name != kNoGuiPlugin;
        if (const int delay = probeInstantiateDelayMs().load(); delay > 0) // WS-123 (UI): plugin lento
            std::this_thread::sleep_for(std::chrono::milliseconds(delay));
        // WS-083: con estado de prueba activo, el codec es el de un VST3 de verdad (el único que las cadenas de Reaper
        // exportan con estado); si no, el de siempre.
        done(plugins_detail::wrapJucePlugin(std::make_unique<ProbePlugin>(description.ref.name, editor), description,
                                            probeInitialState().empty() ? "juce.probe" : "juce.vst3"),
             {});
    }
};

/// Dos pantallas virtuales (WS-068) a la derecha de TODAS las reales, con la misma lista que ve el host de editores del
/// motor de prueba (no incluye las reales). La 0 cubre la raíz de las pantallas de prueba (`offscreenOrigin()`).
inline constexpr int kVirtualDisplayCount = 2;

inline std::vector<EditorDisplay> makeVirtualDisplays()
{
    const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds(false);
    const int base = total.getRight() + 300;
    std::vector<EditorDisplay> displays(kVirtualDisplayCount);
    displays[0] = {base, total.getY() + 50, 1500, 1000, base, total.getY() + 50, 1500, 960, 1.0, true};
    displays[1] = {base + 1600, total.getY() + 50, 1280, 800, base + 1600, total.getY() + 50, 1280, 760, 1.0, false};
    return displays;
}

inline std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

/// Motor real con audio simulado, escáner de mentira con tres plugins (kEditorPlugin, kSecondEditorPlugin y
/// kNoGuiPlugin) y la fuente conectada. El hilo del test bombea el motor, JUCE y la fuente.
struct EditorRig
{
    /// WS-113: con `realVst3Dir` el motor carga plugins VST3 REALES de esa carpeta (formato JUCE y el escáner real de
    /// `backlinedsp-free --scan-worker`, WS_SCAN_WORKER_APP) en vez de los de prueba; sólo para los casos que se
    /// activan con WS_PLUGIN_TESTS=1. WS-114 (d): con `midiInbox` el motor lee el MIDI de esa cola
    /// (`EngineOptions::midiInbox`), que el test llena sin dispositivo MIDI real; sin ella, como siempre.
    explicit EditorRig(const fs::path& realVst3Dir = {}, std::shared_ptr<MidiInbox> midiInbox = nullptr)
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
        options.remoteUiDirectory = fs::path{};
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
        options.audioEngineFactory = [] { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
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

    ~EditorRig()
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

    EditorRig(const EditorRig&) = delete;
    EditorRig& operator=(const EditorRig&) = delete;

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

/// Aserción previa de seguridad (regla del proyecto tras el incidente del 2026-10-29): motivo por el que mandar esta
/// colocación al motor tocaría el escritorio real, o vacío si es segura. El motor de las pruebas sólo conoce las
/// pantallas virtuales (WS-068): `fullscreen=true` es segura únicamente si `display` es una de ellas; unos bounds que
/// cortan el escritorio real lo tocan igual.
inline std::string placementHazard(const EditorPlacement& p)
{
    if (p.fullscreen && (p.display < 0 || p.display >= kVirtualDisplayCount))
        return "fullscreen=true en un display que no es virtual: ocuparia una pantalla real";
    const auto desktop = juce::Desktop::getInstance().getDisplays().getTotalBounds(false).expanded(16);
    const juce::Rectangle<int> area(p.x, p.y, std::max(1, p.width), std::max(1, p.height));
    if (area.intersects(desktop))
        return "bounds dentro del escritorio real";
    return {};
}

/// Si no se puede abrir una ventana de prueba ahora (otra aplicación en primer plano o el usuario trabajando), el
/// motivo.
inline std::string windowBlocker()
{
    return test::windowTestBlocker();
}
} // namespace backlinedsp::ws032b

/// Antes de cada apertura: falla si la colocación tocaría el escritorio real y, si no, SKIP con el motivo cuando no se
/// puede abrir una ventana ahora (regla del proyecto: comprobar antes de cada apertura).
#define WS032B_BEFORE_OPEN(screen_)                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        const auto hazard_ = ::backlinedsp::ws032b::placementHazard((screen_).editorPlacement());                      \
        INFO("colocacion insegura, no se abre: " << hazard_);                                                          \
        REQUIRE(hazard_.empty());                                                                                      \
        if (const auto blocker_ = ::backlinedsp::ws032b::windowBlocker(); !blocker_.empty())                           \
            SKIP("ventana de prueba no abierta: " << blocker_);                                                        \
    } while (false)
