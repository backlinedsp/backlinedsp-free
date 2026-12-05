// WS-264 (c2): capturas SIN ventana de las filas ámbar nuevas (`plugin.exception`, `engine.internalError`) y de la fila
// roja `plugin.loadFailed` que se apaga sola, en Escritorio (Normal) y Táctil, claro y oscuro: (a) el indicador cerrado
// con un aviso ámbar, (b) la lista con la fila nueva junto a una roja y una ámbar existentes, (c) dos plugins que
// fallan y un plugin con dos operaciones, (d) la lista con una `plugin.loadFailed` ya resuelta (sin rojo) junto a otra
// vigente. Sobre MockEngine; la vista se pinta en una imagen: no se crea ninguna ventana de escritorio, no se abre
// ningún dispositivo y no se simula ninguna entrada. Uso: backlinedsp-ws264c-capture <directorio-de-salida>. No es un
// test: se lanza a mano. Termina con código 1 si alguna comprobación de los propios estados
// falla.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/Theme.h"
#include "backlinedsp/ui/rack/EngineAlertsLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>
#include <string>

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
int failures = 0;

void check(bool ok, const std::string& what)
{
    std::cout << (ok ? "  [ok] " : "  [FALLO] ") << what << "\n";
    if (!ok)
        ++failures;
}

void savePng(const juce::Image& image, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    if (auto stream = file.createOutputStream())
    {
        stream->setPosition(0);
        stream->truncate();
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << "\n";
}

std::unique_ptr<MockEngine> makeEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error))
    {
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
        std::exit(1);
    }
    return engine;
}

std::string densityTag(Density d)
{
    return d == Density::Touch ? "tactil" : "normal";
}
std::string themeTag(ThemeMode m)
{
    return m == ThemeMode::Dark ? "oscuro" : "claro";
}

struct Window
{
    Window(MockEngine& e, Density d, ThemeMode m, int width, int height) : engine(e)
    {
        AppShellOptions options;
        options.density = d;
        options.theme = m;
        options.animate = false;
        options.autoRefresh = false;
        shell = std::make_unique<AppShell>(engine, options);
        shell->setSize(width, height);
        shell->setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
        shell->engineClockText = [n = 0](std::int64_t) mutable
        {
            static const char* times[] = {"21:09", "21:08", "21:06", "21:04", "21:01",
                                          "20:58", "20:41", "20:30", "20:12"};
            return std::string(times[(n++) % 9]);
        };
        refresh();
    }
    void refresh()
    {
        now += 100;
        shell->refresh(now);
    }
    juce::Image snap()
    {
        return shell->createComponentSnapshot(shell->getLocalBounds(), true, 1.0f);
    }
    void notice(const std::string& code, const std::string& level, const std::string& message)
    {
        CommandOutcome o;
        o.type = "notice";
        o.result = CommandResult::NoChange;
        o.errorCode = code;
        o.message = message;
        o.level = level;
        shell->showOutcome(o);
        refresh();
    }
    void openList()
    {
        shell->openAlertList();
        refresh();
    }
    MockEngine& engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

// Los textos del motor (c1): literales de `core/src/engine/AudioHost.cpp` y `EngineImpl.cpp`.
const std::string kRecallWhole = "Valhalla Room dio un error interno al mostrar un valor. El recall se aplicó entero.";
const std::string kRawText = "Valhalla Room dio un error interno al mostrar un valor. Se muestra el valor sin formato.";
const std::string kSetValue =
    "Valhalla Room dio un error interno al fijar un parámetro. El parámetro conserva su valor.";
const std::string kOtherPlugin = "Reverb sala dio un error interno al mostrar un valor. El recall se aplicó entero.";
const std::string kGesture =
    "Reverb sala dio un error interno al empezar o terminar un gesto. El gesto no se le comunica.";
const std::string kInternalError = "El motor tuvo un error interno y sigue funcionando.";

std::string loadFailedText(PluginId id, const std::string& name)
{
    const auto pl = toString(id);
    return "No se pudo cargar " + pl + ": " + pl + " (" + name +
           ", vst3) no acepta 2 canales a 48000 Hz. Suena en seco.";
}

std::vector<PluginId> pluginsOf(const MockEngine& engine)
{
    std::vector<PluginId> out;
    for (const auto& channel : engine.state().channels)
        for (const auto& slot : channel.slots)
            out.push_back(slot.id);
    return out;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws264c-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    FontRegistry::instance().ensureLoaded();
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            const std::string tag = densityTag(density) + "-" + themeTag(theme);
            std::cout << "== " << tag << "\n";
            const int w = 1366, h = 800;

            // (a) El indicador cerrado, con un solo aviso ámbar («0 cortes · 1 aviso»).
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                win.notice("plugin.exception", "warning", kRecallWhole);
                check(win.shell->noticeCenter().state().look == AlertsLook::Amber &&
                          win.shell->noticeCenter().state().count == 1,
                      tag + ": (a) el indicador está en ámbar con un aviso");
                check(!win.shell->alertListOpen(), tag + ": (a) la lista no se abre sola");
                savePng(win.snap(), out.getChildFile("a-indicador-ambar-" + tag + ".png"));
            }

            // (b) La lista con la fila nueva junto a una roja y una ámbar que ya existían.
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                win.notice("plugin.loadFailed", "error", loadFailedText(pluginsOf(*engine).at(0), "EQ voz"));
                win.notice("plugin.latencyDiffers", "warning",
                           "La latencia real de Reverb sala difiere de la del catálogo.");
                win.notice("plugin.exception", "warning", kRecallWhole);
                win.openList();
                check(win.shell->alertListOpen(), tag + ": (b) la lista está abierta");
                check(win.shell->noticeCenter().size() == 3, tag + ": (b) tres filas");
                savePng(win.snap(), out.getChildFile("b-lista-con-la-fila-nueva-" + tag + ".png"));
            }

            // (c) Dos plugins que fallan, un plugin con dos operaciones y el aviso del motor.
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                win.notice("plugin.exception", "warning", kRecallWhole);
                win.notice("plugin.exception", "warning", kRawText); // el mismo plugin, otra operación (N5)
                win.notice("plugin.exception", "warning", kOtherPlugin);
                win.notice("plugin.exception", "warning", kGesture);
                win.notice("plugin.exception", "warning", kSetValue);
                win.notice("engine.internalError", "warning", kInternalError);
                win.openList();
                check(win.shell->noticeCenter().size() == 6, tag + ": (c) seis filas");
                check(!win.shell->noticeCenter().hasActiveFailure(), tag + ": (c) ninguna es roja");
                savePng(win.snap(), out.getChildFile("c-dos-plugins-y-dos-operaciones-" + tag + ".png"));
            }

            // (d) Una plugin.loadFailed ya resuelta (sin rojo) junto a otra vigente.
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                const auto ids = pluginsOf(*engine);
                const auto a = ids.at(0);
                const auto b = ids.at(1);
                engine->setSlotInstance(a, SlotInstance::LoadFailed);
                engine->setSlotInstance(b, SlotInstance::LoadFailed);
                win.refresh();
                win.notice("plugin.loadFailed", "error", loadFailedText(a, "Valhalla Room"));
                win.notice("plugin.loadFailed", "error", loadFailedText(b, "Reverb sala"));
                engine->setSlotInstance(a, SlotInstance::Ready); // sólo uno se recupera
                win.refresh();
                const auto* ra = win.shell->noticeCenter().find(
                    engineAlertKey("plugin.loadFailed", loadFailedText(a, "Valhalla Room")));
                const auto* rb = win.shell->noticeCenter().find(
                    engineAlertKey("plugin.loadFailed", loadFailedText(b, "Reverb sala")));
                check(ra != nullptr && !ra->active, tag + ": (d) la recuperada queda en la lista, sin rojo");
                check(rb != nullptr && rb->active && rb->affectsSound, tag + ": (d) la otra sigue vigente y en rojo");
                check(win.shell->noticeCenter().state().look == AlertsLook::Red, tag + ": (d) el indicador sigue rojo");
                win.openList();
                savePng(win.snap(), out.getChildFile("d-loadfailed-resuelta-y-vigente-" + tag + ".png"));
            }
        }

    check(juce::Desktop::getInstance().getNumComponents() == desktopBefore, "no se creó ninguna ventana de escritorio");
    std::cout << (failures == 0 ? "TODO OK\n" : "HAY FALLOS\n");
    return failures == 0 ? 0 : 1;
}
