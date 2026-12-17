// WS-075: capturas del Rack v2 SIN ventana: monta RackView fuera del escritorio sobre MockEngine y guarda PNG con
// createComponentSnapshot. No roba el primer plano, no abre dispositivos ni simula entrada. No forma parte de ctest; se
// lanza a mano.
//
// Uso: backlinedsp-ws075-capture <directorio-de-salida>
// Genera 05-rack-<densidad>-<tema>-<ancho>.png (Normal y Tactil, oscuro y claro, 1366 y 1920) y casos sueltos:
// mini-panel abierto, dos filas en una ventana estrecha, modo SHOW, vista previa del recall y salida con 8 medidores.

#include "CaptureLanguage.h" // WS-328
#include "CaptureSession.h"  // WS-333
#include "CaptureSource.h"   // WS-333
#include "backlinedsp/ui/RackView.h"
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
    if (!backlinedsp::ui::capture_lang::loadMockEngine(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits,
                                                       engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    return engine;
}

/// Medidores en un instante fijo (la vista no anima en las capturas): reproducible.
void feedMeters(RackView& view, MockEngine& engine)
{
    engine.update(0.5);
    engine.update(1.7);
    const auto now = static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
    for (int i = 0; i < view.columnCount(); ++i)
        view.column(i)->setMeters(engine.meters(view.column(i)->channelId()));
    view.outputSection().setLevels(engine.outputMeters(), now);
}

struct Shot
{
    Shot(Density d, ThemeMode t, int w, int h)
        : engine(loadEngine()), source(*engine), view(source.get(), {d, t, false})
    {
        view.setPluginLibrary(engine.get(), {});
        view.setSize(w, h);
        feedMeters(view, *engine);
    }
    std::unique_ptr<MockEngine> engine;
    backlinedsp::ui::capture_lang::CaptureSourceHolder source; // WS-333
    RackView view;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-328: BACKLINEDSP_TEST_LANG (sin ella, español)
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws075-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile("05-" + name + ".png"); };

    struct Screen
    {
        int w, h;
        const char* tag;
    };
    // Alto de cliente de 1366x768 (Windows 11) y de 1920x1080 al 100 %, anexo C del ADR-0010.
    const Screen screens[] = {{1366, 690, "1366"}, {1920, 1002, "1920"}};
    for (const Density d : {Density::Normal, Density::Touch})
        for (const ThemeMode t : {ThemeMode::Dark, ThemeMode::Light})
            for (const auto& sc : screens)
            {
                Shot s(d, t, sc.w, sc.h);
                save(s.view, file(juce::String("rack-") + (d == Density::Touch ? "tactil" : "normal") + "-" +
                                  (t == ThemeMode::Dark ? "oscuro" : "claro") + "-" + sc.tag));
            }

    {
        // Mini-panel abierto en la primera tarjeta de cada tira.
        Shot s(Density::Normal, ThemeMode::Dark, 1920, 1002);
        std::cout << s.view.runAction("panel:open") << "\n";
        save(s.view, file("rack-normal-oscuro-1920-minipanel"));
    }
    {
        Shot s(Density::Normal, ThemeMode::Dark, 1366, 690);
        std::cout << s.view.runAction("panel:open") << "\n";
        save(s.view, file("rack-normal-oscuro-1366-minipanel"));
    }
    {
        // Ventana estrecha: dos filas, la salida en la segunda, sin scroll horizontal.
        Shot s(Density::Normal, ThemeMode::Dark, 860, 780);
        save(s.view, file("rack-normal-oscuro-860-dos-filas"));
    }
    {
        Shot s(Density::Normal, ThemeMode::Dark, 1366, 690);
        std::cout << s.view.runAction("show:1") << "\n";
        save(s.view, file("rack-normal-oscuro-1366-show"));
    }
    {
        // Vista previa del recall (puntos ambar) con el snapshot 2 como destino.
        Shot s(Density::Normal, ThemeMode::Dark, 1366, 690);
        s.view.previewSnapshot(1, true);
        save(s.view, file("rack-normal-oscuro-1366-vista-previa"));
    }
    std::cout << "listo\n";
    return 0;
}
