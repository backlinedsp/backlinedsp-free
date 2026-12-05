// WS-227: captura de la franja de modos con cinco entradas SIN ventana (offscreen, sin entrada simulada). Uso:
// backlinedsp-ws227-capture <directorio-de-salida>. Genera 74-franja-cinco-modos-<densidad>-1366.png (ventana completa)
// y 74-franja-cinco-modos-<densidad>-1366-recorte.png (barra superior y franja). No forma parte de ctest.

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
void save(juce::Component& c, juce::Rectangle<int> area, const juce::File& file)
{
    const auto image = c.createComponentSnapshot(area, true, 1.0f);
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << "\n";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws227-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    for (const Density d : {Density::Normal, Density::Touch})
    {
        std::unique_ptr<MockEngine> engine;
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                  error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            return 2;
        }
        RackView view(*engine, {d, ThemeMode::Dark, false});
        view.setPluginLibrary(engine.get(), {});
        view.setSize(1366, 768);
        engine->update(0.5);
        engine->update(1.7);
        for (int i = 0; i < view.columnCount(); ++i)
            view.column(i)->setMeters(engine->meters(view.column(i)->channelId()));
        const juce::String tag = d == Density::Touch ? "tactil" : "normal";
        save(view, view.getLocalBounds(), out.getChildFile("74-franja-cinco-modos-" + tag + "-1366.png"));
        const auto strip = view.topBar().getBounds().getUnion(view.modeBar().getBounds());
        save(view, strip, out.getChildFile("74-franja-cinco-modos-" + tag + "-1366-recorte.png"));
    }
    return 0;
}
