// WS-249 (b): capturas de la barra de menús y de las sesiones SIN ventana real. Monta AppShell fuera del escritorio
// sobre el motor simulado y guarda PNG con createComponentSnapshot. No roba el primer plano, no abre dispositivos de
// audio, no abre diálogos del sistema ni simula entrada. No forma parte de ctest; se lanza a mano.
//
// Los menús desplegados NO son ventanas reales: `juce::PopupMenu` abre una ventana emergente del sistema, que no se
// puede capturar fuera del escritorio. Aquí se dibujan con las MISMAS llamadas de la LookAndFeel que usa la ventana
// emergente real (`drawPopupMenuBackground`, `drawPopupMenuItem`, `drawMenuBarItem`) y los mismos datos (`buildMenus`);
// el aspecto de la ventana emergente real y su comportamiento los valida el dueño con el guion de
// `08-funcionamiento.md`. El título de la ventana tampoco se puede capturar offscreen: la franja de título de las
// capturas es una maqueta dibujada por esta herramienta con el texto que calcula `sessionWindowTitle` (el que AppRoot
// pone a la ventana).
//
// Uso:
//   backlinedsp-ws249b-capture shots <directorio-de-salida>     (capturas de la tarea)
//   backlinedsp-ws249b-capture demo <directorio-de-salida>      (recorrido de uso real: 08-NN.png y su transcripción)
//   backlinedsp-ws249b-capture measure                          (medidas de alto y del hueco del editor, a stdout)

#include "AlertsProbe.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/CloseFlow.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/SessionLogic.h"

#include <cstdio>
#include <iostream>

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
juce::String utf8(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str(), static_cast<int>(text.size()));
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

juce::Image snapshot(juce::Component& c)
{
    return c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
}

std::unique_ptr<MockEngine> loadMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
    return engine;
}

/// Una ventana emergente dibujada con la LookAndFeel (la misma que dibuja la real).
struct PopupPreview
{
    juce::Image image;
    std::vector<juce::Rectangle<int>> rows; ///< fila de cada entrada, para colgar un submenú
};

PopupPreview drawPopup(BacklineDSPLookAndFeel& laf, const std::vector<MenuItem>& items, int highlightRow = -1)
{
    const int stdHeight =
        laf.getPopupMenuFont().getHeight() > 0 ? static_cast<int>(laf.getPopupMenuFont().getHeight() * 1.5f) : 24;
    struct Row
    {
        const MenuItem* item;
        int w, h;
    };
    std::vector<Row> rows;
    int width = 0, height = 2;
    for (const auto& item : items)
    {
        int w = 0, h = 0;
        const auto text = utf8(item.label) + (item.shortcut.empty() ? juce::String() : "   " + utf8(item.shortcut));
        laf.getIdealPopupMenuItemSize(text, item.separator, stdHeight, w, h);
        if (!item.children.empty() && w < 0)
            w = 0;
        if (!item.children.empty())
            w += 24; // la flecha del submenú
        rows.push_back({&item, w, h});
        width = std::max(width, w);
        height += h;
    }
    width = std::max(width, 220) + 8;
    PopupPreview preview;
    preview.image = juce::Image(juce::Image::ARGB, width, height, true);
    juce::Graphics g(preview.image);
    laf.drawPopupMenuBackground(g, width, height);
    int y = 1;
    int index = 0;
    for (const auto& row : rows)
    {
        const juce::Rectangle<int> area(1, y, width - 2, row.h);
        preview.rows.push_back(area);
        const auto& item = *row.item;
        const bool highlighted = index == highlightRow;
        juce::Colour colour = laf.findColour(juce::PopupMenu::textColourId);
        laf.drawPopupMenuItem(g, area, item.separator, item.enabled, highlighted, item.checked, !item.children.empty(),
                              utf8(item.label), utf8(item.shortcut), nullptr, &colour);
        y += row.h;
        ++index;
    }
    return preview;
}

/// La ventana, una maqueta de la franja de título (la nativa no se captura fuera del escritorio) y, si se pide, un
/// menú desplegado (y un submenú) dibujados donde los pondría la barra.
juce::Image compose(AppShell& shell, const juce::String& caption, int openMenu = -1,
                    const juce::String& subMenuLabel = {}, bool captionOnly = false)
{
    auto& laf = static_cast<BacklineDSPLookAndFeel&>(shell.getLookAndFeel());
    const auto window = snapshot(shell);
    constexpr int kCaptionH = 30;
    juce::Image out(juce::Image::ARGB, window.getWidth(), window.getHeight() + kCaptionH, true);
    juce::Graphics g(out);
    g.fillAll(juce::Colour(0xff0f1113));
    g.setColour(juce::Colour(0xffe8e6e1));
    g.setFont(juce::FontOptions(14.0f));
    g.drawText(caption, 12, 0, window.getWidth() - 140, kCaptionH, juce::Justification::centredLeft, true);
    g.setColour(juce::Colour(0xff8d939b));
    g.drawText(juce::String::fromUTF8("\xE2\x80\x94   \xE2\x96\xA2   \xE2\x9C\x95"), window.getWidth() - 130, 0, 120,
               kCaptionH, juce::Justification::centredRight, false);
    g.drawImageAt(window, 0, kCaptionH);
    if (captionOnly || openMenu < 0 || !shell.menuBarVisible())
        return out;

    const auto menus = shell.currentMenus();
    // Posición del título en la barra: mismos anchos que usa la barra (la LookAndFeel los calcula).
    int x = 0;
    const auto names = shell.menuModel().getMenuBarNames();
    for (int i = 0; i < openMenu; ++i)
        x += laf.getMenuBarItemWidth(shell.menuBar(), i, names[i]);
    const int itemW = laf.getMenuBarItemWidth(shell.menuBar(), openMenu, names[openMenu]);
    {
        juce::Graphics::ScopedSaveState state(g);
        g.setOrigin(x, kCaptionH);
        g.reduceClipRegion(0, 0, itemW, shell.menuBarHeight());
        laf.drawMenuBarItem(g, itemW, shell.menuBarHeight(), openMenu, names[openMenu], true, true, true,
                            shell.menuBar());
    }
    int subRow = -1;
    const auto& items = menus[static_cast<std::size_t>(openMenu)].items;
    for (std::size_t i = 0; i < items.size(); ++i)
        if (subMenuLabel.isNotEmpty() && utf8(items[i].label) == subMenuLabel)
            subRow = static_cast<int>(i);
    const auto popup = drawPopup(laf, items, subRow);
    const int popupY = kCaptionH + shell.menuBarHeight();
    g.drawImageAt(popup.image, x, popupY);
    if (subRow >= 0)
    {
        const auto sub = drawPopup(laf, items[static_cast<std::size_t>(subRow)].children);
        g.drawImageAt(sub.image, x + popup.image.getWidth() - 2,
                      popupY + popup.rows[static_cast<std::size_t>(subRow)].getY());
    }
    return out;
}

struct Scene
{
    std::unique_ptr<MockEngine> mock = loadMock();
    std::unique_ptr<AppShell> shell;
    Density density;
    ThemeMode theme;

    Scene(Density d, ThemeMode t, int w = 1280, int h = 760) : density(d), theme(t)
    {
        AppShellOptions options;
        options.animate = false;
        options.autoRefresh = false;
        options.density = d;
        options.theme = t;
        shell = std::make_unique<AppShell>(*mock, options);
        shell->setSize(w, h);
        shell->setTextFocusProbe([] { return false; });
        shell->engineClockText = [](std::int64_t) { return std::string("21:42"); };
        mock->setExistingSessionFiles({"C:/Users/demo/Documents/BacklineDSP/Gira otono.backline",
                                       "C:/Users/demo/Documents/BacklineDSP/Ensayo banda.backline",
                                       "C:/Users/demo/Documents/BacklineDSP/Bar La Ruta - viernes.backline"});
        shell->refresh(0);
    }
    void session(bool dirty, const std::string& path)
    {
        if (!path.empty() && mock->state().sessionPath != path)
            mock->loadSession(path); // el nombre de la sesión es el del archivo
        mock->setSessionInfo(dirty, path, false);
        shell->refresh(100);
    }
    juce::String title() const
    {
        const auto& st = mock->state();
        return utf8(sessionWindowTitle(st.showName, st.sessionDirty, "BacklineDSP Free"));
    }
};

std::string tag(Density d, ThemeMode t, bool show)
{
    std::string out = d == Density::Touch ? "tactil" : (d == Density::Compact ? "compacto" : "normal");
    out += t == ThemeMode::Dark ? "-oscuro" : "-claro";
    if (show)
        out += "-show";
    return out;
}

int captureShots(const juce::File& out)
{
    const std::string saved = "C:/Users/demo/Documents/BacklineDSP/Gira otono.backline";
    const std::vector<std::pair<Density, ThemeMode>> combos{{Density::Normal, ThemeMode::Dark},
                                                            {Density::Normal, ThemeMode::Light},
                                                            {Density::Touch, ThemeMode::Dark},
                                                            {Density::Touch, ThemeMode::Light}};
    for (const auto& [density, theme] : combos)
    {
        for (const bool show : {false, true})
        {
            Scene scene(density, theme);
            scene.mock->setExistingSessionFiles({"C:/Users/demo/Documents/BacklineDSP/Bar La Ruta - viernes.backline",
                                                 "C:/Users/demo/Documents/BacklineDSP/Festival verano.backline",
                                                 "C:/Users/demo/Documents/BacklineDSP/Ensayo banda.backline", saved});
            // Fechas relativas de los recientes (ronda 2 de la QA): «ahora» es el 24 nov 2026 a las 10:00 UTC.
            scene.shell->setDateClock([] { return DateClock{1795514400, 0}; });
            scene.mock->setRecentSessions({{saved, "Gira otono", true, "2026-11-24T08:30:00Z"},
                                           {"C:/Users/demo/Documents/BacklineDSP/Bar La Ruta - viernes.backline",
                                            "Bar La Ruta - viernes", true, "2026-11-23T21:10:00Z"},
                                           {"C:/Users/demo/Documents/BacklineDSP/Festival verano.backline",
                                            "Festival verano", true, "2026-11-21T12:00:00Z"},
                                           {"C:/Users/demo/Documents/BacklineDSP/Ensayo banda.backline", "Ensayo banda",
                                            true, "2026-11-12T18:00:00Z"},
                                           {"C:/Users/demo/Documents/BacklineDSP/Boda Marta.backline", "Boda Marta",
                                            false, "2026-11-02T18:00:00Z"}});
            scene.session(true, saved);
            if (show)
            {
                scene.mock->setShowMode(true);
                scene.shell->refresh(110);
            }
            const auto base = tag(density, theme, show);
            // Barra cerrada (con el título con «●»)
            savePng(compose(*scene.shell, scene.title()), out.getChildFile("01-barra-" + base + ".png"));
            if (density == Density::Touch)
                continue; // en Táctil no hay barra: una sola captura por tema (sin menús que desplegar)
            for (int menu = 0; menu < 4; ++menu)
            {
                const char* names[] = {"archivo", "ver", "audio", "ayuda"};
                savePng(compose(*scene.shell, scene.title(), menu),
                        out.getChildFile("02-menu-" + std::string(names[menu]) + "-" + base + ".png"));
            }
            savePng(compose(*scene.shell, scene.title(), 0, "Abrir reciente"),
                    out.getChildFile("03-menu-recientes-" + base + ".png"));
        }
    }

    // --- panel de cambios sin guardar (Nueva / Abrir) y de volver a la versión guardada
    for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
    {
        for (const auto density : {Density::Normal, Density::Touch})
        {
            Scene scene(density, theme);
            scene.session(true, saved);
            scene.mock->setSessionInfo(true, saved, false);
            const auto ctx = sessionContextOf(scene.mock->state(), true);
            scene.shell->showCloseView(describeUnsavedForSession(ctx, SessionRequestKind::OpenPath));
            savePng(compose(*scene.shell, scene.title()),
                    out.getChildFile("04-panel-cambios-" + tag(density, theme, false) + ".png"));
            if (density == Density::Normal)
            {
                scene.mock->simulateRecovered(saved, 1000);
                scene.shell->refresh(120);
                scene.shell->showCloseView(describeRevertConfirm(sessionContextOf(scene.mock->state(), true)));
                savePng(compose(*scene.shell, scene.title()),
                        out.getChildFile("05-panel-volver-" + tag(density, theme, false) + ".png"));
            }
        }
    }

    // --- aviso de recuperación (con «Volver a la versión guardada») y con SHOW
    for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
    {
        for (const auto density : {Density::Normal, Density::Touch})
        {
            Scene scene(density, theme);
            scene.session(true, saved);
            scene.mock->simulateRecovered(saved, 1000);
            scene.shell->refresh(120);
            savePng(compose(*scene.shell, scene.title()),
                    out.getChildFile("06-aviso-recuperacion-" + tag(density, theme, false) + ".png"));
            if (density == Density::Normal && theme == ThemeMode::Dark)
            {
                scene.mock->setShowMode(true);
                scene.shell->refresh(130);
                savePng(compose(*scene.shell, scene.title()),
                        out.getChildFile("06-aviso-recuperacion-" + tag(density, theme, true) + ".png"));
            }
        }
    }

    // --- fallos persistentes: guardar / abrir, archivo que no se abrió al arrancar, tecla de cue perdida
    {
        Scene scene(Density::Normal, ThemeMode::Dark);
        scene.session(true, saved);
        scene.shell->showSessionProblem(textSaveFailed("Gira otono", "disco lleno"));
        savePng(compose(*scene.shell, scene.title()), out.getChildFile("07-fallo-guardar-normal-oscuro.png"));
        scene.shell->showSessionProblem(textOpenFailed("C:/Users/demo/Documents/BacklineDSP/Boda Marta.backline",
                                                       "archivo da\xC3\xB1"
                                                       "ado"));
        savePng(compose(*scene.shell, scene.title()), out.getChildFile("07-fallo-abrir-normal-oscuro.png"));
        CommandOutcome failed;
        failed.type = "notice";
        failed.errorCode = "session.openFailed";
        failed.level = "warning";
        failed.message = "No se pudo abrir la sesi\xC3\xB3n \xC2\xAB"
                         "Boda Marta.backline\xC2\xBB: archivo da\xC3\xB1"
                         "ado. BacklineDSP ha empezado con una sesi\xC3\xB3n vac\xC3\xAD"
                         "a.";
        scene.shell->showOutcome(failed);
        savePng(compose(*scene.shell, scene.title()),
                out.getChildFile("07-aviso-no-se-pudo-abrir-al-arrancar-normal-oscuro.png"));
        // Escena inyectada (N1 de la QA): la sesión de detrás es la de ejemplo; un arranque real con ese archivo dañado
        // empieza con una sesión vacía. Esta captura sólo demuestra el aspecto y el texto del aviso.
    }
    {
        // Ronda 3 de motor: no se pudo apartar el autoguardado recuperado (`session.recoveryKept`): aviso persistente
        // con texto llano. Escena inyectada igual que la anterior.
        Scene scene(Density::Normal, ThemeMode::Dark);
        scene.session(false, saved);
        CommandOutcome kept;
        kept.type = "notice";
        kept.errorCode = "session.recoveryKept";
        kept.level = "warning";
        kept.message = "No se pudo apartar un autoguardado de la sesion anterior.";
        scene.shell->showOutcome(kept);
        savePng(compose(*scene.shell, scene.title()),
                out.getChildFile("12-aviso-autoguardado-conservado-normal-oscuro.png"));
    }
    {
        // Ronda 3 (ui-dev): con un diálogo del sistema abierto (aquí, el selector de «Añadir carpeta…» de Ajustes,
        // inyectado: no se abre ninguno real) las órdenes de sesión que el flujo ignoraría salen atenuadas con su
        // motivo.
        Scene scene(Density::Normal, ThemeMode::Dark);
        scene.session(true, saved);
        scene.shell->settings().onPickFolder = [](std::function<void(const std::string&)>) {};
        scene.shell->settings().pickFolder();
        savePng(compose(*scene.shell, scene.title(), 0),
                out.getChildFile("13-menu-archivo-dialogo-abierto-normal-oscuro.png"));
        savePng(compose(*scene.shell, scene.title(), 3),
                out.getChildFile("13-menu-ayuda-dialogo-abierto-normal-oscuro.png"));
    }
    {
        Scene scene(Density::Normal, ThemeMode::Dark);
        scene.session(false, saved);
        scene.mock->setSnapshotKeyTrigger(scene.mock->state().snapshots.front().id, "ctrl+n");
        scene.shell->refresh(140);
        savePng(compose(*scene.shell, scene.title()), out.getChildFile("08-aviso-tecla-reservada-normal-oscuro.png"));
    }

    // --- punto «●» y título: limpia y con cambios, y Ajustes › Datos y sesión con «Mostrar en el explorador»
    for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
    {
        Scene scene(Density::Normal, theme);
        scene.session(false, saved);
        savePng(compose(*scene.shell, scene.title()),
                out.getChildFile("09-titulo-limpia-" + tag(Density::Normal, theme, false) + ".png"));
        scene.session(true, saved);
        savePng(compose(*scene.shell, scene.title()),
                out.getChildFile("09-titulo-con-punto-" + tag(Density::Normal, theme, false) + ".png"));
    }
    for (const auto density : {Density::Normal, Density::Touch})
    {
        Scene scene(density, ThemeMode::Dark);
        scene.session(false, saved);
        scene.shell->openSettings(SettingsSection::Data);
        savePng(compose(*scene.shell, scene.title()),
                out.getChildFile("10-ajustes-datos-sesion-" + tag(density, ThemeMode::Dark, false) + ".png"));
    }

    // --- Reiniciar el motor: confirmación
    {
        Scene scene(Density::Normal, ThemeMode::Dark);
        scene.session(false, saved);
        scene.shell->runMenuCommand(MenuCommand::RestartEngine);
        savePng(compose(*scene.shell, scene.title()), out.getChildFile("11-confirmar-reinicio-normal-oscuro.png"));
    }
    return 0;
}

/// Una pantalla de plugin del Rack con y sin la barra de menús: el hueco donde va el editor incrustado.
int measure()
{
    const auto bodyOf = [](RackView& rack, PluginId id, int w, int h, int y0) -> juce::Rectangle<int>
    {
        rack.setBounds(0, y0, w, h);
        rack.showPluginScreen(true, id);
        auto* screen = rack.pluginScreen();
        return screen != nullptr ? screen->bodyBounds() : juce::Rectangle<int>();
    };
    for (const auto density : {Density::Normal, Density::Compact, Density::Touch})
    {
        for (const int height : {640, 760, 900})
        {
            const int width = 1280;
            auto mock = loadMock();
            PluginId id{};
            for (const auto& channel : mock->state().channels)
                if (!channel.slots.empty() && !id.isValid())
                    id = channel.slots.front().id;
            // Antes: la ventana de antes de la tarea, con el Rack ocupando todo el alto.
            RackViewOptions rackOptions;
            rackOptions.density = density;
            rackOptions.animate = false;
            RackView before(*mock, rackOptions);
            const auto bodyBefore = bodyOf(before, id, width, height, 0);
            // Después: la shell actual con la barra de menús (en Táctil no hay barra: debe dar lo mismo).
            AppShellOptions options;
            options.animate = false;
            options.autoRefresh = false;
            options.density = density;
            AppShell shell(*mock, options);
            shell.setSize(width, height);
            shell.refresh(0);
            auto& rack = shell.rack();
            rack.showPluginScreen(true, id);
            const auto bodyAfter =
                rack.pluginScreen() != nullptr ? rack.pluginScreen()->bodyBounds() : juce::Rectangle<int>();
            std::cout << "densidad="
                      << (density == Density::Touch     ? "tactil"
                          : density == Density::Compact ? "compacto"
                                                        : "normal")
                      << " ventana=" << width << "x" << height << " barra=" << shell.menuBarHeight() << "px"
                      << " hueco_antes=" << bodyBefore.getWidth() << "x" << bodyBefore.getHeight()
                      << " hueco_despues=" << bodyAfter.getWidth() << "x" << bodyAfter.getHeight()
                      << " diferencia_alto=" << (bodyBefore.getHeight() - bodyAfter.getHeight()) << "px\n";
        }
    }
    return 0;
}

/// Recorrido de uso real de las sesiones (CA-b3 a CA-b8) sobre el motor simulado: los mismos objetos que usa la
/// aplicación (AppShell, CloseFlow, menús, teclas), con los diálogos del sistema sustituidos por una respuesta escrita
/// aquí (nunca se abre uno real). Cada paso imprime el estado visible y guarda una captura.
int demo(const juce::File& out)
{
    const std::string docs = "C:/Users/demo/Documents";
    const std::string gira = docs + "/BacklineDSP/Gira otono.backline";
    const std::string ensayo = docs + "/BacklineDSP/Ensayo banda.backline";
    const std::string bar = docs + "/BacklineDSP/Bar La Ruta - viernes.backline";

    Scene scene(Density::Normal, ThemeMode::Dark);
    auto& mock = *scene.mock;
    auto& shell = *scene.shell;
    mock.setExistingSessionFiles({gira, ensayo, bar});
    mock.setRecentSessions({{gira, "Gira otono", true}, {bar, "Bar La Ruta - viernes", true}});
    mock.loadSession(gira); // la sesión que se abrió al arrancar: el nombre es el del archivo
    mock.setRecentSessions({{gira, "Gira otono", true}, {bar, "Bar La Ruta - viernes", true}});
    shell.refresh(1);

    std::vector<bool> quits;
    CloseFlow flow(mock, shell, [&](bool save) { quits.push_back(save); }, docs);
    shell.onCloseAction = [&](CloseAction a) { flow.handle(a); };
    shell.onSaveRequested = [&] { flow.save(); };
    shell.onSessionRequest = [&](const SessionRequest& r) { flow.request(r); };
    std::function<void(const std::string&)> answerOpen, answerSave;
    CloseFlow::Dialogs dialogs;
    dialogs.chooseOpen = [&](const std::string& startDir, std::function<void(const std::string&)> chosen)
    {
        std::cout << "      [diálogo del sistema «Abrir» pedido en " << startDir << "; el test responde después]\n";
        answerOpen = std::move(chosen);
    };
    dialogs.chooseSave = [&](const std::string& proposal, std::function<void(const std::string&)> chosen)
    {
        std::cout << "      [diálogo del sistema «Guardar como» pedido con la propuesta " << proposal << "]\n";
        answerSave = std::move(chosen);
    };
    flow.setDialogs(std::move(dialogs));

    int step = 0;
    const auto report = [&](const std::string& what)
    {
        shell.refresh(1000 + step * 10);
        ++step;
        const auto& st = mock.state();
        std::cout << "\n[" << step << "] " << what << "\n"
                  << "      nombre=«" << st.showName << "» cambios_sin_guardar=" << (st.sessionDirty ? "sí" : "no")
                  << " ruta=" << (st.sessionPath.empty() ? "(sin archivo)" : st.sessionPath) << "\n"
                  << "      barra=«" << shell.shownSessionLabel() << "» título_de_la_ventana=«"
                  << sessionWindowTitle(st.showName, st.sessionDirty, "BacklineDSP Free") << "»\n"
                  << "      panel_abierto="
                  << (shell.closePanelVisible() ? ("sí: «" + shell.closeView().title + "»") : "no")
                  << " aviso_flotante=" << (shell.noticeVisible() ? "SÍ" : "no")
                  << " avisos_en_la_lista=" << shell.noticeCenter().size();
        for (const auto* n : shell.noticeCenter().listOrder())
            std::cout << "\n         · " << n->key << ": " << n->text
                      << (n->action.empty() ? "" : "  [" + n->action + "]");
        std::cout << "\n";
        char file[64];
        std::snprintf(file, sizeof(file), "08-%02d.png", step);
        savePng(compose(shell, utf8(sessionWindowTitle(st.showName, st.sessionDirty, "BacklineDSP Free"))),
                out.getChildFile(file));
    };
    const auto key = [&](Key k, bool primary, bool shiftDown = false)
    { return shell.keyPressed(keyPressFromChord(KeyChord{k, primary, shiftDown, false})); };

    report("La aplicación arranca con la última sesión (la primera de «Abrir reciente»), limpia");
    mock.setSessionInfo(true, gira, false);
    report("El técnico cambia algo: aparece el punto «●» junto al nombre y en el título");
    key(letterKey('S'), true);
    flow.handleOutcome(
        [&]
        {
            CommandOutcome o;
            o.type = "session.save";
            return o;
        }());
    report("Ctrl+S: guarda donde estaba. El punto desaparece y NO sale ningún aviso de «guardado»");
    mock.setSessionInfo(true, gira, false);
    key(letterKey('N'), true);
    report("Ctrl+N con cambios sin guardar: pregunta «¿Guardar los cambios de «Gira otono» antes de crear una sesión "
           "nueva?»");
    shell.closeButton(1)->onClick(); // No guardar
    flow.handleOutcome(
        [&]
        {
            CommandOutcome o;
            o.type = "session.new";
            return o;
        }());
    report("«No guardar»: se crea la sesión nueva «Sin título», sin archivo");
    mock.setSessionInfo(true, "", false);
    key(letterKey('S'), true);
    report("Ctrl+S en una sesión sin archivo: se pide nombre y carpeta (diálogo asíncrono, la ventana sigue viva)");
    answerSave(ensayo);
    flow.handleOutcome(
        [&]
        {
            CommandOutcome o;
            o.type = "session.save";
            return o;
        }());
    report("Se elige «Ensayo banda»: la sesión pasa a llamarse así y entra la primera en «Abrir reciente»");
    key(letterKey('O'), true);
    report("Ctrl+O: diálogo «Abrir» (la sesión está limpia: no pregunta nada)");
    answerOpen(gira);
    flow.handleOutcome(
        [&]
        {
            CommandOutcome o;
            o.type = "session.load";
            return o;
        }());
    report("Se elige «Gira otono»: se abre");
    shell.runMenuCommand(MenuCommand::OpenRecent, bar);
    flow.handleOutcome(
        [&]
        {
            CommandOutcome o;
            o.type = "session.load";
            return o;
        }());
    report("Archivo › Abrir reciente › «Bar La Ruta - viernes»");
    shell.runMenuCommand(MenuCommand::OpenRecent, docs + "/BacklineDSP/Boda Marta.backline");
    report("Una reciente que ya no existe: fallo con el motivo, entrada en la lista de avisos (no flotante)");
    mock.setSessionInfo(false, bar, false);
    flow.openExternal(gira);
    flow.handleOutcome(
        [&]
        {
            CommandOutcome o;
            o.type = "session.load";
            return o;
        }());
    report("Doble clic en «Gira otono.backline» con la aplicación abierta: lo recibe la ventana existente y lo abre");
    mock.setShowMode(true);
    key(letterKey('N'), true);
    key(letterKey('O'), true);
    flow.openExternal(ensayo);
    report("Modo SHOW: Ctrl+N y Ctrl+O no hacen nada; el doble clic se rechaza con aviso (los menús salen atenuados)");
    mock.setShowMode(false);
    mock.simulateRecovered(gira, 1000);
    report("Tras un cierre inesperado: aviso de «sesión recuperada» con «Volver a la versión guardada»");
    alertsprobe::AlertsProbe(shell).actionOf("session.recovered")->onClick();
    report("El botón del aviso pide confirmación antes de descartar lo recuperado");
    shell.closeButton(0)->onClick();
    flow.handleOutcome(
        [&]
        {
            CommandOutcome o;
            o.type = "session.revert";
            return o;
        }());
    report("«Volver a la versión guardada»: se descarta lo recuperado y el aviso se va");
    // --- Ronda 2 de la QA: Abrir… con cambios (las tres salidas) y nunca dos diálogos del sistema a la vez
    const auto done = [&](const char* type)
    {
        CommandOutcome o;
        o.type = type;
        flow.handleOutcome(o);
    };
    mock.setSessionInfo(true, gira, false);
    flow.request({SessionRequestKind::Open, {}});
    report("Archivo › Abrir… con cambios sin guardar: primero se elige el archivo (diálogo del sistema abierto)");
    key(letterKey('S'), true);
    key(letterKey('N'), true);
    shell.runMenuCommand(MenuCommand::OpenRecent, bar);
    flow.openExternal(ensayo);
    report(
        "Con «Abrir» abierto: Ctrl+S, Ctrl+N y Abrir reciente no abren un segundo diálogo ni piden nada; el doble clic "
        "queda en espera");
    std::cout << "      diálogo_abierto=" << (flow.dialogOpen() ? "sí" : "no") << " apertura_externa_en_espera=«"
              << flow.deferredExternal() << "»\n";
    answerOpen(bar);
    report(
        "Se elige «Bar La Ruta - viernes»: ahora sí pregunta «¿Guardar los cambios de «Gira otono» antes de abrir otra "
        "sesión?» (Guardar / No guardar / Cancelar); el doble clic sigue en espera");
    shell.closeButton(2)->onClick(); // Cancelar
    report(
        "«Cancelar»: no se abre nada, se conserva «Gira otono ●»; el doble clic en espera se atiende ahora y vuelve a "
        "preguntar");
    shell.closeButton(1)->onClick(); // No guardar
    done("session.load");
    report("«No guardar»: se abre «Ensayo banda» (la apertura externa que esperaba)");
    mock.setSessionInfo(true, "", false);
    shell.runMenuCommand(MenuCommand::OpenRecent, gira);
    shell.closeButton(0)->onClick(); // Guardar -> «Guardar como…»
    report("Abrir reciente con una sesión sin archivo: «Guardar» encadena «Guardar como…»");
    answerSave("");
    report(
        "Se cancela «Guardar como…»: no se guarda ni se abre la otra sesión; vuelve la pregunta con sus tres botones");
    shell.closeButton(2)->onClick(); // Cancelar
    report("«Cancelar»: todo queda como estaba");

    std::cout << "\nFin del recorrido. Cierres de la aplicación pedidos: " << quits.size() << "\n";
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws249b-capture shots <directorio> | measure\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    const std::string mode = argv[1];
    if (mode == "measure")
        return measure();
    if (mode == "demo" && argc >= 3)
        return demo(juce::File(juce::String::fromUTF8(argv[2])));
    if (mode == "shots" && argc >= 3)
        return captureShots(juce::File(juce::String::fromUTF8(argv[2])));
    std::cerr << "uso: backlinedsp-ws249b-capture shots <directorio> | measure\n";
    return 2;
}
