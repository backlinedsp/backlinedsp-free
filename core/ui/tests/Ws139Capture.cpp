// WS-139: capturas y medidas de la fila única del panel de edición SIN ventana: monta RackView fuera del escritorio
// sobre MockEngine y guarda PNG con createComponentSnapshot. No roba el primer plano, no abre dispositivos ni ventanas
// de editor reales y no simula entrada. No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws139-capture <directorio-de-salida>
// Genera 05-despues-<variante>-<densidad>.png y 06-measure.log (cromo = y del hueco del editor en coordenadas de la
// ventana, y alto de cada fila). Variantes: panel (1366x768), panel-1024 (1024x640 Normal / 1024x800 Táctil), recorte
// (editor que no cabe: sólo «Flotante», WS-239), muchas (cadena larga: las pestañas se desplazan) y cues (sin fila «‹
// Rack»).

#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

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
    Shot(Density d, int w, int h) : engine(loadEngine()), view(*engine, {d, ThemeMode::Dark, false})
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

/// Mide el cromo del panel de plugin en la ventana: y del hueco del editor y alto de cada fila.
void measure(std::ostream& log, const juce::String& what, Shot& s)
{
    auto* screen = s.view.pluginScreen();
    if (screen == nullptr)
    {
        log << what << ": sin panel\n";
        return;
    }
    const auto body = screen->bodyBounds();
    const int bodyY = s.view.getLocalPoint(screen, body.getPosition()).y;
    const auto& plan = screen->barPlan();
    log << what << ": ventana " << s.view.getWidth() << "x" << s.view.getHeight()
        << " | cromo (y del hueco) = " << bodyY << " px | fila del panel = " << screen->headerBounds().getHeight()
        << " px | hueco " << body.getWidth() << "x" << body.getHeight() << " | nivel " << static_cast<int>(plan.level)
        << " | canales visibles " << plan.channelsShown << " | desplaza " << (plan.scrolls ? "si" : "no") << " | menu "
        << plan.overflow.size() << " | recorte " << (screen->editorFit() != FitState::Natural ? "si" : "no")
        << " | altura minima de controles "
        << std::min({screen->backButton().getHeight(), screen->paramsButton().getHeight(),
                     screen->floatButton().getHeight(), screen->tabsBar().getHeight()})
        << " px\n";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws139-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    out.createDirectory();
    std::ofstream log(out.getChildFile("06-measure.log").getFullPathName().toStdString());
    log << "WS-139: medidas sobre las capturas (tema oscuro). Antes (beta.6): 60 + 60 + 60 + 52 = 232 px en Normal.\n";
    for (const auto d : {Density::Normal, Density::Touch})
    {
        const juce::String tag = densityTag(d);
        const int h1024 = d == Density::Touch ? 800 : 640;
        {
            Shot s(d, 1366, 768);
            s.view.showMode(Mode::Chain);
            s.view.openPluginFromChain(PluginId{3});
            save(s.view, out.getChildFile("05-despues-panel-" + tag + ".png"));
            measure(log, "panel 1366x768 " + tag, s);
        }
        {
            Shot s(d, 1024, h1024);
            s.view.showMode(Mode::Chain);
            s.view.openPluginFromChain(PluginId{3});
            save(s.view, out.getChildFile("05-despues-panel-1024-" + tag + ".png"));
            measure(log, "panel 1024 " + tag, s);
        }
        {
            Shot s(d, 1366, 768);
            s.engine->setEditorNaturalSize(PluginId{3}, 1600, 1000);
            s.view.showMode(Mode::Chain);
            s.view.openPluginFromChain(PluginId{3});
            save(s.view, out.getChildFile("05-despues-recorte-" + tag + ".png"));
            measure(log, "recorte 1366x768 " + tag, s);
        }
        {
            Shot s(d, 1366, 768);
            const auto channel = s.engine->state().channels[1].id;
            for (int i = 0; i < 7; ++i)
                s.engine->addPlugin(channel, "Plugin nuevo");
            s.view.showMode(Mode::Chain);
            s.view.openPluginFromChain(PluginId{3});
            if (auto* screen = s.view.pluginScreen())
                screen->tabsBar().tab(screen->tabsBar().tabCount() - 1)->activate();
            save(s.view, out.getChildFile("05-despues-muchas-" + tag + ".png"));
            measure(log, "muchas 1366x768 " + tag, s);
        }
        {
            // Plugin sin editor propio: el aviso con su nombre dentro del hueco, sin pulsar nada
            Shot s(d, 1366, 768);
            s.engine->setHasEditor(PluginId{2}, false);
            s.view.showMode(Mode::Chain);
            s.view.openPluginFromChain(PluginId{2});
            save(s.view, out.getChildFile("05-despues-sin-editor-" + tag + ".png"));
            measure(log, "sin editor 1366x768 " + tag, s);
            if (auto* screen = s.view.pluginScreen())
                log << "  nota «Sin editor propio»: " << screen->noEditorNoteBounds().getHeight()
                    << " px de alto (una linea, sin banner: bannerBounds " << screen->bannerBounds().getHeight()
                    << " px)" << std::endl;
        }
        {
            Shot s(d, 1366, 768);
            s.view.showMode(Mode::Cues);
            save(s.view, out.getChildFile("05-despues-cues-" + tag + ".png"));
        }
    }
    return 0;
}
