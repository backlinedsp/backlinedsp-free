// WS-103: capturas de la tecla de disparo y el color del snapshot SIN ventana: monta la vista fuera del escritorio y
// guarda PNG con createComponentSnapshot. No roba el primer plano, no abre dispositivos ni simula entrada (la
// "pulsación" se construye en código). No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws103-capture <directorio-de-salida>

#include "backlinedsp/ui/KeyBridge.h"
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
    Screen(MockEngine& e, Density d, ThemeMode mode) : engine(e), view(e)
    {
        view.setStyle(Theme(mode), d);
        view.setSize(d == Density::Touch ? 1024 : 1280, d == Density::Touch ? 640 : 720);
        engine.setListener([this](const RackChange&) { view.refresh(); });
        view.refresh();
    }
    ~Screen()
    {
        engine.setListener({});
    }
    void press(const char* chordText)
    {
        if (const auto chord = parseKeyChord(chordText))
            view.handleCaptureKey(*chord);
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
        std::cerr << "uso: backlinedsp-ws103-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile(name + ".png"); };

    for (const Density d : {Density::Normal, Density::Touch})
    {
        for (const ThemeMode mode : {ThemeMode::Dark, ThemeMode::Light})
        {
            const juce::String tag = juce::String(d == Density::Touch ? "tactil" : "normal") +
                                     (mode == ThemeMode::Light ? "-claro" : "-oscuro");
            // Detalle con tecla y color asignados.
            auto engine = loadEngine();
            engine->setSnapshotKeyTrigger(engine->state().snapshots[0].id, "F5");
            engine->setSnapshotKeyTrigger(engine->state().snapshots[1].id, "ctrl+2");
            Screen s(*engine, d, mode);
            s.view.select(1);
            s.view.setColourIndex(4);
            save(s.view, file("05-detalle-" + tag));
            if (d == Density::Normal && mode == ThemeMode::Dark)
            {
                s.view.beginKeyCapture();
                save(s.view, file("05-captura-" + tag));
                s.press("ctrl+K"); // reservada: se rechaza con motivo y sigue capturando
                save(s.view, file("05-reservada-" + tag));
                s.press("F5"); // la usa el 1: pide confirmación
                save(s.view, file("05-conflicto-" + tag));
                s.view.cancelKeyReassign();
                s.view.noColourButton().onClick();
                save(s.view, file("05-sin-color-" + tag));
            }
        }
    }
    return 0;
}
