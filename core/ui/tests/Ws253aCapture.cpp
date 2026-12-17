// WS-253 (a), ronda 4 (N7 = Q): capturas SIN ventana de los avisos menos intrusivos, en Escritorio (Normal) y Táctil,
// claro y oscuro: el indicador único «N cortes · M avisos» de la barra superior (sin avisos con 0 cortes y con cortes,
// ámbar y rojo), el panel de avisos y cortes con sus dos partes (Avisos vacío, con avisos y con un fallo vigente;
// Historial de cortes), la línea de motivo (a tamaño real) y el realce del control tocado, más las ventanas MÍNIMAS en
// los casos apretados (cómo se acorta el rótulo), la tabla de medidas `01-medidas.md` (ancho disponible / necesario /
// nivel usado) y una sesión de uso normal sin ninguna caja. Sobre MockEngine; la vista se pinta en una imagen: no se
// crea ninguna ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna entrada. Uso:
// backlinedsp-ws253a-capture <directorio-de-salida> [--ws258]. No es un test: se lanza a mano. Termina con código 1 si
// alguna comprobación de los propios estados falla.

#include "CaptureLanguage.h"
#include "CaptureSession.h" // WS-333
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/RackBars.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/Theme.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

#include <atomic>
#include <chrono>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>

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
    if (!backlinedsp::ui::capture_lang::loadMockEngine(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo,
                                                       EditionLimits::unlimited(), engine, error))
    {
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
        std::exit(1);
    }
    engine->setListenPublished(true);
    return engine;
}

std::string densityTag(Density d)
{
    return d == Density::Touch ? "tactil" : (d == Density::Compact ? "compacto" : "normal");
}
std::string themeTag(ThemeMode m)
{
    return m == ThemeMode::Dark ? "oscuro" : "claro";
}
std::string scaleTag(TextScale t)
{
    return t == TextScale::XLarge ? "letra-xl" : (t == TextScale::Large ? "letra-grande" : "letra-normal");
}
const char* levelName(TopBarLevel l)
{
    switch (l)
    {
    case TopBarLevel::Full:
        return "completo";
    case TopBarLevel::NoShowName:
        return "sin nombre del show";
    case TopBarLevel::NoStatus:
        return "sin estado";
    case TopBarLevel::NoNext:
        return "sin «sig.»";
    case TopBarLevel::NumberOnly:
        return "cue sólo número";
    case TopBarLevel::TightGaps:
        return "huecos apretados";
    case TopBarLevel::TighterGaps:
        return "huecos a la mitad";
    }
    return "?";
}
const char* indicatorName(IndicatorLevel l)
{
    return l == IndicatorLevel::Full ? "«7 cortes · 3 avisos»"
                                     : (l == IndicatorLevel::Short ? "«7 · 3»" : "icono + insignia");
}

/// Los pasos del reinicio, falsos (nunca se toca un motor real): el lanzamiento falla.
struct FakeRestart
{
    RestartSteps steps()
    {
        RestartSteps s;
        s.requestShutdown = [] { return ShutdownReply::Stopped; };
        s.lockHeld = [] { return false; };
        s.launch = [](std::string& error)
        {
            error = "no hay ejecutable";
            return false;
        };
        return s;
    }
};

struct Window
{
    Window(MockEngine& e, Density d, ThemeMode m, int width, int height, TextScale scale = TextScale::Normal)
        : engine(e)
    {
        AppShellOptions options;
        options.density = d;
        options.theme = m;
        options.textScale = scale;
        options.animate = false;
        options.autoRefresh = false;
        shell = std::make_unique<AppShell>(engine, options);
        shell->setSize(width, height);
        shell->setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
        // Horas distintas para la lista (de la más reciente a la más antigua).
        shell->engineClockText = [n = 0](std::int64_t) mutable
        {
            static const char* times[] = {"21:04", "21:01", "20:58", "20:41", "20:30", "20:12"};
            return std::string(times[(n++) % 6]);
        };
        SettingsInfo info;
        info.appVersion = "0.10.0-beta.27";
        info.engineVersion = "0.10.0-beta.27";
        shell->setSettingsInfo(info);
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
    juce::Image crop(juce::Component& c)
    {
        return shell->createComponentSnapshot(shell->getLocalArea(&c, c.getLocalBounds()), true, 1.0f);
    }
    MockEngine& engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

CommandOutcome notice(const std::string& code, const std::string& message, const std::string& level = "warning")
{
    CommandOutcome o;
    o.type = "notice";
    o.result = CommandResult::NoChange;
    o.errorCode = code;
    o.message = message;
    o.level = level;
    return o;
}

/// Tres avisos que el usuario no provocó.
void someAlerts(Window& win)
{
    win.shell->showOutcome(notice("solo.cleared", "texto del motor"));
    win.shell->showOutcome(
        notice("plugin.latencyDiffers",
               backlinedsp::ui::capture_lang::sample("«Reverb sala» añade 2,4 ms de latencia: el canal 4 va retrasado.",
                                                     "\"Room reverb\" adds 2.4 ms of latency: channel 4 is delayed.")));
    win.shell->showSessionProblem(backlinedsp::ui::capture_lang::sample(
        "No se pudo guardar «Gira otoño»: el disco está lleno.", "Couldn't save \"Autumn tour\": the disk is full."));
    win.refresh();
}

/// Un fallo que afecta al sonido: el reinicio del motor no lo volvió a arrancar (flujo real de la ventana, pasos
/// falsos).
void provokeFailure(Window& win, FakeRestart& fake)
{
    SettingsInfo info;
    info.appVersion = "0.10.0-beta.27";
    info.engineVersion = "0.10.0-beta.26";
    win.shell->setSettingsInfo(info);
    win.shell->makeRestartSteps = [&fake] { return fake.steps(); };
    win.refresh();
    win.shell->runAlertAction("engine.version"); // «Reiniciar el motor» (pide confirmación)
    win.refresh();
    win.shell->runAlertAction("engine.version"); // «Confirmar reinicio»
    for (int i = 0; i < 200 && !(win.shell->noticeCenter().find("engine.version") != nullptr &&
                                 win.shell->noticeCenter().find("engine.version")->affectsSound);
         ++i)
    {
        win.refresh();
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
}

/// Menor ancho interior con el que la barra superior coloca todo (`fits`), con o sin los niveles de rótulo acortado.
/// `original` = sólo los recortes de la barra de ANTES de WS-253 (nombre del show, estado, «sig.», nombre del cue): sin
/// huecos apretados.
int neededWidth(TopBarMeasure q, bool shorten, bool original = false)
{
    if (!shorten)
    {
        q.counterShortW = 0;
        q.counterBadgeW = 0;
    }
    int lo = 200, hi = 4000;
    while (lo < hi)
    {
        const int mid = (lo + hi) / 2;
        q.width = mid;
        const auto p = planTopBar(q);
        if (p.fits && (!original || p.level <= TopBarLevel::NumberOnly))
            hi = mid;
        else
            lo = mid + 1;
    }
    return lo;
}

/// La misma barra SIN el indicador (como era antes de WS-253; se mide con `original = true`): referencia para saber si
/// un caso que no cabe lo causa el indicador o ya no cabía.
TopBarMeasure withoutIndicator(TopBarMeasure m)
{
    m.statusW = m.statusW > m.counterW ? m.statusW - m.counterW - 2 * m.gap : m.statusW;
    m.counterW = 0;
    m.counterShortW = 0;
    m.counterBadgeW = 0;
    return m;
}

/// Un caso de la tabla de medidas: ventana MÍNIMA de la densidad con los solos, SHOW, cortes y avisos pedidos.
struct Case
{
    Density density;
    TextScale scale;
    int solos;
    bool show;
    int xruns;
    int alerts; // 0 sin avisos, 1 ámbar, 2 rojo
};

std::string caseName(const Case& c)
{
    std::ostringstream o;
    o << c.solos << " solo" << (c.solos == 1 ? "" : "s") << (c.show ? ", SHOW" : ", sin SHOW") << ", " << c.xruns
      << " cortes, " << (c.alerts == 0 ? "sin avisos" : (c.alerts == 1 ? "avisos ámbar" : "avisos en rojo"));
    return o.str();
}

std::unique_ptr<Window> openCase(MockEngine& engine, const Case& c, ThemeMode theme)
{
    for (int i = 0; i < c.solos; ++i)
        (void)engine.setSolo(engine.state().channels[static_cast<std::size_t>(i)].id, true);
    if (c.xruns > 0)
        engine.injectXruns(static_cast<std::uint64_t>(c.xruns));
    (void)engine.setShowMode(c.show);
    const auto minimum = minimumWindowSizeFor(c.density, c.scale);
    auto win = std::make_unique<Window>(engine, c.density, theme, minimum.width, minimum.height, c.scale);
    if (c.alerts >= 1)
        someAlerts(*win);
    if (c.alerts >= 2)
        win->shell->postAlert(
            "device.lost",
            backlinedsp::ui::capture_lang::sample("Se perdió la interfaz de audio: los canales no suenan.",
                                                  "The audio interface was lost: the channels aren't playing."),
            {}, true);
    win->refresh();
    return win;
}

/// WS-258: las escenas de los cinco flecos visibles (indicador con el audio cerrado, lista con fallo vigente, barra
/// mínima con cue de 1000 y 8888, insignia con 0 cortes). Se lanza con `--ws258` (sólo esto) para las capturas
/// antes/después.
void ws258Scenes(const juce::File& out)
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            const std::string tag = densityTag(density) + "-" + themeTag(theme);
            std::cout << "== ws258 " << tag << "\n";
            const int ctl = layoutFor(density, TextScale::Normal).ctl;

            // 1. El indicador (sin avisos) con el audio cerrado y con 0 cortes, en los tres niveles, ampliado 3x.
            const auto counterShot = [&](bool cutsVisible, std::uint64_t cuts, const std::string& name)
            {
                const std::pair<const char*, IndicatorLevel> levels[] = {{"completo", IndicatorLevel::Full},
                                                                         {"corto", IndicatorLevel::Short},
                                                                         {"insignia", IndicatorLevel::Badge}};
                for (const auto& [levelName, level] : levels)
                {
                    CutsCounter counter;
                    counter.setStyle(theme, density, TextScale::Normal);
                    counter.setCutsVisible(cutsVisible);
                    CutsSummary summary;
                    summary.total = cuts;
                    counter.setSummary(summary, 0);
                    counter.setAlerts(AlertsState{});
                    counter.setLevel(level);
                    counter.setBounds(0, 0, counter.widthFor(level), ctl);
                    juce::Image img(juce::Image::ARGB, counter.getWidth() + 16, ctl + 16, true);
                    {
                        juce::Graphics g(img);
                        g.fillAll(Theme(theme).background());
                        g.setOrigin(8, 8);
                        counter.paintEntireComponent(g, false);
                    }
                    savePng(
                        img.rescaled(img.getWidth() * 3, img.getHeight() * 3, juce::Graphics::highResamplingQuality),
                        out.getChildFile("07-ws258-" + name + "-" + levelName + "-" + tag + ".png"));
                }
            };
            counterShot(false, 0, "indicador-audio-cerrado");
            counterShot(true, 0, "insignia-0-cortes");

            // 2. La lista con un fallo vigente (Normal y letra grande).
            for (const auto scale : {TextScale::Normal, TextScale::Large})
            {
                if (scale == TextScale::Large && density != Density::Touch)
                    continue;
                auto engine = makeEngine();
                engine->injectXruns(7);
                Window win(*engine, density, theme, 1366, 800, scale);
                FakeRestart fake;
                someAlerts(win);
                provokeFailure(win, fake);
                win.shell->openAlertList();
                win.refresh();
                check(win.shell->noticeCenter().hasActiveFailure(), tag + ": hay un fallo vigente en la lista");
                savePng(win.snap(),
                        out.getChildFile(std::string("07-ws258-lista-fallo-vigente-") +
                                         (scale == TextScale::Large ? "letra-grande-" : "") + tag + ".png"));
            }

            // 3. La barra mínima con SHOW, un solo y el cue de 1, 1000 y 8888 (letra grande y muy grande).
            for (const auto scale : {TextScale::Large, TextScale::XLarge})
                for (const int cues : {1, 1000, 8888})
                {
                    auto engine = makeEngine();
                    (void)engine->setSolo(engine->state().channels[0].id, true);
                    engine->injectXruns(7);
                    (void)engine->setShowMode(true);
                    auto st = engine->state();
                    const auto first = st.snapshots.at(0);
                    st.snapshots.assign(static_cast<std::size_t>(cues), first);
                    st.activeSnapshotIndex = cues - 1;
                    const auto minimum = minimumWindowSizeFor(density, scale);
                    const auto m = layoutFor(density, scale);
                    RackTopBar bar;
                    bar.setStyle(theme, density, scale);
                    bar.setSize(minimum.width, m.ctl + 2 * m.barPad);
                    bar.setAlerts(AlertsState{AlertsLook::Amber, 1});
                    bar.setState(st);
                    juce::Image img(juce::Image::ARGB, bar.getWidth(), bar.getHeight(), true);
                    {
                        juce::Graphics g(img);
                        g.fillAll(Theme(theme).background());
                        bar.paintEntireComponent(g, false);
                    }
                    const auto parts = bar.visibleParts();
                    bool overlap = false;
                    for (std::size_t a = 0; a < parts.size(); ++a)
                        for (std::size_t b = a + 1; b < parts.size(); ++b)
                            overlap = overlap || parts[a].intersects(parts[b]);
                    check(bar.plan().fits && !overlap, tag + ": barra mínima " + scaleTag(scale) + ", cue " +
                                                           std::to_string(cues) + " (" + std::to_string(minimum.width) +
                                                           " px): cabe y no se pisa nada");
                    savePng(img, out.getChildFile("07-ws258-minima-cue-" + std::to_string(cues) + "-" +
                                                  scaleTag(scale) + "-" + tag + ".png"));
                }
        }
}

/// WS-258 (H5): ¿cabe la barra mínima con 1 solo + SHOW + avisos y un cue de `cues` cifras a este ancho? Mismas
/// comprobaciones que `ws258 d5 cue` (plan, partes dentro y sin solape, indicadores y número del cue en su casilla).
bool ws258BarFits(MockEngine& engine, Density density, TextScale scale, int cues, int width)
{
    auto st = engine.state();
    const auto first = st.snapshots.at(0);
    st.snapshots.assign(static_cast<std::size_t>(cues), first);
    st.activeSnapshotIndex = cues - 1;
    const auto m = layoutFor(density, scale);
    RackTopBar bar;
    bar.setStyle(ThemeMode::Dark, density, scale);
    bar.setSize(width, m.ctl + 2 * m.barPad);
    bar.setAlerts(AlertsState{AlertsLook::Amber, 3});
    bar.setState(st);
    bool ok = bar.plan().fits && bar.indicator().contentFits();
    if (bar.soloIndicator().isVisible())
        ok = ok && bar.soloIndicator().contentFits();
    const auto parts = bar.visibleParts();
    for (std::size_t a = 0; a < parts.size(); ++a)
    {
        ok = ok && bar.getLocalBounds().contains(parts[a]);
        for (std::size_t b = a + 1; b < parts.size(); ++b)
            ok = ok && !parts[a].intersects(parts[b]);
    }
    if (static_cast<int>(bar.plan().level) >= static_cast<int>(TopBarLevel::NumberOnly))
    {
        const auto number = bar.snapshotBlock().content().number;
        const int numberW = juce::GlyphArrangement::getStringWidthInt(
            FontRegistry::instance().consoleFont(ConsoleRole::CueTitle, density, scale), number);
        ok = ok && numberW <= bar.snapshotBlock().getWidth() - (6 + 8);
    }
    return ok;
}

/// WS-258 (H5): tabla de anchos mínimos MEDIDOS (Markdown por la salida estándar): la medida de la barra
/// (`requiredWindowWidth`), el mínimo que se aplica (`minimumWindowSizeFor`, con el suelo de D6) y el menor ancho de
/// ventana con el que cabe un cue de 3 y de 4 cifras (búsqueda binaria sobre `ws258BarFits`).
void ws258Measures()
{
    std::cout << "| Densidad | Letra | Medida de la barra (px) | Minimo aplicado (px) | Cabe desde, cue 888 (px) | "
                 "Margen 888 (px) "
                 "| Cabe desde, cue 8888 (px) | Margen 8888 (px) |\n";
    std::cout << "|---|---|---:|---:|---:|---:|---:|---:|\n";
    for (const auto density : {Density::Compact, Density::Normal, Density::Touch})
        for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
        {
            const int required = RackTopBar::requiredWindowWidth(density, scale);
            const int applied = minimumWindowSizeFor(density, scale).width;
            auto engine = makeEngine();
            (void)engine->setSolo(engine->state().channels[0].id, true);
            engine->injectXruns(7);
            (void)engine->setShowMode(true);
            const auto minimumFit = [&](int cues)
            {
                int lo = 500, hi = 3000;
                while (lo < hi)
                {
                    const int mid = (lo + hi) / 2;
                    if (ws258BarFits(*engine, density, scale, cues, mid))
                        hi = mid;
                    else
                        lo = mid + 1;
                }
                return lo;
            };
            const int fit3 = minimumFit(888), fit4 = minimumFit(8888);
            std::cout << "| " << densityTag(density) << " | " << scaleTag(scale) << " | " << required << " | "
                      << applied << " | " << fit3 << " | " << (applied - fit3) << " | " << fit4 << " | "
                      << (applied - fit4) << " |\n";
        }
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws253a-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-326: BACKLINEDSP_TEST_LANG; sin ella, español
    FontRegistry::instance().ensureLoaded();
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    if (argc > 2 &&
        std::string(argv[2]) == "--ws258-medidas") // WS-258 (H5): tabla de anchos medidos por la salida estándar
    {
        ws258Measures();
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "--ws258") // WS-258: sólo sus escenas (capturas antes/después)
    {
        ws258Scenes(out);
        check(juce::Desktop::getInstance().getNumComponents() == desktopBefore,
              "no se creó ninguna ventana de escritorio");
        std::cout << (failures == 0 ? "TODO OK\n" : "HAY FALLOS\n");
        return failures == 0 ? 0 : 1;
    }

    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            const std::string tag = densityTag(density) + "-" + themeTag(theme);
            std::cout << "== " << tag << "\n";
            const int w = 1366, h = 800;

            // 1. El indicador único en sus estados (barra superior a un ancho cómodo).
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                auto& top = win.shell->rack().topBar();
                auto& ind = top.indicator();
                check(ind.alerts().look == AlertsLook::Off && ind.label().alerts.empty() && !ind.label().cuts.empty(),
                      tag + ": sin avisos y con 0 cortes se ve el contador de cortes de siempre («" + ind.label().cuts +
                          "»)");
                check(ind.getHeight() >= layoutFor(density, TextScale::Normal).ctl && ind.getParentComponent() == &top,
                      tag + ": el indicador está en la barra superior, del alto de un control");
                savePng(win.crop(top), out.getChildFile("01-indicador-1-sin-avisos-0-cortes-" + tag + ".png"));
                engine->injectXruns(7);
                win.refresh();
                check(ind.label().cuts == i18n::tr("app.topbar.cuts.counter", {{"count", 7}}) &&
                          ind.label().alerts.empty(),
                      tag + ": 7 cortes, sin avisos");
                savePng(win.crop(top), out.getChildFile("01-indicador-2-sin-avisos-7-cortes-" + tag + ".png"));
                win.shell->showOutcome(notice("solo.cleared", "texto del motor"));
                win.refresh();
                check(ind.alerts().look == AlertsLook::Amber &&
                          ind.label().alerts == i18n::tr("app.topbar.alerts.label", {{"count", 1}, {"number", "1"}}),
                      tag + ": un aviso sin ver: «7 cortes · 1 aviso»");
                someAlerts(win);
                const std::string alerts3 = i18n::tr(
                    "app.topbar.alerts.label", {{"count", 3}, {"number", "3"}}); // WS-326: «3 avisos» / «3 alerts»
                check(ind.label().alerts == alerts3 && ind.alerts().look == AlertsLook::Amber && !ind.filled(),
                      tag + ": «7 cortes · 3 avisos» (avisos en ámbar, sin relleno)");
                savePng(win.crop(top), out.getChildFile("01-indicador-3-ambar-" + tag + ".png"));
                win.shell->postAlert(
                    "device.lost",
                    backlinedsp::ui::capture_lang::sample("Se perdió la interfaz de audio: los canales no suenan.",
                                                          "The audio interface was lost: the channels aren't playing."),
                    {}, true);
                win.refresh();
                check(ind.alerts().look == AlertsLook::Red && ind.filled(),
                      tag + ": un fallo que afecta al sonido: relleno rojo");
                savePng(win.crop(top), out.getChildFile("01-indicador-4-rojo-" + tag + ".png"));
                savePng(win.snap(), out.getChildFile("01-ventana-con-indicador-rojo-" + tag + ".png"));
            }
            // 1b. Sin medida de audio y sin cortes (audio cerrado): el indicador sigue ahí con «Avisos».
            {
                auto engine = makeEngine();
                engine->injectEngineState(EngineState::Closed);
                Window win(*engine, density, theme, w, h);
                auto& top = win.shell->rack().topBar();
                check(top.indicator().isVisible() && !top.cutsVisible() &&
                          top.indicator().label().alerts == i18n::tr("app.topbar.alerts.idle"),
                      tag + ": audio cerrado y sin cortes: el indicador dice «Avisos» (la entrada a la lista)");
                savePng(win.crop(top), out.getChildFile("01-indicador-5-audio-cerrado-" + tag + ".png"));
            }

            // 2. Las ventanas MÍNIMAS en los casos apretados: cómo se acorta el rótulo.
            {
                const std::vector<std::pair<std::string, Case>> tight = {
                    {"un-solo-show-cortes-ambar", {density, TextScale::Normal, 1, true, 7, 1}},
                    {"tres-solos-show-cortes-rojo", {density, TextScale::Normal, 3, true, 7, 2}},
                    {"tres-solos-show-cortes-rojo-letra-grande", {density, TextScale::Large, 3, true, 7, 2}},
                    {"un-solo-show-cortes-ambar-letra-grande", {density, TextScale::Large, 1, true, 7, 1}},
                    {"sin-solos-sin-show-cortes-rojo-letra-xl", {density, TextScale::XLarge, 0, false, 7, 2}},
                    // N10 (ronda 6): los casos que NO cabían a 1024 / 1180 px con la letra XL, a su nuevo mínimo.
                    {"un-solo-show-cortes-ambar-letra-xl", {density, TextScale::XLarge, 1, true, 7, 1}},
                    {"tres-solos-show-cortes-rojo-letra-xl", {density, TextScale::XLarge, 3, true, 7, 2}},
                    {"sin-solos-sin-show-cortes-ambar", {density, TextScale::Normal, 0, false, 7, 1}}};
                for (const auto& [name, c] : tight)
                {
                    auto engine = makeEngine();
                    auto win = openCase(*engine, c, theme);
                    auto& top = win->shell->rack().topBar();
                    const auto minimum = minimumWindowSizeFor(density, c.scale);
                    check(top.plan().fits && top.indicator().contentFits(),
                          tag + ": " + caseName(c) + " (" + scaleTag(c.scale) + ") cabe a " +
                              std::to_string(minimum.width) + " px; barra «" + levelName(top.plan().level) +
                              "», rótulo " + indicatorName(top.plan().indicator));
                    savePng(win->crop(top), out.getChildFile("02-minima-" + name + "-barra-" + tag + ".png"));
                    savePng(win->snap(), out.getChildFile("02-minima-" + name + "-ventana-" + tag + ".png"));
                }
            }

            // 2b. N11 / N12 (ronda 6): los tres rótulos del indicador (A «7 cortes · 3 avisos», B «7 · 3» con un icono
            // por parte, C icono con la insignia de CORTES y un punto de avisos), en ámbar y en rojo, y con 0 cortes.
            {
                struct Look
                {
                    const char* name;
                    std::uint64_t cuts;
                    AlertsLook look;
                    int alerts;
                };
                const Look looks[] = {{"ambar", 7, AlertsLook::Amber, 3},
                                      {"rojo", 7, AlertsLook::Red, 3},
                                      {"ambar-0-cortes", 0, AlertsLook::Amber, 3},
                                      {"rojo-0-cortes", 0, AlertsLook::Red, 3},
                                      {"sin-avisos", 7, AlertsLook::Off, 0},
                                      {"150-cortes", 150, AlertsLook::Amber, 3},
                                      {"1500-cortes-99mas-avisos", 1500, AlertsLook::Red, 150}};
                const std::pair<const char*, IndicatorLevel> levels[] = {
                    {"A", IndicatorLevel::Full}, {"B", IndicatorLevel::Short}, {"C", IndicatorLevel::Badge}};
                for (const auto& lk : looks)
                    for (const auto& [levelName, level] : levels)
                    {
                        CutsCounter counter;
                        counter.setStyle(theme, density, TextScale::Normal);
                        CutsSummary summary;
                        summary.total = lk.cuts;
                        counter.setSummary(summary, 0);
                        AlertsState alerts;
                        alerts.look = lk.look;
                        alerts.count = lk.alerts;
                        counter.setAlerts(alerts);
                        counter.setLevel(level);
                        const int ctl = layoutFor(density, TextScale::Normal).ctl;
                        counter.setBounds(0, 0, counter.widthFor(level), ctl);
                        // Sobre el fondo de la barra, ampliado 3x para ver el icono.
                        juce::Image img(juce::Image::ARGB, counter.getWidth() + 16, ctl + 16, true);
                        {
                            juce::Graphics g(img);
                            g.fillAll(Theme(theme).background());
                            g.setOrigin(8, 8);
                            counter.paintEntireComponent(g, false);
                        }
                        const auto big = img.rescaled(img.getWidth() * 3, img.getHeight() * 3,
                                                      juce::Graphics::highResamplingQuality);
                        check(counter.contentFits() || level == IndicatorLevel::Badge,
                              tag + ": rotulo " + levelName + " (" + lk.name + ") cabe en su ancho");
                        savePng(big, out.getChildFile(std::string("01b-rotulo-") + levelName + "-" + lk.name + "-" +
                                                      tag + ".png"));
                    }
            }

            // 3. El panel: vacío, con avisos, con un fallo vigente y la parte de cortes.
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                win.shell->openAlertList();
                win.refresh();
                check(win.shell->alertListOpen() && win.shell->alertsList().rowCount() == 0 &&
                          win.shell->rack().cutsPanel().alertsPart(),
                      tag + ": el panel abre con la parte «Avisos» vacía y dice que no hay avisos");
                savePng(win.snap(), out.getChildFile("03-panel-1-avisos-vacio-" + tag + ".png"));
                win.shell->closeAlertList();
                someAlerts(win);
                check(!win.shell->alertListOpen(), tag + ": con avisos nuevos el panel NO se abre solo");
                win.shell->rack().topBar().indicator().onClick(); // el toque en el indicador
                win.refresh();
                check(win.shell->alertListOpen() && win.shell->alertsList().rowCount() == 3 &&
                          win.shell->noticeCenter().unseenCount() == 0,
                      tag + ": con avisos sin ver el toque abre «Avisos» y los marca como vistos");
                check(win.shell->rack().topBar().indicator().alerts().look == AlertsLook::Off,
                      tag + ": con el panel abierto el indicador se queda sin la parte de avisos");
                savePng(win.snap(), out.getChildFile("03-panel-2-avisos-con-avisos-" + tag + ".png"));
                win.shell->closeAlertList();
            }
            {
                auto engine = makeEngine();
                engine->injectXruns(7);
                Window win(*engine, density, theme, w, h);
                FakeRestart fake;
                someAlerts(win);
                provokeFailure(win, fake);
                auto& ind = win.shell->rack().topBar().indicator();
                check(ind.alerts().look == AlertsLook::Red, tag + ": el reinicio fallido pone el indicador en rojo");
                win.shell->openAlertList();
                win.refresh();
                check(ind.alerts().look == AlertsLook::Red,
                      tag + ": abrir el panel no apaga el rojo mientras el fallo siga vigente");
                savePng(win.snap(), out.getChildFile("03-panel-3-avisos-con-fallo-vigente-" + tag + ".png"));
                // El panel no tapa PÁNICO ni SHOW: ni la cortina ni la tarjeta están sobre ellos.
                auto& top = win.shell->rack().topBar();
                auto& cuts = win.shell->rack().cutsPanel();
                const auto panic = win.shell->getLocalArea(&top, top.panicButton().getBounds());
                const auto showSw = win.shell->getLocalArea(&top, top.showSwitch().getBounds());
                check(!cuts.hitTest(cuts.getLocalPoint(win.shell.get(), panic.getCentre()).x,
                                    cuts.getLocalPoint(win.shell.get(), panic.getCentre()).y) &&
                          !cuts.hitTest(cuts.getLocalPoint(win.shell.get(), showSw.getCentre()).x,
                                        cuts.getLocalPoint(win.shell.get(), showSw.getCentre()).y),
                      tag + ": el panel deja pasar el toque sobre PÁNICO y SHOW");
                check(win.shell->getLocalArea(&cuts, cuts.cardBounds()).getY() >=
                          win.shell->getLocalArea(&top, top.getLocalBounds()).getBottom(),
                      tag + ": la tarjeta empieza bajo la barra superior");
                // La otra parte: el historial de cortes.
                (*cuts.tabButtonFor("")).onClick();
                win.refresh();
                check(cuts.isOpen() && !win.shell->alertListOpen() && cuts.tabId().empty(),
                      tag + ": «Historial de cortes» es la otra parte del mismo panel");
                savePng(win.snap(), out.getChildFile("03-panel-4-historial-de-cortes-" + tag + ".png"));
                cuts.close();
            }

            // 3b. N13 (ronda 6): el panel abierto en la ventana MÍNIMA: la tarjeta cuelga bajo la franja de modos y no
            // pisa ningún botón de la barra superior ni de la franja.
            for (const auto scale : {TextScale::Normal, TextScale::XLarge})
                for (const bool showAlertsPart : {true, false})
                {
                    auto engine = makeEngine();
                    Case c{density, scale, 1, false, showAlertsPart ? 0 : 7, showAlertsPart ? 1 : 0};
                    auto win = openCase(*engine, c, theme);
                    auto& rack = win->shell->rack();
                    auto& cuts = rack.cutsPanel();
                    rack.topBar().indicator().onClick();
                    win->refresh();
                    const auto card = win->shell->getLocalArea(&cuts, cuts.cardBounds());
                    const auto strip = win->shell->getLocalArea(&rack, rack.modeBar().getBounds());
                    bool overlaps = false;
                    for (auto* b : std::initializer_list<juce::Component*>{
                             &rack.modeBar().libraryButton(), &rack.modeBar().paletteButton(),
                             &rack.modeBar().settingsButton(), &rack.modeBar().helpButton(),
                             &rack.modeBar().modeButton(Mode::Rack), &rack.modeBar().modeButton(Mode::Chain),
                             &rack.modeBar().modeButton(Mode::Cues), &rack.modeBar().modeButton(Mode::Channels),
                             &rack.modeBar().modeButton(Mode::Mapping), &rack.topBar().panicButton(),
                             &rack.topBar().showSwitch(), &rack.topBar().indicator()})
                        overlaps = overlaps ||
                                   card.intersects(win->shell->getLocalArea(b->getParentComponent(), b->getBounds()));
                    check(cuts.isOpen() && !overlaps && card.getY() >= strip.getBottom() &&
                              win->shell->getLocalBounds().contains(card),
                          tag + ": panel abierto (" + scaleTag(scale) + ", " +
                              (showAlertsPart ? "Avisos" : "Historial") + ") a la ventana minima: la tarjeta (y " +
                              std::to_string(card.getY()) +
                              ") no pisa ningun boton de la barra ni de la franja (franja hasta y " +
                              std::to_string(strip.getBottom()) + ")");
                    savePng(win->snap(),
                            out.getChildFile(std::string("03b-panel-minima-") + scaleTag(scale) + "-" +
                                             (showAlertsPart ? "avisos" : "historial") + "-" + tag + ".png"));
                    cuts.close();
                }

            // 4. La línea de motivo (franja de modos), a tamaño real, y el realce del control tocado.
            {
                auto engine = makeEngine();
                Window win(*engine, density, theme, w, h);
                auto& rack = win.shell->rack();
                rack.modeBar().setModeBlocked(Mode::Mapping, true,
                                              juce::String::fromUTF8("no disponible con el modo SHOW"));
                rack.notePressed(&rack.modeBar().modeButton(Mode::Mapping));
                rack.modeBar().modeButton(Mode::Mapping).onClick(); // el rechazo lo explica la línea de motivo
                win.refresh();
                check(rack.reasonLine().active(), tag + ": el motivo sale en la línea de la franja de modos");
                check(rack.flashVisible(), tag + ": el control tocado se marca un instante");
                check(!rack.modeBar().reasonArea().isEmpty() && !win.shell->noticePanel().isVisible(),
                      tag + ": una línea, sin caja ni panel");
                check(rack.modeBar().reasonArea().getRight() <= rack.modeBar().libraryButton().getX(),
                      tag + ": la línea recupera el hueco hasta la biblioteca (el botón de la ronda 3 ya no está)");
                savePng(win.snap(), out.getChildFile("04-linea-motivo-ventana-" + tag + ".png"));
                savePng(win.crop(rack.modeBar()), out.getChildFile("04-linea-motivo-franja-1a1-" + tag + ".png"));
                rack.tickReason(juce::Time::getMillisecondCounter() + 1000);
                check(!rack.flashVisible(), tag + ": el realce se apaga solo a los pocos instantes");
                // Un motivo largo y otro corto, para ver cómo se corta.
                win.shell->showNotice({NoticeKind::Error, backlinedsp::ui::capture_lang::sample(
                                                              "Hay cambios sin guardar que no se pueden guardar aquí. "
                                                              "Guarda la sesión con otro nombre y vuelve a intentarlo.",
                                                              "There are unsaved changes that can't be saved here. "
                                                              "Save the session under another name and try again.")});
                win.refresh();
                savePng(win.crop(rack.modeBar()), out.getChildFile("04-linea-motivo-larga-1a1-" + tag + ".png"));
                win.shell->showNotice({NoticeKind::Warning, backlinedsp::ui::capture_lang::sample(
                                                                "Bloqueado en modo SHOW", "Blocked in SHOW mode")});
                win.refresh();
                savePng(win.crop(rack.modeBar()), out.getChildFile("04-linea-motivo-corta-1a1-" + tag + ".png"));
                // La franja de modos a la ventana mínima con el motivo largo.
                const auto minimum = minimumWindowSize(density);
                auto engine2 = makeEngine();
                Window small(*engine2, density, theme, minimum.width, minimum.height);
                small.shell->rack().showReason(backlinedsp::ui::capture_lang::sample(
                    "Bloqueado por el modo SHOW: este cambio puede cortar el audio del directo. "
                    "Sal de SHOW para hacerlo y vuelve a intentarlo cuando estés seguro.",
                    "Blocked by SHOW mode: this change could cut the live audio. "
                    "Leave SHOW to do it and try again when you're sure."));
                small.refresh();
                check(small.shell->rack().modeBar().plan().fits &&
                          !small.shell->rack().modeBar().reasonArea().isEmpty(),
                      tag + ": la franja de modos coloca todo a la ventana mínima con un motivo largo");
                savePng(small.crop(small.shell->rack().modeBar()),
                        out.getChildFile("04-franja-minima-motivo-largo-" + tag + ".png"));
            }
        }

    // 5. Tabla de medidas: por caso, ancho interior disponible, ancho necesario sin acortar el rótulo y acortándolo, y
    // el nivel usado. Ventana MÍNIMA de cada densidad (Normal 1024, Táctil 1180, Compacto 1024), claro y oscuro dan lo
    // mismo (mismas fuentes): se mide en oscuro.
    {
        std::ostringstream md;
        md << "# WS-253 · ronda 6 (N10): medidas de la barra superior a la ventana mínima de cada letra\n\n"
           << "Generado por `backlinedsp-ws253a-capture` (sección 5). «Disponible» = ancho interior de la barra a la "
              "ventana\n"
           << "mínima DE SU LETRA; «necesario sin acortar» = menor ancho interior con el que todo cabe SIN acortar el "
              "rótulo del\n"
           << "indicador (sólo cede nombre del show, estado, «sig.», nombre del cue y huecos); «necesario acortando» = "
              "lo mismo\n"
           << "con los niveles «7 · 3» e icono con insignia; «nivel usado» = lo que coloca `planTopBar` en esa "
              "ventana\n"
           << "(nivel de la barra / rótulo del indicador). Rótulos: **A** = «N cortes · M avisos», **B** = «N · M» "
              "con\n"
           << "iconos, **C** = icono con insignia. Todos los casos tienen `fits`.\n\n"
           << "## Cómo se calcula el mínimo de la ventana (N10)\n\n"
           << "`minimumWindowSizeFor(densidad, letra)` = ancho máximo entre el mínimo de la densidad (1024 Compacto y "
              "Normal, 1180 Táctil) y\n"
           << "`RackTopBar::requiredWindowWidth(densidad, letra)`. Éste mide una barra de prueba en el PEOR caso (SHOW "
              "puesto, indicador de\n"
           << "solo —uno con un nombre de 14 «W», o «99+ canales», en la escucha o en la PA; el rótulo se recorta con "
              "«…» al ancho de seis «M»; «N canales» no se recorta: el nombre cede antes que la ventana—, con y sin "
              "medida de audio y "
              "con "
              "avisos sin\n"
           << "ver o en rojo, número de cue de TRES cifras («888», el dígito más ancho), busca con `planTopBar` "
              "(`minTopBarWidth`, búsqueda "
              "binaria "
              "sobre `fits`) el\n"
           << "menor ancho interior con el que cabe en el ÚLTIMO escalón de la escalera (huecos a la mitad, rótulo en "
              "icono) y le suma\n"
           << "los dos márgenes laterales de la barra y un hueco (`gap`, 8 px Normal / 12 px Táctil) de holgura. Sin "
              "constantes.\n\n"
           << "| Densidad | Letra | Mínimo antes (px) | Barra pide (px de ventana) | Mínimo ahora (px) | Cambia |\n"
           << "|---|---|---:|---:|---:|:---:|\n";
        for (const auto density : {Density::Compact, Density::Normal, Density::Touch})
            for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
            {
                const int before = minimumWindowSize(density).width;
                const int need = RackTopBar::requiredWindowWidth(density, scale);
                const int now = minimumWindowSizeFor(density, scale).width;
                md << "| "
                   << (density == Density::Touch ? "Táctil" : (density == Density::Compact ? "Compacto" : "Normal"))
                   << " | " << (scale == TextScale::Normal ? "normal" : (scale == TextScale::Large ? "grande" : "XL"))
                   << " | " << before << " | " << need << " | " << now << " | " << (now != before ? "**sí**" : "no")
                   << " |\n";
                check(now >= before && (scale != TextScale::Normal || now == before),
                      std::string(densityTag(density)) + " " + scaleTag(scale) + ": el minimo " +
                          (now != before ? "sube" : "no cambia") + " (" + std::to_string(before) + " -> " +
                          std::to_string(now) + ")");
            }
        md << "\n";
        md << "\n## Número de cue de 1, 2, 3 y 4 cifras a la ventana mínima real\n\n"
           << "Barra superior con 1 solo (o 3), SHOW, 7 cortes y avisos en rojo; el cue activo es el último de un show "
              "de N cues.\n"
           << "«Margen» = ancho interior disponible − necesario acortando (negativo = no cabe).\n\n"
           << "| Densidad | Letra | Solos | Cue | Ventana (px) | Cabe | Margen (px) | Nivel usado |\n"
           << "|---|---|---:|---:|---:|:---:|---:|---|\n";
        {
            auto engine = makeEngine();
            engine->injectXruns(7);
            (void)engine->setShowMode(true);
            for (const int solos : {1, 3})
            {
                for (int i = 0; i < solos; ++i)
                    (void)engine->setSolo(engine->state().channels[static_cast<std::size_t>(i)].id, true);
                for (const auto density : {Density::Compact, Density::Normal, Density::Touch})
                    for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
                        for (const int cues : {8, 88, 888, 8888})
                        {
                            auto st = engine->state();
                            const auto first = st.snapshots.at(0);
                            st.snapshots.assign(static_cast<std::size_t>(cues), first);
                            st.activeSnapshotIndex = cues - 1;
                            const auto minimum = minimumWindowSizeFor(density, scale);
                            const auto lay = layoutFor(density, scale);
                            RackTopBar bar;
                            bar.setStyle(ThemeMode::Dark, density, scale);
                            bar.setSize(minimum.width, lay.ctl + 2 * lay.barPad);
                            bar.setAlerts(AlertsState{AlertsLook::Red, 3});
                            bar.setState(st);
                            const int needed = neededWidth(bar.measure(), true);
                            md << "| " << densityTag(density) << " | " << scaleTag(scale) << " | " << solos << " | "
                               << cues << " | " << minimum.width << " | " << (bar.plan().fits ? "sí" : "**NO**")
                               << " | " << (bar.measure().width - needed) << " | " << levelName(bar.plan().level)
                               << " |\n";
                            if (cues < 1000)
                                check(bar.plan().fits, densityTag(density) + " " + scaleTag(scale) + " " +
                                                           std::to_string(solos) + " solo(s) cue " +
                                                           std::to_string(cues) + ": cabe a " +
                                                           std::to_string(minimum.width) + " px");
                        }
            }
        }
        int rows = 0, notFit = 0, notFitEither = 0;
        int usedLevel[3] = {0, 0, 0};
        for (const auto density : {Density::Compact, Density::Normal, Density::Touch})
        {
            md << "\n## "
               << (density == Density::Touch ? "Táctil" : (density == Density::Compact ? "Compacto" : "Normal"))
               << " (ventana mínima " << minimumWindowSize(density).width << " px con letra normal y grande)\n\n";
            for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
            {
                md << "\n### "
                   << (scale == TextScale::Normal ? "Letra normal"
                                                  : (scale == TextScale::Large ? "Letra grande" : "Letra XL"))
                   << " (ventana mínima " << minimumWindowSizeFor(density, scale).width << " px)"
                   << "\n\n| Caso | Disponible (px) | Necesario sin acortar (px) | Necesario acortando (px) | "
                      "Necesario SIN indicador (px, la barra de antes de WS-253) | Nivel usado | Rótulo | Ancho del "
                      "indicador (px) | "
                      "Cabe | Margen (px) |\n"
                   << "|---|---:|---:|---:|---:|---|:---:|---:|:---:|---:|\n";
                for (const int solos : {0, 1, 3})
                    for (const bool show : {false, true})
                        for (const int xruns : {0, 7})
                            for (const int alerts : {0, 1, 2})
                            {
                                const Case c{density, scale, solos, show, xruns, alerts};
                                auto engine = makeEngine();
                                auto win = openCase(*engine, c, ThemeMode::Dark);
                                auto& top = win->shell->rack().topBar();
                                const auto m = top.measure();
                                const int plain = neededWidth(m, false);
                                const int shortened = neededWidth(m, true);
                                const int baseline = neededWidth(withoutIndicator(m), false, true);
                                const auto& plan = top.plan();
                                ++rows;
                                if (!plan.fits)
                                {
                                    ++notFit;
                                    if (baseline > m.width)
                                        ++notFitEither;
                                }
                                ++usedLevel[static_cast<int>(plan.indicator)];
                                md << "| " << caseName(c) << " | " << m.width << " | " << plain << " | " << shortened
                                   << " | " << baseline << " | " << levelName(plan.level) << " | "
                                   << (plan.indicator == IndicatorLevel::Full
                                           ? "A"
                                           : (plan.indicator == IndicatorLevel::Short ? "B" : "C"))
                                   << " | " << top.indicator().getWidth() << " | " << (plan.fits ? "sí" : "**NO**")
                                   << " | " << (m.width - shortened) << " |\n";
                                // N10: con el mínimo de SU letra los 324 caben, sin recortar nada.
                                check(plan.fits && top.indicator().contentFits() && m.width >= shortened,
                                      std::string(densityTag(density)) + " " + scaleTag(scale) + " " + caseName(c) +
                                          (plan.fits
                                               ? ": cabe (margen " + std::to_string(m.width - shortened) + " px)"
                                               : ": NO cabe (faltan " + std::to_string(shortened - m.width) + " px)"));
                            }
            }
        }
        md << "\n**Resumen:** " << rows << " casos; no caben " << notFit << " (de ellos, " << notFitEither
           << " no cabían tampoco SIN el indicador); rótulo A " << usedLevel[0] << ", B " << usedLevel[1] << ", C "
           << usedLevel[2] << ".\n";
        out.getParentDirectory()
            .getChildFile("01-medidas.md")
            .replaceWithText(juce::String::fromUTF8(md.str().c_str()));
        std::cout << "guardado 01-medidas.md (" << rows << " casos, no caben " << notFit << ")\n";
    }

    // 6. Una sesión de uso normal: ninguna caja (mute, fader, cue, SHOW, guardar) y el indicador sin avisos.
    {
        auto engine = makeEngine();
        Window win(*engine, Density::Normal, ThemeMode::Dark, 1366, 800);
        auto& rack = win.shell->rack();
        const auto id0 = engine->state().channels[0].id;
        int steps = 0;
        const auto step = [&](const std::string& what)
        {
            win.refresh();
            ++steps;
            check(!win.shell->noticeVisible() && !win.shell->noticePanel().isVisible() && !rack.cutsPanel().isOpen() &&
                      rack.topBar().indicator().alerts().look == AlertsLook::Off,
                  "uso normal, " + what + ": ninguna caja, ninguna línea, ningún panel y sin avisos en el indicador");
            savePng(win.snap(), out.getChildFile("06-uso-normal-" + std::to_string(steps) + "-" + what + ".png"));
        };
        step("inicio");
        (void)engine->setMute(id0, true);
        step("mute");
        (void)engine->setTrimDb(id0, -3.0f);
        step("fader");
        if (engine->state().snapshots.size() > 1)
            (void)engine->recallSnapshot(engine->state().snapshots[1].id);
        step("cue");
        (void)engine->setShowMode(true);
        step("show");
        (void)engine->setShowMode(false);
        win.shell->onSaveRequested = [] {};
        win.shell->runMenuCommand(MenuCommand::SaveSession);
        step("guardar");
    }

    check(juce::Desktop::getInstance().getNumComponents() == desktopBefore, "no se creó ninguna ventana de escritorio");
    std::cout << (failures == 0 ? "TODO OK\n" : "HAY FALLOS\n");
    return failures == 0 ? 0 : 1;
}
