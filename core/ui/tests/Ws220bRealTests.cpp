// WS-220 (b): «Escuchar sin plugin» desde la pantalla de plugin sobre el motor REAL en proceso (ProtocolRackSource,
// carpeta de datos y puertos propios, audio SIMULADO en modo manual: el test hace de hilo de audio; nunca un
// dispositivo real; ningún .vst3 se carga ni se escanea: el catálogo se rellena a mano con un plugin de ganancia de -12
// dB definido aquí). Pulsar el botón: el plugin deja de procesar (la salida sube ~4x), el bypass guardado no cambia y
// la sesión sigue limpia; mantenerlo más que la caducidad (2 s) lo sigue manteniendo porque el temporizador del hilo de
// mensajes renueva cada 500 ms; soltarlo y cerrar la pantalla con el botón pulsado devuelven el audio al plugin. Sin
// ventanas reales y sin entrada simulada (se usa la API del botón). Nombres de caso sólo ASCII; lo que se cuenta sale
// por «[08]».

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/plugins/PluginFormat.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "plugins/JucePluginInstance.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

constexpr const char* kGainUid = "ws220b.gain";

PluginDescription gainDescription()
{
    PluginDescription description;
    description.ref.format = PluginFormatId::Vst3;
    description.ref.uid = kGainUid;
    description.ref.name = "WS220b Gain";
    description.ref.vendor = "BacklineDSP";
    description.ref.version = "1.0.0";
    description.category = "Fx|Test";
    description.numInputs = 2;
    description.numOutputs = 2;
    return description;
}

/// Efecto de ganancia fija de -12 dB (x0,25), sin editor: cuando procesa, la salida baja; en bypass, no.
class GainPlugin final : public juce::AudioPluginInstance
{
public:
    GainPlugin()
        : juce::AudioPluginInstance(juce::AudioProcessor::BusesProperties()
                                        .withInput("In", juce::AudioChannelSet::stereo(), true)
                                        .withOutput("Out", juce::AudioChannelSet::stereo(), true))
    {
        juce::AudioProcessor::addParameter(new juce::AudioParameterFloat(
            juce::ParameterID{"1001", 1}, "Gain", juce::NormalisableRange<float>(0.0f, 1.0f), 0.5f));
    }
    void fillInPluginDescription(juce::PluginDescription& d) const override
    {
        d.name = "WS220b Gain";
        d.descriptiveName = d.name;
        d.pluginFormatName = "Internal";
        d.manufacturerName = "BacklineDSP";
        d.version = "1.0.0";
        d.fileOrIdentifier = d.name;
        d.uniqueId = 0x57533232;
        d.numInputChannels = 2;
        d.numOutputChannels = 2;
    }
    const juce::String getName() const override
    {
        return "WS220b Gain";
    }
    void prepareToPlay(double, int) override
    {
    }
    void releaseResources() override
    {
    }
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        buffer.applyGain(0.25f);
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
        return nullptr;
    }
    bool hasEditor() const override
    {
        return false;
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
    void getStateInformation(juce::MemoryBlock&) override
    {
    }
    void setStateInformation(const void*, int) override
    {
    }
};

class GainFormat final : public PluginFormat
{
public:
    PluginFormatId id() const noexcept override
    {
        return PluginFormatId::Vst3;
    }
    std::vector<std::filesystem::path> defaultSearchPaths() const override
    {
        return {};
    }
    std::vector<PluginDescription> describeFile(const std::filesystem::path&) override
    {
        return {};
    }
    void instantiate(const PluginDescription& description, const ProcessSetup&, InstantiateCallback done) override
    {
        done(plugins_detail::wrapJucePlugin(std::make_unique<GainPlugin>(), description, "juce.probe"), {});
    }
};

struct Holder
{
    std::atomic<audio_detail::SimulatedAudioEngine*> sim{nullptr};
};

/// ch1 [pl1 = Gain -12 dB], ch2 sin plugins, sobre el dispositivo SIMULADO en modo manual.
SessionModel liveSession(bool absent)
{
    auto session = routingSession();
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    PluginModel plugin;
    plugin.id = PluginId{1};
    plugin.ref = gainDescription().ref;
    if (absent) // el plugin está en la sesión pero NO en el catálogo (archivo ausente): se carga como `notInCatalog`
        plugin.ref.uid = "ws220b.absent";
    plugin.label = plugin.ref.name;
    session.snapshots.clear();
    session.channels.resize(2);
    for (auto& channel : session.channels)
    {
        channel.sends.clear();
        channel.chain.clear();
    }
    session.channels[0].in = {1};
    session.channels[0].out = {1};
    session.channels[1].in = {2};
    session.channels[1].out = {2};
    session.channels[0].chain = {PluginId{1}};
    session.plugins = {plugin};
    session.nextId.pl = 2;
    return session;
}

struct Rig
{
    explicit Rig(bool absent = false)
        : engine(
              liveSession(absent),
              [holder = holder_](EngineOptions& options)
              {
                  options.firstPort = nextPort();
                  options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                  options.autosave = false;
                  options.audio = EngineAudioMode::Device;
                  options.audioEngineFactory = [holder]
                  {
                      audio_detail::SimulatedAudioOptions simulated;
                      simulated.realtime = false;
                      auto sim = std::make_unique<audio_detail::SimulatedAudioEngine>(simulated);
                      holder->sim = sim.get();
                      return sim;
                  };
                  options.pluginFormats = []
                  {
                      std::vector<std::unique_ptr<PluginFormat>> formats;
                      formats.push_back(std::make_unique<GainFormat>());
                      return formats;
                  };
              },
              [](const std::filesystem::path& dataDir)
              {
                  scan_detail::CatalogImpl catalog(dataDir / "plugins");
                  REQUIRE(catalog.load());
                  const auto file = dataDir / "fake-plugins" / "WS220b Gain.vst3";
                  std::filesystem::create_directories(file.parent_path());
                  std::ofstream(file) << "ws220b";
                  catalog.store(file, scan_detail::fileSignature(file), {gainDescription()});
                  REQUIRE(catalog.save());
              })
    {
        // El dispositivo abre en el hilo de dispositivos: el test entrega bloques hasta que el simulado los acepta.
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (auto* sim = holder_->sim.load(); sim != nullptr && sim->renderBlocks(1) == 1)
                break;
            std::this_thread::sleep_for(5ms);
        }
        REQUIRE(holder_->sim.load() != nullptr);
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
        const std::string expected = absent ? "notInCatalog" : "ready";
        REQUIRE(waitFor([&] { return engine.state().at("plugins").at("pl1").at("instance") == expected; }));
        rack = std::make_unique<RackView>(source, RackViewOptions{Density::Normal, ThemeMode::Dark, false});
        rack->setPluginLibrary(&source, {}); // la biblioteca real del motor, sólo en memoria
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        rack->setSize(1366, 768);
        rack->setVisible(true); // sin ventana: sólo la marca de visibilidad que mira el temporizador
    }

    ~Rig()
    {
        rack.reset();
        source.disconnect();
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 15000ms)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                       juce::MessageManager::getInstance()->runDispatchLoopUntil(2); // el temporizador de renovación
                   },
                   timeout)
            .ok;
    }
    void hold(std::chrono::milliseconds span)
    {
        waitFor([] { return false; }, span);
    }

    /// RMS de la salida física `channel` (desde 1) tras dejar pasar la rampa de 5 ms y los cambios pendientes.
    double rms(int channel)
    {
        auto* sim = holder_->sim.load();
        renderAtLeast(*sim, 60);
        sim->startCapture(4096);
        renderAtLeast(*sim, 120); // 120 bloques de 64 muestras cubren las 4 096 grabadas
        const auto samples = sim->captured(channel);
        REQUIRE(samples.size() >= 4000);
        double sum = 0.0;
        for (const float v : samples)
            sum += static_cast<double>(v) * v;
        return std::sqrt(sum / static_cast<double>(samples.size()));
    }
    static void renderAtLeast(audio_detail::SimulatedAudioEngine& sim, std::uint64_t blocks)
    {
        std::uint64_t done = 0;
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (done < blocks && std::chrono::steady_clock::now() < deadline)
        {
            const auto n = sim.renderBlocks(static_cast<int>(blocks - done));
            done += n;
            if (n == 0)
                std::this_thread::sleep_for(2ms); // dispositivo reabriendo
        }
        REQUIRE(done >= blocks);
    }
    /// Guarda la sesión (la deja limpia) y espera a verla limpia en el estado publicado.
    void saveClean()
    {
        REQUIRE(engine.call(SessionSave{(engine.dataDir.path / "ws220b-clean.wstage").string()}).ok);
        REQUIRE(waitFor([&] { return !source.state().sessionDirty; }));
    }
    const SlotView& slot() const
    {
        return source.state().channels[0].slots[0];
    }

    std::shared_ptr<Holder> holder_ = std::make_shared<Holder>();
    TestEngine engine;
    ProtocolRackSource source;
    std::unique_ptr<RackView> rack;
    double clock = 0.0;
};
} // namespace

TEST_CASE_METHOD(
    JuceFixture,
    "ws220b real: the button stops the plugin without touching the session and closing the screen restores it",
    "[ws220b][ui][real]")
{
    Rig rig;
    rig.hold(150ms);
    REQUIRE(rig.slot().listenBypassKnown); // el motor publica la clave
    CHECK_FALSE(rig.slot().listenBypass);
    rig.saveClean(); // la carga del plugin pudo ensuciar la sesión: se guarda antes de pulsar
    const double chain1 = rig.rms(1);
    const double chain2 = rig.rms(2);
    REQUIRE(chain1 > 0.0);
    REQUIRE(chain2 > 0.05);                                     // ch2 sin plugins: el seno de -18 dBFS (rms ~0,089)
    CHECK(chain1 == Catch::Approx(chain2 * 0.25).epsilon(0.1)); // el plugin baja 12 dB
    std::cout << "[08] real: reposo -> salida ch1 (con plugin) rms " << chain1 << ", ch2 (sin plugins) rms " << chain2
              << "; listenBypass = false, sesion limpia\n";

    rig.rack->showPluginScreen(true, rig.slot().id);
    REQUIRE(rig.rack->pluginScreenVisible());
    auto* screen = rig.rack->pluginScreen();
    auto& button = screen->listenButton();
    REQUIRE(button.isVisible());
    std::cout << "[08] real: pantalla de pl1 abierta; boton \"" << button.text().toStdString() << "\" de "
              << button.getWidth() << " x " << button.getHeight() << " px\n";

    // 1. Pulsar: listenBypass true, bypass guardado false, el plugin deja de procesar, sesión limpia
    REQUIRE(screen->listenPress());
    REQUIRE(rig.waitFor([&] { return rig.slot().listenBypass; }));
    CHECK_FALSE(rig.slot().bypass);
    CHECK_FALSE(rig.source.state().sessionDirty);
    const double dry = rig.rms(1);
    CHECK(dry > 3.0 * chain1);                                // el plugin bajaba 12 dB (x3,98): suena la entrada
    CHECK(rig.rms(2) == Catch::Approx(chain2).epsilon(0.05)); // ch2 intacto
    std::cout
        << "[08] real: pulsar -> plugins.pl1.listenBypass = true, bypass guardado false, sesion limpia; salida ch1 rms "
        << dry << " (" << dry / chain1 << "x): el plugin no procesa\n";

    // 2. Mantener 2,8 s (más que la caducidad de 2 s): sigue en escucha porque se renueva cada 500 ms
    const auto begin = std::chrono::steady_clock::now();
    rig.hold(2800ms);
    const auto held = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin);
    CHECK(rig.slot().listenBypass);
    CHECK(rig.source.pluginListenRenewals() >= 4);
    CHECK(rig.rms(1) > 3.0 * chain1);
    CHECK_FALSE(rig.slot().bypass);
    CHECK_FALSE(rig.source.state().sessionDirty);
    std::cout << "[08] real: mantenido " << held.count()
              << " ms (caducidad 2000 ms): sigue true y sin plugin; renovaciones " << rig.source.pluginListenRenewals()
              << "\n";

    // 3. Soltar: vuelve al plugin y no vuelve a encenderse
    screen->listenRelease();
    REQUIRE(rig.waitFor([&] { return !rig.slot().listenBypass; }));
    CHECK(rig.rms(1) == Catch::Approx(chain1).epsilon(0.1));
    rig.hold(700ms);
    CHECK_FALSE(rig.slot().listenBypass);
    CHECK_FALSE(rig.slot().bypass);
    CHECK_FALSE(rig.source.state().sessionDirty);
    std::cout << "[08] real: soltar -> listenBypass = false, salida ch1 rms " << rig.rms(1) << " (como en reposo)\n";

    // 4. Con SHOW también, y cerrar la pantalla con el botón pulsado devuelve el audio al plugin
    rig.source.setShowMode(true);
    rig.waitFor([&] { return rig.source.state().showMode; });
    REQUIRE(screen->listenPress());
    REQUIRE(rig.waitFor([&] { return rig.slot().listenBypass; }));
    CHECK(rig.rms(1) > 3.0 * chain1);
    std::cout << "[08] real: con SHOW pulsar -> listenBypass = true y el plugin no procesa\n";
    screen->close();
    REQUIRE(rig.waitFor([&] { return !rig.slot().listenBypass; }));
    CHECK(rig.rms(1) == Catch::Approx(chain1).epsilon(0.1));
    CHECK_FALSE(rig.slot().bypass);
    std::cout
        << "[08] real: cerrar la pantalla con el boton pulsado -> listenBypass = false y el plugin vuelve a procesar\n";
}

TEST_CASE_METHOD(JuceFixture, "ws220b real: destroying the screen with the button held releases the listen",
                 "[ws220b][ui][real]")
{
    Rig rig;
    rig.hold(150ms);
    rig.saveClean();
    rig.rack->showPluginScreen(true, rig.slot().id);
    REQUIRE(rig.rack->pluginScreenVisible());
    REQUIRE(rig.rack->pluginScreen()->listenPress());
    REQUIRE(rig.waitFor([&] { return rig.slot().listenBypass; }));
    rig.rack.reset(); // la interfaz «se cae» con el botón pulsado: la suelta del destructor llega al motor
    REQUIRE(rig.waitFor([&] { return !rig.slot().listenBypass; }));
    CHECK_FALSE(rig.slot().bypass);
    CHECK_FALSE(rig.source.state().sessionDirty);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws220b real: an absent plugin accepts the order, nothing changes and the session stays clean",
                 "[ws220b][ui][real][absent]")
{
    // a-CA5 de la parte a, «plugin ausente»: el plugin está en la sesión pero su archivo no está en el catálogo. La
    // pantalla no ofrece el botón (`missing`), así que se prueba la fuente contra el motor real.
    Rig rig(true);
    rig.hold(150ms);
    REQUIRE(rig.slot().listenBypassKnown);
    rig.saveClean();
    const double chain2 = rig.rms(2);
    CHECK(rig.rms(1) == Catch::Approx(chain2).epsilon(0.05)); // sin instancia, el canal deja pasar la señal
    rig.rack->showPluginScreen(true, rig.slot().id);
    REQUIRE(rig.rack->pluginScreenVisible());
    auto* screen = rig.rack->pluginScreen();
    CHECK_FALSE(screen->listenPress()); // la pantalla no la ofrece para un plugin ausente
    screen->listenRelease();
    CHECK_FALSE(rig.slot().listenBypass);

    REQUIRE(rig.source.setPluginListen(rig.slot().id, true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.slot().listenBypass; }));
    CHECK(rig.rms(1) == Catch::Approx(chain2).epsilon(0.05));
    CHECK_FALSE(rig.slot().bypass);
    CHECK_FALSE(rig.source.state().sessionDirty);
    std::cout << "[08] real: plugin ausente -> la orden se acepta (listenBypass = true), el audio no cambia (rms "
              << rig.rms(1) << ") y la sesion sigue limpia\n";
    REQUIRE(rig.source.setPluginListen(rig.slot().id, false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.slot().listenBypass; }));
    CHECK_FALSE(rig.source.state().sessionDirty);
    std::cout << "[08] real: plugin ausente -> soltar -> listenBypass = false\n";
}
