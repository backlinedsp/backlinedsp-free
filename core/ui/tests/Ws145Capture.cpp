// WS-145: capturas SIN ventana para el manual con el texto «cue»: Rack en modo SHOW (1366x768, Normal, oscuro) y Rack
// con la vista previa del recall. AppShell/RackView fuera del escritorio sobre MockEngine; no abre dispositivos ni
// simula entrada. Uso: backlinedsp-ws145-capture <directorio-de-salida>. No es un test: se lanza a mano.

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
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-328: BACKLINEDSP_TEST_LANG (sin ella, español)
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws145-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!backlinedsp::ui::capture_lang::loadMockEngine(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits,
                                                       engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        return 2;
    }
    {
        RackViewOptions options;
        options.animate = false;
        backlinedsp::ui::capture_lang::CaptureSourceHolder source(*engine); // WS-333
        RackView view(source.get(), options);
        view.setSize(1366, 768);
        save(view, out.getChildFile("09-rack-cue-normal-oscuro-1366.png"));
        engine->setShowMode(true);
        view.setSize(1366, 690);
        save(view, out.getChildFile("09-rack-show-1366.png"));
    }
    {
        // WS-149: Canales › Dispositivo con un cambio de dispositivo fallido (el motor mantiene el anterior y lo
        // explica).
        std::unique_ptr<MockEngine> failing;
        if (!backlinedsp::ui::capture_lang::loadMockEngine(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo,
                                                           kReferenceLimits, failing, error))
            return 2;
        RackViewOptions options;
        options.animate = false;
        backlinedsp::ui::capture_lang::CaptureSourceHolder source(*failing); // WS-333
        RackView view(source.get(), options);
        view.setSize(1366, 768);
        view.runAction("view:io");
        failing->setIoLastError("el dispositivo no admite 22050 Hz");
        failing->update(0.1);
        save(view, out.getChildFile("39-dispositivo-fallo-revierte-normal.png"));
    }
    return 0;
}
