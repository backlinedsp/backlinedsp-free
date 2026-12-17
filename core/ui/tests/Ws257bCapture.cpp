// WS-257 (b): capturas SIN ventana de los avisos con sujeto, en Escritorio (Normal) y Táctil, claro y oscuro, con una
// ESCENA COHERENTE: el nombre de cada plugin de los avisos sale del `SlotView.label` de la tarjeta del rack (y el del
// canal, de `ChannelView.name`), de modo que lo que dice la lista es lo que se ve en el rack; ningún texto lleva `plN`.
// Escenas: (a) la lista con una fila roja de carga fallida, la ámbar de error interno y la de latencia; (b) dos cargas
// fallidas, una ya resuelta al volver a `Ready`; (c) la fila resuelta tras quitar el plugin, con el indicador sin rojo
// (cerrado y con la lista); (d) `solo.cleared` con cada causa. Sobre MockEngine; la vista se pinta en una imagen: no se
// crea ninguna ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna entrada.
// Uso: backlinedsp-ws257b-capture <directorio-de-salida>. No es un test: se lanza a mano.
// Termina con código 1 si alguna comprobación de los propios estados falla.

#include "CaptureLanguage.h" // WS-328
#include "CaptureSession.h"  // WS-333
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/Theme.h"
#include "backlinedsp/ui/rack/EngineAlertsLogic.h"
#include "backlinedsp/ui/rack/ListenLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>
#include <regex>
#include <string>
#include <vector>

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
    if (!backlinedsp::ui::capture_lang::loadMockEngine(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo,
                                                       EditionLimits::unlimited(), engine, error))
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
    void notice(const std::string& code, const std::string& level, const std::string& message, PluginId plugin = {},
                ChannelId channel = {}, const std::string& reason = {}, const std::string& args = {})
    {
        CommandOutcome o;
        o.type = "notice";
        o.result = CommandResult::NoChange;
        o.errorCode = code;
        o.message = message;
        o.level = level;
        o.plugin = plugin;
        o.channel = channel;
        o.reason = reason;
        o.args = args; // WS-334 (1b): como lo manda el motor; con `en` las filas salen en inglés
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

struct Plug
{
    PluginId id;
    std::string name; ///< `SlotView.label`: lo que dice la tarjeta del rack
};

std::vector<Plug> pluginsOf(const MockEngine& engine)
{
    std::vector<Plug> out;
    for (const auto& channel : engine.state().channels)
        for (const auto& slot : channel.slots)
            out.push_back({slot.id, slot.label});
    return out;
}

// Textos del motor (WS-257 a, `AudioHost.cpp`): sin `plN`, con el nombre del plugin.
std::string loadFailedText(const std::string& name)
{
    return "No se pudo cargar " + name + ": no acepta 2 canales a 48000 Hz. Suena en seco.";
}
std::string exceptionText(const std::string& name)
{
    return name + " dio un error interno al mostrar un valor. El recall se aplicó entero.";
}
std::string latencyText(const std::string& name)
{
    return name + ": la latencia real es de 64 muestras y el catálogo anunciaba 32.";
}

// WS-334 (1b): los `args` que el motor manda con cada aviso (docs/protocol.md §7), con el nombre de la tarjeta del
// rack.
std::string jsonText(const std::string& text)
{
    std::string out = "\"";
    for (const char c : text)
    {
        if (c == '"' || c == '\\')
            out += '\\';
        out += c;
    }
    return out + "\"";
}
std::string loadFailedArgs(const std::string& name)
{
    return "{\"plugin\":" + jsonText(name) +
           ",\"cause\":{\"code\":\"plugin.rejected\",\"args\":{\"count\":2,\"rate\":48000}}}";
}
std::string exceptionArgs(const std::string& name)
{
    return "{\"plugin\":" + jsonText(name) + ",\"form\":\"valueToText.recallWhole\"}";
}
std::string latencyArgs(const std::string& name)
{
    return "{\"plugin\":" + jsonText(name) + ",\"count\":64,\"expected\":32}";
}

bool hasPlN(const std::string& text)
{
    static const std::regex ids(R"((pl|ch|nd)[0-9]+)");
    return std::regex_search(text, ids);
}

void checkNoIds(const Window& win, const std::string& tag)
{
    bool any = false;
    for (const auto* n : win.shell->noticeCenter().listOrder())
        any = any || hasPlN(n->text);
    check(!any, tag + ": ningún texto de la lista lleva plN, chN ni ndN");
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws257b-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-328: BACKLINEDSP_TEST_LANG (sin ella, español)
    FontRegistry::instance().ensureLoaded();
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            const std::string tag = densityTag(density) + "-" + themeTag(theme);
            std::cout << "== " << tag << "\n";
            const int w = 1366, h = 800;

            // (a) La lista con una fila roja de carga fallida, la ámbar de error interno y la de latencia.
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                const auto plugs = pluginsOf(*engine);
                check(plugs.size() >= 2, tag + ": (a) el rack tiene al menos dos plugins");
                const auto& a = plugs.at(0);
                const auto& b = plugs.at(1);
                std::cout << "  escena: " << a.name << " | " << b.name << "\n";
                engine->setSlotInstance(a.id, SlotInstance::LayoutUnsupported);
                win.refresh();
                win.notice("plugin.loadFailed", "error", loadFailedText(a.name), a.id, {}, {}, loadFailedArgs(a.name));
                win.notice("plugin.exception", "warning", exceptionText(b.name), b.id, {}, "setValue",
                           exceptionArgs(b.name));
                win.notice("plugin.latencyDiffers", "warning", latencyText(b.name), b.id, {}, {}, latencyArgs(b.name));
                win.openList();
                check(win.shell->alertListOpen(), tag + ": (a) la lista está abierta");
                check(win.shell->noticeCenter().size() == 3, tag + ": (a) tres filas");
                check(win.shell->noticeCenter().hasActiveFailure(), tag + ": (a) la de carga fallida es roja");
                checkNoIds(win, tag + ": (a)");
                savePng(win.snap(), out.getChildFile("a-lista-carga-fallida-error-y-latencia-" + tag + ".png"));
            }

            // (b) Dos cargas fallidas; sólo una se recupera (resuelta, sin rojo) y la otra sigue vigente.
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                const auto plugs = pluginsOf(*engine);
                const auto& a = plugs.at(0);
                const auto& b = plugs.at(1);
                engine->setSlotInstance(a.id, SlotInstance::LoadFailed);
                engine->setSlotInstance(b.id, SlotInstance::LoadFailed);
                win.refresh();
                win.notice("plugin.loadFailed", "error", loadFailedText(a.name), a.id, {}, {}, loadFailedArgs(a.name));
                win.notice("plugin.loadFailed", "error", loadFailedText(b.name), b.id, {}, {}, loadFailedArgs(b.name));
                engine->setSlotInstance(a.id, SlotInstance::Ready); // sólo uno se recupera
                win.refresh();
                const auto* ra = win.shell->noticeCenter().find(
                    engineAlertKey("plugin.loadFailed", loadFailedText(a.name), toString(a.id)));
                const auto* rb = win.shell->noticeCenter().find(
                    engineAlertKey("plugin.loadFailed", loadFailedText(b.name), toString(b.id)));
                check(ra != nullptr && !ra->active, tag + ": (b) la recuperada queda en la lista, sin rojo");
                check(rb != nullptr && rb->active && rb->affectsSound, tag + ": (b) la otra sigue vigente y en rojo");
                check(win.shell->noticeCenter().state().look == AlertsLook::Red, tag + ": (b) el indicador sigue rojo");
                win.openList();
                checkNoIds(win, tag + ": (b)");
                savePng(win.snap(), out.getChildFile("b-dos-cargas-una-resuelta-" + tag + ".png"));
            }

            // (c) El plugin se quita: la fila queda en la lista, resuelta; el indicador, sin rojo (cerrado y con la
            // lista).
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                const auto plugs = pluginsOf(*engine);
                const auto& a = plugs.at(0);
                engine->setSlotInstance(a.id, SlotInstance::LoadFailed);
                win.refresh();
                win.notice("plugin.loadFailed", "error", loadFailedText(a.name), a.id, {}, {}, loadFailedArgs(a.name));
                check(win.shell->noticeCenter().state().look == AlertsLook::Red, tag + ": (c) antes de quitarlo, rojo");
                check(engine->removePlugin(a.id) == CommandResult::Ok, tag + ": (c) se quita el plugin");
                win.refresh();
                const auto* row = win.shell->noticeCenter().find(
                    engineAlertKey("plugin.loadFailed", loadFailedText(a.name), toString(a.id)));
                check(row != nullptr && !row->active, tag + ": (c) la fila sigue en la lista, resuelta");
                check(!win.shell->noticeCenter().hasActiveFailure(), tag + ": (c) ningún fallo vigente");
                check(win.shell->noticeCenter().state().look != AlertsLook::Red, tag + ": (c) el indicador, sin rojo");
                check(!win.shell->alertListOpen(), tag + ": (c) la lista no se abre sola");
                savePng(win.snap(), out.getChildFile("c1-plugin-quitado-indicador-sin-rojo-" + tag + ".png"));
                win.openList();
                checkNoIds(win, tag + ": (c)");
                savePng(win.snap(), out.getChildFile("c2-plugin-quitado-fila-resuelta-" + tag + ".png"));
            }

            // (d) `solo.cleared` con cada causa.
            for (const auto& [reason, label] :
                 std::vector<std::pair<std::string, std::string>>{{"listenOutputsChanged", "salida-de-escucha"},
                                                                  {"deviceChanged", "dispositivo"},
                                                                  {"", "sin-causa"}})
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                win.notice("solo.cleared", "warning", "texto del motor, no se usa", {}, {}, reason);
                win.openList();
                const auto* n = win.shell->noticeCenter().find("solo.cleared");
                check(n != nullptr && n->text == listen::soloClearedText(reason),
                      tag + ": (d) " + label + ": el texto dice la causa");
                savePng(win.snap(), out.getChildFile("d-solos-quitados-" + label + "-" + tag + ".png"));
            }
        }

    check(juce::Desktop::getInstance().getNumComponents() == desktopBefore, "no se creó ninguna ventana de escritorio");
    std::cout << (failures == 0 ? "TODO OK\n" : "HAY FALLOS\n");
    return failures == 0 ? 0 : 1;
}
