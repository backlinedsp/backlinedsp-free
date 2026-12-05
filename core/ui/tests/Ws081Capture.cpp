// WS-081: capturas de Snapshots v2 (Que cambiara, Mostrar todo, Cambios desde el recall, vista previa en el Rack) SIN
// ventana: monta las vistas fuera del escritorio y guarda PNG con createComponentSnapshot. No roba el primer plano, no
// abre dispositivos ni simula entrada. No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws081-capture <directorio-de-salida>

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/SnapshotsView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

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
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    engine->recallSnapshot(engine->state().snapshots[0].id);
    return engine;
}

struct Screen
{
    Screen(MockEngine& e, Density d) : engine(e), view(e)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(d == Density::Touch ? 1024 : 1280, d == Density::Touch ? 640 : 720);
        engine.setListener([this](const RackChange&) { view.refresh(); });
        view.refresh();
    }
    ~Screen()
    {
        engine.setListener({});
    }
    MockEngine& engine;
    SnapshotsView view;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws081-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile(name + ".png"); };

    for (const Density d : {Density::Normal, Density::Touch})
    {
        const juce::String tag = d == Density::Touch ? "tactil" : "normal";
        {
            // Snapshot 3 seleccionado con el 1 activo: Que cambiara + Recall (N cambios).
            auto engine = loadEngine();
            Screen s(*engine, d);
            s.view.select(2);
            save(s.view, file("05-que-cambiara-" + tag));
            s.view.setShowAll(true);
            save(s.view, file("05-que-cambiara-todo-" + tag));
        }
        {
            // El activo con cambios en directo: Cambios desde el recall + Actualizar con estos cambios.
            auto engine = loadEngine();
            Screen s(*engine, d);
            engine->setMute(engine->state().channels[0].id, !engine->state().channels[0].mute);
            engine->setTrimDb(engine->state().channels[1].id, engine->state().channels[1].gainDb + 2.5f);
            engine->setBypass(engine->state().channels[1].slots[0].id, !engine->state().channels[1].slots[0].bypass);
            s.view.select(0);
            save(s.view, file("05-desde-el-recall-" + tag));
        }
        {
            // Sin cambios: el estado ya coincide (las listas de siempre).
            auto engine = loadEngine();
            Screen s(*engine, d);
            s.view.select(0);
            save(s.view, file("05-sin-cambios-" + tag));
        }
        {
            // Rack: chip del siguiente en la barra y puntos ambar mientras se mantiene el botón ▶.
            auto engine = loadEngine();
            RackViewOptions options;
            options.density = d;
            options.theme = ThemeMode::Dark;
            options.animate = false;
            RackView rack(*engine, options);
            rack.setSize(1500, d == Density::Touch ? 900 : 800);
            save(rack, file("05-rack-chip-" + tag));
            rack.previewSnapshot(+1, true);
            save(rack, file("05-rack-vista-previa-" + tag));
            rack.previewSnapshot(+1, false);
        }
    }
    return 0;
}
