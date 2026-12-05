// WS-133: el primer editor de un plugin pesado (Pro-Q 4, UADx: 236-290 ms creando el editor en main, WS-115) no roba el
// primer plano. Hallazgo de WS-131: la ventana temporal con la que JUCE incrusta la vista VST3 (ViewComponent::inner,
// de nivel superior, sin título, WS_EX_TOOLWINDOW) tomaba el primer plano en la primera activación del proceso
// (Windows la concede antes del gancho WH_CBT, WS-125) y la reacción del guardián, en main, no podía devolverlo hasta
// que main se liberaba (~380 ms).
//
// - SlowPlugin: plugin de prueba cuyo editor bloquea main al crearse e incrusta su vista como el host VST3 de JUCE en
//   Windows (un Component añadido al escritorio y reparentado después como hija, mostrado con SW_SHOWNA), con el paso
//   que provoca el robo: la vista del plugin se crea y toma el foco con la ventana interior aún de nivel superior.
// - [ws133][window]: el plugin lento como primer editor, con y sin dueño: 0 robos (WS_NO_FOREGROUND_STEAL). La primera
//   activación es una por proceso: cada caso sólo la ejerce si es el primero que abre una ventana en su proceso (ctest
//   ejecuta cada caso en su propio proceso; a mano, un caso por invocación).
// - [ws133][real] (WS_PLUGIN_TESTS=1): TDR Nova y Valhalla Supermassive como primer editor (un caso por plugin).
//   WS-255: sólo plugins gratuitos (core/tests/support/RealPluginAllowList.h). Antes Pro-Q 4 (en trial) y UADx (de
//   pago), elegidos por su editor pesado (236-290 ms en main) y porque Pro-Q 4 da el foco a su vista al crearla (robaba
//   el primer plano a los 214 ms). Lo primero lo cubre TDR Nova (267 ms la primera vez, WS-115); lo segundo no se sabe
//   de ningún gratuito: con un plugin real deja de cubrirse en Windows y lo cubre el SlowPlugin de [ws133][window].
// - [ws133][measure]: coste de editor.open con y sin las correcciones (<= +5 ms).
// - [.][ws133-first] (oculto, a mano): un editor como primer editor del proceso según WS133_PLUGIN (slow, proq4, uadx,
//   nova, supermassive; proq4 y uadx ya no se cargan, WS-255), WS133_OWNED (0/1) y WS133_MODE (none, ws125, noact,
//   helper, both, default = noact, lo de producción); escribe una línea [ws133] con el bloqueo de main, los cambios de
//   primer plano y los contadores del guardián.
//
// Ventanas sólo en la pantalla virtual del host de editores; guarda de primer plano e inactividad antes de cada
// apertura; nunca entrada simulada. Nombres de TEST_CASE en ASCII.

#include "../support/RealPluginAllowList.h" // WS-255
#include "Ws123Support.h"

#include "plugins/EditorWindow.h"
#include "plugins/JucePluginEditorHost.h"
#include "plugins/JucePluginFormats.h"
#include "plugins/JucePluginInstance.h"
#include "protocol/Env.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using namespace backlinedsp::ws123;
using backlinedsp::audio_detail::ScopedJuceRuntime;

namespace backlinedsp::plugins_detail
{
// WS-133: interruptores de diagnóstico del guardián, definidos en JucePluginEditorHost.cpp sin declaración en su
// cabecera (compartida).
void setForegroundKeeperExperimentForTests(bool noActivateWhileCreating, bool returnFromHelperThread);
std::uint32_t foregroundWindowsCreatedWithoutActivationForTests();
} // namespace backlinedsp::plugins_detail

#if defined(_WIN32)
namespace
{
constexpr int kSlowEditorBlockMs = 300;

void requireWindowsAllowed()
{
    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
}

PluginResolver resolverFor(PluginInstance* instance)
{
    return [instance](PluginId id) -> PluginInstance* { return id == PluginId{1} ? instance : nullptr; };
}

/// Editor que bloquea main al crearse e incrusta su vista como el host VST3 de JUCE en Windows (ViewComponent): un
/// Component de nivel superior (sin título, WS_EX_TOOLWINDOW) que, con el editor ya en su ventana, pasa a ser hija suya
/// y se muestra con SW_SHOWNA.
class SlowEditor final : public juce::AudioProcessorEditor
{
public:
    SlowEditor(juce::AudioProcessor& processor, int blockMs) : AudioProcessorEditor(processor)
    {
        setSize(640, 400);
        inner_.setOpaque(true);
        inner_.addToDesktop(0); // como ViewComponent::inner: ventana de nivel superior, oculta
        // Como VST3PluginWindow: se hace visible en su constructor y llama a attachPluginWindow() antes de estar en
        // ninguna ventana, así que el plugin recibe attached() con la ventana interior aún de nivel superior; crea su
        // vista dentro y le da el foco (Pro-Q 4 roba así el primer plano a los 214 ms, WS-133).
        if (auto* inner = innerHandle(); inner != nullptr)
        {
            pluginView_ = CreateWindowExW(0, L"STATIC", nullptr, WS_CHILD | WS_VISIBLE, 0, 0, 640, 400, inner, nullptr,
                                          GetModuleHandleW(nullptr), nullptr);
            if (pluginView_ != nullptr)
                SetFocus(pluginView_);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(blockMs)); // main bloqueado, como un editor pesado
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff203040));
    }

    void resized() override
    {
        reposition();
    }

    void parentHierarchyChanged() override
    {
        attach();
    }

    void visibilityChanged() override
    {
        attach();
    }

private:
    struct Inner final : public juce::Component
    {
        void paint(juce::Graphics& g) override
        {
            g.fillAll(juce::Colour(0xff406080));
        }
    };

    HWND innerHandle() const
    {
        auto* peer = inner_.getPeer();
        return peer != nullptr ? static_cast<HWND>(peer->getNativeHandle()) : nullptr;
    }

    void attach()
    {
        auto* peer = getPeer();
        auto* inner = innerHandle();
        if (attached_ || peer == nullptr || inner == nullptr || !isShowing())
            return;
        auto style = GetWindowLongPtrW(inner, GWL_STYLE);
        style = (style & ~static_cast<LONG_PTR>(WS_POPUP)) | static_cast<LONG_PTR>(WS_CHILD);
        SetWindowLongPtrW(inner, GWL_STYLE, style);
        SetParent(inner, static_cast<HWND>(peer->getNativeHandle()));
        attached_ = true;
        reposition();
        ShowWindow(inner, SW_SHOWNA); // como HWNDComponent
    }

    void reposition()
    {
        auto* peer = getPeer();
        auto* inner = innerHandle();
        if (!attached_ || peer == nullptr || inner == nullptr)
            return;
        const auto area =
            (peer->getAreaCoveredBy(*this).toFloat() * peer->getPlatformScaleFactor()).getSmallestIntegerContainer();
        SetWindowPos(inner, nullptr, area.getX(), area.getY(), area.getWidth(), area.getHeight(),
                     SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER);
    }

    Inner inner_;
    HWND pluginView_ = nullptr; ///< hija de la ventana interior (la destruye ella)
    bool attached_ = false;
};

class SlowPlugin final : public juce::AudioPluginInstance
{
public:
    explicit SlowPlugin(int blockMs)
        : AudioPluginInstance(BusesProperties()
                                  .withInput("In", juce::AudioChannelSet::stereo())
                                  .withOutput("Out", juce::AudioChannelSet::stereo())),
          blockMs_(blockMs)
    {
    }

    const juce::String getName() const override
    {
        return "WS SlowEditor";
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
        return new SlowEditor(*this, blockMs_);
    }
    bool hasEditor() const override
    {
        return true;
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
    void fillInPluginDescription(juce::PluginDescription& description) const override
    {
        description.name = getName();
        description.pluginFormatName = "VST3";
        description.fileOrIdentifier = "ws133-slow";
        description.uniqueId = 133;
        description.numInputChannels = 2;
        description.numOutputChannels = 2;
    }

private:
    int blockMs_;
};

std::unique_ptr<PluginInstance> loadSlowPlugin(int blockMs = kSlowEditorBlockMs)
{
    PluginDescription description;
    description.ref.format = PluginFormatId::Vst3;
    description.ref.uid = "ws133-slow";
    description.ref.name = "WS SlowEditor";
    description.ref.vendor = "BacklineDSP";
    description.ref.version = "1.0.0";
    description.numInputs = 2;
    description.numOutputs = 2;
    return wrapJucePlugin(std::make_unique<SlowPlugin>(blockMs), description, "juce.vst3");
}

std::unique_ptr<PluginInstance> loadTestPlugin()
{
    test::TestPlugin::Options options;
    options.editorWidth = 640;
    options.editorHeight = 400;
    options.editorPaints = true;
    test::TestPluginFormat format(PluginFormatId::Vst3, options);
    std::unique_ptr<PluginInstance> created;
    format.instantiate(test::testPluginDescription(), ProcessSetup{},
                       [&](std::unique_ptr<PluginInstance> instance, std::string) { created = std::move(instance); });
    REQUIRE(created != nullptr);
    return created;
}

/// Un VST3 real del directorio de plugins (nullptr si no está o no se instancia).
std::unique_ptr<PluginInstance> loadVst3(const std::string& fileName)
{
    if (!test::real_plugins::allowed(fileName)) // WS-255: sólo plugins gratuitos
        SKIP(test::real_plugins::rejection(fileName));
    const auto file =
        fs::path(envOr("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3")) / (fileName + ".vst3");
    if (!fs::exists(file))
        return nullptr;
    auto format = createJuceVst3Format();
    const auto descriptions = format->describeFile(file);
    if (descriptions.empty())
        return nullptr;
    std::unique_ptr<PluginInstance> created;
    format->instantiate(descriptions.front(), ProcessSetup{48000.0, 64, 2},
                        [&](std::unique_ptr<PluginInstance> instance, std::string) { created = std::move(instance); });
    return created;
}

std::string vst3FileFor(const std::string& key)
{
    if (key == "proq4")
        return "FabFilter Pro-Q 4"; // WS-255: loadVst3 lo rechaza (en trial)
    if (key == "uadx")
        return "uaudio_enigmatic_amp"; // WS-255: loadVst3 lo rechaza (de pago)
    if (key == "nova")
        return std::string(test::real_plugins::kNova);
    if (key == "supermassive")
        return std::string(test::real_plugins::kSupermassive);
    return {};
}

juce::Rectangle<int> holeRect()
{
    const auto display = virtualDisplays()[0];
    return {display.userX + 80, display.userY + 120, 1334, 860};
}

EditorPlacement hole()
{
    const auto r = holeRect();
    EditorPlacement placement;
    placement.x = r.getX();
    placement.y = r.getY();
    placement.width = r.getWidth();
    placement.height = r.getHeight();
    placement.display = 0;
    placement.fullscreen = false;
    placement.frame = EditorFrame::None;
    return placement;
}

TestAppWindow::Options appOptions()
{
    const auto display = virtualDisplays()[0];
    TestAppWindow::Options options;
    options.title = L"ws133 app";
    options.label = L"BacklineDSP · ventana de prueba (WS-133)";
    options.bounds = physicalOf({display.userX + 40, display.userY + 40, 1420, 1000});
    options.hole = physicalOf(holeRect());
    return options;
}

EditorFocus ownedBy(HWND owner)
{
    EditorFocus focus;
    focus.ownerWindow = handleValue(owner);
    return focus;
}

/// Pone el guardián como en producción al salir: prevenir y devolver (reacción en main) y, de WS-133, ventanas nuevas
/// sin activación al crear.
struct KeeperDefaults
{
    ~KeeperDefaults()
    {
        JucePluginEditorHost::setForegroundKeeper(true, true);
        setForegroundKeeperExperimentForTests(true, false);
    }
};

void applyMode(const std::string& mode)
{
    if (mode == "none")
    {
        JucePluginEditorHost::setForegroundKeeper(false, false);
        return;
    }
    JucePluginEditorHost::setForegroundKeeper(true, true);
    if (mode == "ws125")
        setForegroundKeeperExperimentForTests(false, false);
    else if (mode == "noact")
        setForegroundKeeperExperimentForTests(true, false);
    else if (mode == "helper")
        setForegroundKeeperExperimentForTests(false, true);
    else if (mode == "both")
        setForegroundKeeperExperimentForTests(true, true);
    else // "default": lo de producción tras WS-133 (= noact)
        setForegroundKeeperExperimentForTests(true, false);
}

double msSince(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

std::string hexOf(void* handle)
{
    std::ostringstream text;
    text << "0x" << std::hex << reinterpret_cast<std::uintptr_t>(handle);
    return text.str();
}

/// Abre `plugin` como primer editor (con o sin dueño), mide el bloqueo de main en open() y vigila el primer plano
/// hasta 1,5 s después. Devuelve la línea de informe; deja el editor cerrado.
std::string openFirstEditor(ScopedJuceRuntime& juce, PluginInstance& plugin, bool owned, const std::string& label,
                            int* robos = nullptr, double* openMsOut = nullptr)
{
    TestAppWindow app(appOptions());
    juce.runFor(200);
    JucePluginEditorHost host(resolverFor(&plugin));
    host.setDisplayProvider(virtualDisplays);
    const auto refused = JucePluginEditorHost::foregroundActivationsRefused();
    const auto returned = JucePluginEditorHost::foregroundReturns();
    const auto marked = foregroundWindowsCreatedWithoutActivationForTests();
    requireWindowsAllowed();
    test::ForegroundWatch watch;
    const auto start = std::chrono::steady_clock::now();
    const auto opened = host.open(PluginId{1}, hole(), owned ? ownedBy(app.hwnd()) : EditorFocus{false, 0});
    const double openMs = msSince(start);
    juce.runFor(1500);
    watch.stop();
    auto* editor = static_cast<HWND>(host.nativeWindowHandle(PluginId{1}));
    auto* view = static_cast<HWND>(host.pluginParentHandle(PluginId{1}));
    const bool noActivateLeft = editor != nullptr && (GetWindowLongPtrW(editor, GWL_EXSTYLE) & WS_EX_NOACTIVATE) != 0;
    const auto episodes = watch.stealEpisodes();
    if (robos != nullptr)
        *robos = episodes.kept + (watch.lostAtEnd() ? 1 : 0);
    if (openMsOut != nullptr)
        *openMsOut = openMs;
    std::ostringstream line;
    line << std::fixed << std::setprecision(1) << "[ws133] " << label << " | " << (owned ? "con dueño" : "sin dueño")
         << " | open " << (opened.ok ? "ok" : "FALLÓ") << ", main bloqueado " << openMs << " ms (t+0 a t+" << openMs
         << ") | robos " << episodes.kept << ", devueltos " << episodes.returned << " (el mayor "
         << episodes.longestReturnMs << " ms) | guardián: rechazadas "
         << JucePluginEditorHost::foregroundActivationsRefused() - refused << ", devueltas "
         << JucePluginEditorHost::foregroundReturns() - returned << ", ventanas sin activación al crear "
         << foregroundWindowsCreatedWithoutActivationForTests() - marked << " | editor " << hexOf(editor) << ", vista "
         << hexOf(view) << ", app " << hexOf(app.hwnd()) << ", WS_EX_NOACTIVATE en el editor después "
         << (noActivateLeft ? "SÍ" : "no") << "\n  " << watch.report();
    host.close(PluginId{1});
    juce.runFor(200);
    app.close([&] { juce.runFor(1); });
    juce.runFor(200);
    return line.str();
}
} // namespace

//======================================================================================================================
// CA1: el plugin lento como primer editor del proceso, con y sin dueño
//======================================================================================================================
TEST_CASE("ws133 slow first editor without owner takes no foreground while main is blocked", "[ws133][window]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL();
    ScopedJuceRuntime juce;
    KeeperDefaults defaults;
    applyMode("default");
    auto plugin = loadSlowPlugin();
    REQUIRE(plugin != nullptr);
    int robos = -1;
    double openMs = 0.0;
    const auto line = openFirstEditor(juce, *plugin, false, "WS SlowEditor (300 ms)", &robos, &openMs);
    std::cout << line << std::endl;
    CHECK(robos == 0);
    CHECK(openMs >= kSlowEditorBlockMs); // el bloqueo de main existió
    CHECK(line.find("WS_EX_NOACTIVATE en el editor después no") != std::string::npos);
}

TEST_CASE("ws133 slow first editor with owner takes no foreground while main is blocked", "[ws133][window]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL();
    ScopedJuceRuntime juce;
    KeeperDefaults defaults;
    applyMode("default");
    auto plugin = loadSlowPlugin();
    REQUIRE(plugin != nullptr);
    int robos = -1;
    double openMs = 0.0;
    const auto line = openFirstEditor(juce, *plugin, true, "WS SlowEditor (300 ms)", &robos, &openMs);
    std::cout << line << std::endl;
    CHECK(robos == 0);
    CHECK(openMs >= kSlowEditorBlockMs);
    CHECK(line.find("WS_EX_NOACTIVATE en el editor después no") != std::string::npos);
}

//======================================================================================================================
// CA2: TDR Nova y Supermassive reales como primer editor del proceso (un caso por plugin; WS-255: antes Pro-Q 4 y UADx)
//======================================================================================================================
namespace
{
void realFirstEditor(const std::string& key)
{
    if (getEnv("WS_PLUGIN_TESTS") != "1")
        SKIP("prueba con plugins reales: WS_PLUGIN_TESTS=1");
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL();
    ScopedJuceRuntime juce;
    KeeperDefaults defaults;
    applyMode("default");
    auto plugin = loadVst3(vst3FileFor(key));
    if (plugin == nullptr)
        SKIP(vst3FileFor(key) << " no está instalado");
    int robos = -1;
    const auto line = openFirstEditor(juce, *plugin, false, plugin->description().ref.name, &robos);
    std::cout << line << std::endl;
    CHECK(robos == 0);
}
} // namespace

TEST_CASE("ws133 real: TDR Nova as the first editor takes no foreground", "[ws133][real]")
{
    realFirstEditor("nova");
}

TEST_CASE("ws133 real: Supermassive as the first editor takes no foreground", "[ws133][real]")
{
    realFirstEditor("supermassive");
}

//======================================================================================================================
// CA2: coste de editor.open con y sin las correcciones de WS-133 (<= +5 ms)
//======================================================================================================================
TEST_CASE("ws133 measure: editor open cost with and without the WS-133 corrections", "[ws133][measure][window]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL();
    ScopedJuceRuntime juce;
    KeeperDefaults defaults;
    auto plugin = loadTestPlugin();
    const auto measure = [&](const std::string& mode)
    {
        applyMode(mode);
        std::vector<double> times;
        for (int i = 0; i < 12; ++i)
        {
            JucePluginEditorHost host(resolverFor(plugin.get()));
            host.setDisplayProvider(virtualDisplays);
            requireWindowsAllowed();
            const auto start = std::chrono::steady_clock::now();
            REQUIRE(host.open(PluginId{1}, hole(), EditorFocus{false, 0}).ok);
            times.push_back(msSince(start));
            juce.runFor(30);
            host.close(PluginId{1});
            juce.runFor(20);
        }
        std::sort(times.begin(), times.end());
        return times;
    };
    (void)measure("default"); // calentamiento: el primer editor del proceso
    const auto before = measure("ws125");
    const auto after = measure("default");
    const auto median = [](const std::vector<double>& t) { return (t[t.size() / 2 - 1] + t[t.size() / 2]) / 2.0; };
    std::cout << std::fixed << std::setprecision(3) << "[06] ws133 editor.open (TestPlugin 640x400, 12 aperturas): "
              << "sin WS-133 mediana " << median(before) << " ms (min " << before.front() << ", max " << before.back()
              << "); con WS-133 mediana " << median(after) << " ms (min " << after.front() << ", max " << after.back()
              << ")" << std::endl;
    CHECK(median(after) - median(before) <= 5.0);
}

//======================================================================================================================
// Diagnóstico (oculto): un editor como primer editor del proceso, según el entorno
//======================================================================================================================
TEST_CASE("ws133 first: one editor as the first editor of the process", "[.][ws133-first]")
{
    requireWindowsAllowed();
    ScopedJuceRuntime juce;
    KeeperDefaults defaults;
    const auto key = envOr("WS133_PLUGIN", "slow");
    const bool owned = getEnv("WS133_OWNED") == "1";
    const auto mode = envOr("WS133_MODE", "default");
    applyMode(mode);
    std::unique_ptr<PluginInstance> plugin = key == "slow" ? loadSlowPlugin() : loadVst3(vst3FileFor(key));
    if (plugin == nullptr)
        SKIP("plugin " << key << " no disponible");
    const auto line = openFirstEditor(juce, *plugin, owned, plugin->description().ref.name + ", modo " + mode);
    std::cout << line << std::endl;
}
#endif
