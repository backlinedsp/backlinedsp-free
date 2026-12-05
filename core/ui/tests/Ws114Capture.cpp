// WS-114 (b): capturas de la franja de modos y medidas SIN ventana: monta RackView fuera del escritorio sobre
// MockEngine y guarda PNG con createComponentSnapshot. No roba el primer plano, no abre dispositivos ni simula entrada.
// No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws114-capture <directorio-de-salida>
// Genera 05-franja-<variante>-<densidad>-<tema>.png (Normal y Tactil, oscuro y claro): con rotulos (1366), sólo iconos
// (860, porque no caben los rotulos), compacta (1920, preferencia «Barra de modos compacta»), modo atenuado en SHOW
// (Canales y Mapping «proxima version» con la insignia y la franja lock) y con el panel de plugin como capa sobre la
// Cadena. Con --measure escribe en 06-measure.log el alto de la franja y los topes de tarjetas del anexo C de ADR-0010
// a 1024x640, 1280x720 y 1366x768.

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/StripLayout.h"

#include <fstream>
#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
void save(juce::Component& c, const juce::File& file)
{
    const auto image = c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << "\n";
}

std::unique_ptr<MockEngine> loadEngine()
{
    auto limits = kReferenceLimits;
    limits.pluginInstances = EditionLimits::kUnlimited;
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, limits, engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    return engine;
}

struct Shot
{
    Shot(Density d, ThemeMode t, int w, int h) : engine(loadEngine()), view(*engine, {d, t, false})
    {
        engine->setHasEditor(PluginId{3}, true);
        view.setPluginLibrary(engine.get(), {});
        view.setSize(w, h);
    }
    std::unique_ptr<MockEngine> engine;
    RackView view;
};

const char* densityTag(Density d)
{
    return d == Density::Touch ? "tactil" : "normal";
}
const char* themeTag(ThemeMode t)
{
    return t == ThemeMode::Dark ? "oscuro" : "claro";
}

/// Mide el alto de la franja y los topes de tarjetas (Normal y Tactil) a las ventanas del anexo C de ADR-0010. `Hc` es
/// el alto de cliente de la ventana; el anexo C da 640 (1024x640), 642 (1280x720) y 690 (1366x768).
void measure(std::ostream& log)
{
    struct Window
    {
        int w, hc;
        const char* name;
        int normalFull, normalCompact, touchFull, touchCompact; ///< lo que dice el anexo C (0 = no aplica)
    };
    const Window windows[] = {
        {1024, 640, "1024x640", 4, 5, 0, 0}, {1280, 642, "1280x720", 4, 5, 2, 2}, {1366, 690, "1366x768", 4, 5, 2, 3}};
    log << "# WS-114 (b): alto de la franja de modos y topes de tarjetas (anexo C de ADR-0010). Hc = alto de "
           "cliente.\n";
    for (const Density d : {Density::Normal, Density::Touch})
    {
        const auto m = layoutFor(d, TextScale::Normal);
        // La barra inferior de WS-091 medía 60 px en Normal y 72 en Tactil (ADR-0010: `ctl + 2*barPad`); la franja
        // de modos ocupa su sitio, bajo la barra superior.
        const int oldBottom = d == Density::Normal ? 60 : 72;
        log << "densidad " << densityTag(d) << ": barra superior " << RackTopBar::preferredHeight(d)
            << " px, franja de modos " << RackModeBar::preferredHeight(d) << " px (ctl + 2*barPad = " << m.ctl
            << " + 2*" << m.barPad << "), barra inferior de "
            << "WS-091 " << oldBottom << " px: coste vertical " << (RackModeBar::preferredHeight(d) - oldBottom)
            << " px " << (RackModeBar::preferredHeight(d) == oldBottom ? "(CERO)" : "(DIFIERE)") << '\n';
        // El cromo de ventana que usa el anexo C es `wc = 2·barra + 2·gap`: aquí con las alturas REALES de los
        // componentes (barra superior + franja de modos + 2·gap), no con la fórmula.
        const int wcReal = RackTopBar::preferredHeight(d) + RackModeBar::preferredHeight(d) + 2 * m.gap;
        log << "  cromo de ventana wc: componentes " << wcReal << " px, modelo `windowChrome` " << windowChrome(m)
            << " px " << (wcReal == windowChrome(m) ? "(IGUAL)" : "(DIFIERE)") << '\n';
        for (const auto& w : windows)
        {
            if (d == Density::Touch && w.touchFull == 0)
                continue;
            // Fórmula del anexo C con el cromo real: Z = Hc - wc - sc - F, tope = floor((Z + gap) / (h + gap)).
            const int fader = faderHeight(m, w.hc);
            const int zone = std::max(0, w.hc - wcReal - stripChrome(m) - fader);
            const int full = cardCapacity(m, zone, CardForm::Full);
            const int compact = cardCapacity(m, zone, CardForm::Compact);
            const int expectedFull = d == Density::Normal ? w.normalFull : w.touchFull;
            const int expectedCompact = d == Density::Normal ? w.normalCompact : w.touchCompact;
            const bool same = full == expectedFull && compact == expectedCompact;
            Shot s(d, ThemeMode::Dark, w.w, w.hc);
            auto& view = s.view;
            const int contentNow = w.hc - view.topBar().getHeight() - view.modeBar().getHeight();
            const int contentBefore = w.hc - RackTopBar::preferredHeight(d) - oldBottom;
            log << "  " << densityTag(d) << " " << w.name << " (Hc " << w.hc << "): franja y=" << view.modeBar().getY()
                << " alto=" << view.modeBar().getHeight() << ", contenido " << contentNow
                << " px (antes, con la barra inferior: " << contentBefore << ") "
                << (contentNow == contentBefore ? "IGUAL" : "DIFIERE") << "; F=" << fader << " Z=" << zone
                << ", tope llenas/compactas " << full << "/" << compact << " (anexo C: " << expectedFull << "/"
                << expectedCompact << ") " << (same ? "SIN CAMBIOS" : "DIFIERE") << '\n';
        }
    }
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws114-capture <directorio> [--measure]\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile("05-" + name + ".png"); };
    bool measureOnly = false;
    for (int i = 2; i < argc; ++i)
        measureOnly = measureOnly || std::string(argv[i]) == "--measure";

    if (measureOnly)
    {
        out.createDirectory();
        std::ofstream log((out.getFullPathName() + "/06-measure.log").toStdString(), std::ios::app);
        measure(log);
        measure(std::cout);
        return 0;
    }

    for (const Density d : {Density::Normal, Density::Touch})
        for (const ThemeMode t : {ThemeMode::Dark, ThemeMode::Light})
        {
            const auto tag = juce::String(densityTag(d)) + "-" + themeTag(t);
            // Con rótulos: la app a 1366 (con la franja bajo la barra superior) y la franja sola
            {
                Shot s(d, t, 1366, 768);
                save(s.view, file("franja-rotulos-" + tag));
                save(s.view.modeBar(), file("franja-rotulos-sola-" + tag));
            }
            // Sólo iconos: no caben los rótulos
            {
                Shot s(d, t, d == Density::Touch ? 760 : 700, 768);
                save(s.view, file("franja-iconos-" + tag));
            }
            // Compacta: la preferencia fuerza los iconos aunque sobre sitio, con el mismo alto
            {
                Shot s(d, t, 1366, 768);
                s.view.setCompactModeBar(true);
                save(s.view, file("franja-compacta-" + tag));
                save(s.view.modeBar(), file("franja-compacta-sola-" + tag));
            }
            // SHOW: la franja y la Cadena en sólo lectura; Canales y Mapping atenuados por «próxima versión»
            {
                Shot s(d, t, 1366, 768);
                s.engine->setShowMode(true);
                s.view.showMode(Mode::Chain);
                save(s.view, file("franja-show-cadena-" + tag));
                s.view.showMode(Mode::Cues);
                save(s.view, file("franja-show-cues-" + tag));
            }
            // Capa: el panel del plugin sobre la Cadena, con el origen resaltado en la franja
            {
                Shot s(d, t, 1366, 768);
                s.view.showMode(Mode::Chain);
                s.view.openPluginFromChain(PluginId{3});
                save(s.view, file("franja-panel-sobre-cadena-" + tag));
            }
        }
    return 0;
}
