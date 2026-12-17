// WS-253 (b): capturas SIN ventana de la reclasificación de los avisos, en Escritorio (Normal) y Táctil, claro y
// oscuro: la lista con los fallos del motor que antes no se veían (en rojo mientras siguen vigentes), la misma lista
// tras `audio.deviceRestored` (el rojo se apaga, las filas se quedan), un rechazo tardío del motor en la línea de
// motivo, el uso normal sin ningún aviso (mute, fader, cue, SHOW, PÁNICO, guardar) y el bloque «Escucha» con su medidor
// y la etiqueta «Sale por» con un motivo, un fallo y un suceso a la vez. Sobre MockEngine; la vista se pinta en una
// imagen: no se crea ninguna ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna entrada. Uso:
// backlinedsp-ws253b-capture <directorio-de-salida>. No es un test: se lanza a mano.
// Termina con código 1 si alguna comprobación de los propios estados falla.

#include "CaptureLanguage.h" // WS-334 (2b)
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/IoView.h"
#include "backlinedsp/ui/RackBars.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/Theme.h"
#include "backlinedsp/ui/rack/EngineAlertsLogic.h"
#include "backlinedsp/ui/rack/ListenLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/SessionLogic.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

#include <algorithm>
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
    engine->setListenPublished(true);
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
    void notice(const std::string& code, const std::string& level, const std::string& message,
                const std::string& reason = {})
    {
        CommandOutcome o;
        o.type = "notice";
        o.result = CommandResult::NoChange;
        o.errorCode = code;
        o.message = message;
        o.level = level;
        o.reason = reason;
        shell->showOutcome(o);
        refresh();
    }
    MockEngine& engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

struct Failure
{
    const char* code;
    const char* level;
    const char* text;
};

const Failure kFailures[] = {
    {"audio.deviceLost", "warning", "Se perdió el dispositivo de audio: Interfaz USB. El motor lo reintenta."},
    {"audio.deviceFailed", "error", "No se pudo abrir el dispositivo de audio: está en uso por otra aplicación."},
    {"plugin.loadFailed", "error", "EQ voz no se pudo cargar: falta un archivo del plugin. Suena en seco."},
    {"audio.channelRejected", "error", "El canal ch3 no suena: ancho de 3 canales no admitido."},
    {"plugin.notInCatalog", "warning",
     "Reverb sala no está en el catálogo de plugins de esta máquina. Suena en seco. Escanea los plugins "
     "o sustitúyelo."},
    {"session.pluginMissing", "warning", "Falta EQ voz (VST3); se conservan su estado y sus parámetros"},
    {"audio.deviceMissing", "warning", "El dispositivo de la sesión no existe en esta máquina: se usa el del sistema."},
    {"plugin.stateRejected", "warning", "EQ voz rechazó su estado guardado: arranca con sus valores por defecto"},
    {"plugin.nonFinite", "warning", "Reverb sala entrega muestras NaN o infinitas: el motor las silencia"},
};

ListenRequest listenOn(std::vector<int> out)
{
    ListenRequest request;
    request.outputs = std::move(out);
    return request;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws253b-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-334 (2b): BACKLINEDSP_TEST_LANG (sin ella, español)
    FontRegistry::instance().ensureLoaded();
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            const std::string tag = densityTag(density) + "-" + themeTag(theme);
            std::cout << "== " << tag << "\n";
            const int w = 1366, h = 900;

            // 1. La lista con los fallos del motor en rojo (vigentes) y, a continuación, apagada por la vuelta del
            // dispositivo.
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                for (const auto& f : kFailures)
                    win.notice(f.code, f.level, f.text);
                check(win.shell->noticeCenter().state().look == AlertsLook::Red,
                      tag + ": los fallos del motor ponen el indicador en rojo");
                check(win.shell->noticeCenter().size() == std::size(kFailures),
                      tag + ": cada fallo es una fila de la lista");
                check(!win.shell->alertListOpen(), tag + ": la lista no se abre sola");
                savePng(win.snap(), out.getChildFile("01-indicador-rojo-cerrada-" + tag + ".png"));
                win.shell->openAlertList();
                win.refresh();
                savePng(win.snap(), out.getChildFile("01-lista-fallos-del-motor-rojo-" + tag + ".png"));
                win.shell->closeAlertList();
                win.notice("audio.deviceRestored", "info", "El dispositivo de audio volvió");
                // El resto de los fallos siguen vigentes: se apagan también (plugins quitados / otra sesión) para ver
                // el apagado completo sólo con lo del dispositivo.
                check(win.shell->noticeCenter().hasActiveFailure(),
                      tag + ": tras audio.deviceRestored siguen en rojo los fallos de plugin y de canal");
                const auto* lost = win.shell->noticeCenter().find(kKeyDeviceLost);
                check(lost != nullptr && !lost->active,
                      tag + ": «dispositivo perdido» queda en la lista y ya no es rojo");
                win.shell->openAlertList();
                win.refresh();
                savePng(win.snap(), out.getChildFile("02-lista-tras-dispositivo-restaurado-" + tag + ".png"));
                win.shell->closeAlertList();
                (void)engine->newSession(); // abrir otra sesión: se van los fallos de plugin y de canal de la anterior
                win.refresh();
                win.refresh();
                check(win.shell->noticeCenter().size() == 3 &&
                          win.shell->noticeCenter().find(kKeyDeviceMissing) != nullptr,
                      tag + ": al abrir otra sesión se van los fallos de plugin y de canal; los del dispositivo se "
                            "quedan (C2)");
                savePng(win.snap(), out.getChildFile("02-sesion-nueva-sin-rojo-" + tag + ".png"));
            }

            // 2. Un rechazo tardío del motor: línea de motivo, ni lista ni caja.
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                CommandOutcome o;
                o.type = "channel.set";
                o.result = CommandResult::Locked;
                o.message = "El modo SHOW está activo: el patch no se puede cambiar. Sal de SHOW para hacerlo.";
                win.shell->showOutcome(o);
                win.refresh();
                check(!win.shell->rack().modeBar().reasonText().isEmpty(), tag + ": el rechazo sale en la línea");
                check(win.shell->noticeCenter().size() == 0, tag + ": y no entra en la lista");
                check(win.shell->noticeCenter().state().look == AlertsLook::Off, tag + ": el indicador sigue apagado");
                savePng(win.snap(), out.getChildFile("03-rechazo-tardio-en-la-linea-" + tag + ".png"));
            }

            // 3. Uso normal: ningún aviso en ningún paso.
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                auto& rack = win.shell->rack();
                const auto id0 = engine->state().channels[0].id;
                int step = 0;
                const auto nothing = [&](const std::string& what)
                {
                    win.refresh();
                    ++step;
                    check(rack.modeBar().reasonText().isEmpty() && win.shell->noticeCenter().size() == 0 &&
                              win.shell->noticeCenter().state().look == AlertsLook::Off,
                          tag + ": uso normal, " + what + ": ni línea, ni lista, ni indicador");
                    if (step == 1 || step == 4 || step == 7)
                        savePng(win.snap(), out.getChildFile("04-uso-normal-" + std::to_string(step) + "-" + what +
                                                             "-" + tag + ".png"));
                };
                rack.column(0)->onMute(id0, true);
                nothing("mute");
                rack.column(0)->onTrim(id0, -3.0f);
                nothing("fader");
                rack.showMode(Mode::Cues);
                rack.snapshotsView()->recallIndex(1);
                nothing("cue");
                rack.showView(RackView::MainView::Io);
                rack.ioView()->tapInput(0, 7);
                nothing("patch");
                rack.ioView()->tapInput(0, 7);
                rack.showView(RackView::MainView::Rack);
                rack.topBar().onShowMode(true);
                nothing("show");
                rack.topBar().onShowMode(false);
                nothing("show-fuera");
                rack.topBar().onPanic(true);
                nothing("panico");
                rack.topBar().onPanic(false);
                nothing("panico-fuera");
                win.shell->onSaveRequested = [] {};
                win.shell->runMenuCommand(MenuCommand::SaveSession);
                nothing("guardar");
                int dropped = 0;
                for (const auto& c : rack.noticeTrace())
                    dropped += c.shown ? 0 : 1;
                check(dropped >= 5, tag + ": las confirmaciones se produjeron y se descartaron sin mostrarse (" +
                                        std::to_string(dropped) + ")");
            }

            // 4. El bloque «Escucha» con su medidor, con una línea de motivo, un fallo y un suceso a la vez.
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, 1100);
                (void)engine->setListen(listenOn({7, 8}));
                (void)engine->setSolo(engine->state().channels[0].id, true);
                win.shell->rack().showView(RackView::MainView::Io);
                win.refresh();
                win.shell->showNotice({NoticeKind::Error, "Hay cambios sin guardar que no se pueden guardar ahora."});
                win.notice("audio.deviceLost", "warning", "Se perdió el dispositivo de audio. El motor lo reintenta.");
                win.notice("solo.cleared", "warning", "x", "listenChanged");
                auto* io = win.shell->rack().ioView();
                check(io != nullptr && io->listenBlockVisible(), tag + ": el bloque Escucha está");
                if (io != nullptr && io->listenBlockVisible())
                {
                    io->scrollLeftTo(std::max(0, io->listenLevelBar().getY() - 300)); // el bloque a la vista
                    win.refresh();
                    win.shell->setVisible(true); // sin ventana de escritorio: sólo para que `getComponentAt` mire
                    const auto bar =
                        win.shell->getLocalArea(&io->listenLevelBar(), io->listenLevelBar().getLocalBounds());
                    auto* hit = win.shell->getComponentAt(bar.getCentre());
                    check(hit != nullptr && (hit == &io->listenLevelBar() || io->listenLevelBar().isParentOf(hit)),
                          tag + ": ningún aviso tapa el medidor de la escucha");
                    const auto caption = io->captionArea(juce::String::fromUTF8(listen::outputCaption().c_str()));
                    const auto select = io->listenSelect().getBounds();
                    check(caption.getCentreY() == select.getCentreY(),
                          tag + ": «Sale por» centrada en su desplegable (" + std::to_string(caption.getCentreY()) +
                              " / " + std::to_string(select.getCentreY()) + ")");
                }
                // O-b8 (ronda 5): la imagen enseña el BLOQUE de escucha (ronda 5: antes la ventana entera, con el
                // bloque a medias bajo el scroll): arriba la barra y la franja (indicador, línea de motivo) y debajo el
                // bloque «Escucha» con «Sale por», «Punto», «Nivel» y su medidor.
                if (io != nullptr && io->listenBlockVisible())
                {
                    check(win.shell->rack().modeBar().activeMode() == Mode::Channels && io->isVisible(),
                          tag + ": la vista es Canales > Dispositivo (no el Rack)");
                    const auto levelBar =
                        win.shell->getLocalArea(&io->listenLevelBar(), io->listenLevelBar().getLocalBounds());
                    const auto selectBox =
                        win.shell->getLocalArea(&io->listenSelect(), io->listenSelect().getLocalBounds());
                    const int top = std::max(0, selectBox.getY() - 60);
                    const int bottom = std::min(win.shell->getHeight(), levelBar.getBottom() + 60);
                    const int headerH =
                        win.shell
                            ->getLocalArea(&win.shell->rack().modeBar(), win.shell->rack().modeBar().getLocalBounds())
                            .getBottom();
                    const auto header = win.shell->createComponentSnapshot({0, 0, w, headerH}, true, 1.0f);
                    const auto block = win.shell->createComponentSnapshot({0, top, w, bottom - top}, true, 1.0f);
                    juce::Image composed(juce::Image::ARGB, w, headerH + 8 + (bottom - top), true);
                    {
                        juce::Graphics g(composed);
                        g.fillAll(juce::Colour(0xff202428)); // la franja de unión entre la barra y el bloque
                        g.drawImageAt(header, 0, 0);
                        g.drawImageAt(block, 0, headerH + 8);
                    }
                    savePng(composed, out.getChildFile("05-bloque-escucha-con-avisos-" + tag + ".png"));
                }
                else
                    savePng(win.snap(), out.getChildFile("05-bloque-escucha-con-avisos-" + tag + ".png"));
            }
        }

    check(juce::Desktop::getInstance().getNumComponents() == desktopBefore, "no se creó ninguna ventana de escritorio");
    std::cout << (failures == 0 ? "TODO OK\n" : "HAY FALLOS\n");
    return failures == 0 ? 0 : 1;
}
