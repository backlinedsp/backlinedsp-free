// WS-252 (c): capturas SIN ventana del bus de escucha en la interfaz de escritorio, en Escritorio (Normal) y Táctil, en
// los temas oscuro y claro: el bloque «Escucha (auriculares)» de Canales › Dispositivo (sin escucha, con escucha, sin
// salidas libres, no disponible, SHOW), la barra superior con los dos avisos («ESCUCHA · …» ámbar y «SOLO EN LA PA · …»
// rojo) con uno y con varios canales, a los anchos MÍNIMOS de la ventana, y el aviso «Se han quitado los solos…». Sobre
// MockEngine; la vista se pinta en una imagen: no se crea ninguna ventana de escritorio, no se abre ningún dispositivo
// y no se simula ninguna entrada. Uso: backlinedsp-ws252c-capture <directorio-de-salida>. No es un test: se lanza a
// mano. Termina con código 1 si alguna comprobación de los propios estados falla.

#include "AlertsProbe.h"
#include "CaptureLanguage.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/IoView.h"
#include "backlinedsp/ui/RackBars.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/Theme.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/ListenLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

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
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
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
    engine->setListenPublished(true);
    // Como en la maqueta 1: Voz, Bajo y Guitarra salen por Sal 1-2 y la Sal 3-4 queda libre para la escucha.
    const auto& channels = engine->state().channels;
    if (channels.size() >= 3)
    {
        (void)engine->setPatchOutput(channels[2].id, 7, true);
        (void)engine->setPatchOutput(channels[2].id, 3, false);
    }
    return engine;
}

ListenRequest outputs(std::vector<int> out)
{
    ListenRequest request;
    request.outputs = std::move(out);
    return request;
}

std::string densityTag(Density d)
{
    return d == Density::Touch ? "tactil" : "normal";
}
std::string themeTag(ThemeMode m)
{
    return m == ThemeMode::Dark ? "oscuro" : "claro";
}

/// Una ventana completa (AppShell) sobre `engine`, en Canales › Dispositivo con el bloque de la escucha a la vista.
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
        refresh();
    }
    void refresh()
    {
        now += 100;
        shell->refresh(now);
        if (auto* io = shell->rack().ioView(); io != nullptr && io->isVisible())
            io->refresh();
    }
    void showDevice()
    {
        shell->rack().runAction("view:io");
        refresh();
        if (auto* io = shell->rack().ioView())
        {
            io->tickMeters();
            // El bloque queda a la vista: la columna se desplaza hasta su encabezado.
            io->scrollLeftTo(std::max(0, io->listenBlockTop() - 12));
        }
        refresh();
    }
    juce::Image snap()
    {
        return shell->createComponentSnapshot(shell->getLocalBounds(), true, 1.0f);
    }
    juce::Image bar()
    {
        auto& top = shell->rack().topBar();
        return shell->createComponentSnapshot(shell->getLocalArea(&top, top.getLocalBounds()), true, 1.0f);
    }
    MockEngine& engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws252c-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    FontRegistry::instance().ensureLoaded();
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-321: BACKLINEDSP_TEST_LANG; sin ella, español
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            const std::string tag = densityTag(density) + "-" + themeTag(theme);
            std::cout << "== " << tag << "\n";
            const int w = 1280, h = 800;

            // 1. Sin escucha designada (todo como hoy): el bloque dice que los solos suenan en la PA.
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                win.showDevice();
                auto* io = win.shell->rack().ioView();
                check(io != nullptr && io->listenBlockVisible(), tag + ": el bloque está a la vista");
                savePng(win.snap(), out.getChildFile("05-bloque-1-sin-escucha-" + tag + ".png"));
            }
            // 2. Con escucha designada (Sal 3-4, PFL, −10 dB) y un solo por la escucha (la barra dice «ESCUCHA · …»).
            {
                auto engine = makeEngine();
                (void)engine->setListen(outputs({3, 4}));
                (void)engine->setSolo(engine->state().channels[0].id, true);
                engine->update(1.0);
                engine->update(1.5);
                Window win(*engine, density, theme, w, h);
                win.showDevice();
                auto* io = win.shell->rack().ioView();
                check(win.shell->rack().topBar().soloIndicator().chip().onListen, tag + ": la barra dice ESCUCHA");
                // WS-326: el texto del catálogo en el idioma activo («Sal 3-4» / «Out 3-4»), no un literal en español.
                check(io->listenSelect().text() == ui::tr("app.plugin.listen.out.range", {{"a", 3}, {"b", 4}}),
                      tag + ": «Sale por» dice Sal 3-4");
                savePng(win.snap(), out.getChildFile("05-bloque-2-con-escucha-" + tag + ".png"));
                // La matriz de salidas marca las filas de la escucha («Escucha») y no admite canales en ellas.
                check(io->patch().outputs().isListenRow(3) && io->patch().outputs().isListenRow(4),
                      tag + ": las filas Sal 3 y Sal 4 del patch están marcadas");
                {
                    // El patch se pinta sobre el fondo de la pantalla: la imagen suelta tiene el fondo transparente.
                    const auto patch = io->patch().createComponentSnapshot(io->patch().getLocalBounds(), true, 1.0f);
                    juce::Image sheet(juce::Image::ARGB, patch.getWidth(), patch.getHeight(), true);
                    {
                        juce::Graphics g(sheet);
                        g.fillAll(Theme(theme).background());
                        g.drawImageAt(patch, 0, 0);
                    }
                    savePng(sheet, out.getChildFile("05-patch-con-escucha-" + tag + ".png"));
                }
            }
            // 3. Sin salidas libres: todas las usa algún canal.
            {
                auto engine = makeEngine();
                const auto channels = engine->state().channels;
                (void)engine->setPatchOutput(channels[0].id, 3, true);
                (void)engine->setPatchOutput(channels[0].id, 4, true);
                (void)engine->setPatchOutput(channels[1].id, 7, true);
                (void)engine->setPatchOutput(channels[1].id, 8, true);
                Window win(*engine, density, theme, w, h);
                win.showDevice();
                auto* io = win.shell->rack().ioView();
                check(!io->listenNoFreeText().isEmpty() &&
                          io->listenNoFreeText() == ui::tr("app.plugin.listen.noFreeOutputs"),
                      tag + ": dice «Sin salidas libres…»");
                savePng(win.snap(), out.getChildFile("05-bloque-3-sin-salidas-libres-" + tag + ".png"));
            }
            // 4. No disponible: la escucha pide salidas que el dispositivo no tiene; el solo suena en la PA (rojo).
            {
                auto engine = makeEngine();
                (void)engine->setListen(outputs({9, 10}));
                (void)engine->setSolo(engine->state().channels[0].id, true);
                Window win(*engine, density, theme, w, h);
                win.showDevice();
                check(!win.shell->rack().topBar().soloIndicator().chip().onListen,
                      tag + ": la barra dice SOLO EN LA PA");
                check(win.shell->rack().ioView()->listenStatusIsWarning(), tag + ": el bloque avisa en ámbar");
                savePng(win.snap(), out.getChildFile("05-bloque-4-no-disponible-" + tag + ".png"));
            }
            // 5. SHOW: «Sale por» bloqueado con su explicación; el nivel y el punto siguen operativos.
            {
                auto engine = makeEngine();
                (void)engine->setListen(outputs({3, 4}));
                (void)engine->setShowMode(true);
                Window win(*engine, density, theme, w, h);
                win.showDevice();
                check(!win.shell->rack().ioView()->listenLockedText().isEmpty(), tag + ": SHOW explica el bloqueo");
                savePng(win.snap(), out.getChildFile("05-bloque-5-show-" + tag + ".png"));
            }
            // 6. Los dos avisos de la barra, con uno y con varios canales, al ancho MÍNIMO de la ventana.
            {
                const auto minimum = minimumWindowSize(density);
                struct Case
                {
                    const char* name;
                    bool onListen;
                    int solos;
                };
                for (const Case c : {Case{"escucha-1", true, 1}, Case{"escucha-varios", true, 3},
                                     Case{"pa-1", false, 1}, Case{"pa-varios", false, 3}})
                {
                    auto engine = makeEngine();
                    if (c.onListen)
                        (void)engine->setListen(outputs({3, 4}));
                    for (int i = 0; i < c.solos; ++i)
                        (void)engine->setSolo(engine->state().channels[static_cast<std::size_t>(i)].id, true);
                    Window win(*engine, density, theme, minimum.width, minimum.height);
                    auto& top = win.shell->rack().topBar();
                    const auto& chip = top.soloIndicator();
                    check(chip.isVisible() && chip.contentFits(),
                          tag + " " + c.name + ": el aviso se ve entero a " + std::to_string(minimum.width) + " px");
                    check(chip.chip().onListen == c.onListen, tag + " " + c.name + ": " + chip.chip().text);
                    savePng(win.bar(), out.getChildFile(std::string("05-barra-") + c.name + "-minimo-" + tag + ".png"));
                }
                // La barra a un ancho cómodo, con la ventana entera (para ver el aviso en su sitio).
                auto engine = makeEngine();
                (void)engine->setListen(outputs({3, 4}));
                (void)engine->setSolo(engine->state().channels[0].id, true);
                Window win(*engine, density, theme, 1366, 768);
                savePng(win.snap(), out.getChildFile("05-rack-con-escucha-" + tag + ".png"));
            }
            // 7. Aviso «Se han quitado los solos…» con su acceso a Canales › Dispositivo.
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, 1280, 800);
                CommandOutcome o;
                o.type = "notice";
                o.result = CommandResult::NoChange;
                o.errorCode = "solo.cleared";
                o.message = "texto del motor";
                o.level = "warning";
                win.shell->showOutcome(o);
                win.refresh();
                check(alertsprobe::AlertsProbe(*win.shell).count() == 1,
                      tag + ": el aviso de solos quitados está a la vista");
                savePng(win.snap(), out.getChildFile("05-aviso-solos-quitados-" + tag + ".png"));
            }
        }

    check(juce::Desktop::getInstance().getNumComponents() == desktopBefore, "no se creó ninguna ventana de escritorio");
    std::cout << (failures == 0 ? "TODO OK\n" : "HAY FALLOS\n");
    return failures == 0 ? 0 : 1;
}
