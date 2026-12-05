// WS-085: capturas sin ventana real del Rack y de Ajustes > Apariencia con el texto a 1,0 / 1,15 / 1,3, en densidad
// Normal y Táctil, a la ventana mínima de cada densidad. Guarda PNG con createComponentSnapshot: no roba el primer
// plano, no abre dispositivos ni simula entrada. No forma parte de ctest; se lanza a mano:
//
//   backlinedsp-ws085-capture <directorio-de-salida>
//
// Genera `05-<rack|ajustes-apariencia|ajustes-apariencia-fin|snapshots>-<normal|touch>-texto-<100|115|130>.png`.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

#include <iostream>

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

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

const char* densityTag(Density d)
{
    return d == Density::Touch ? "touch" : "normal";
}

const char* scaleTag(TextScale s)
{
    switch (s)
    {
    case TextScale::Normal:
        return "100";
    case TextScale::Large:
        return "115";
    case TextScale::XLarge:
        return "130";
    }
    return "100";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws085-capture <directorio-de-salida>\n";
        return 2;
    }
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile(argv[1]);

    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
        {
            std::unique_ptr<MockEngine> engine;
            std::string error;
            if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
            {
                std::cerr << "no se pudo cargar el fixture: " << error << "\n";
                return 1;
            }
            for (const char* name : {"Segundo tema", "Balada final", "Bis"})
                engine->saveSnapshot(name);
            AppShellOptions options;
            options.density = density;
            options.textScale = scale;
            options.animate = false;
            options.autoRefresh = false;
            AppShell shell(*engine, options);
            const auto minimum = minimumWindowSize(density);
            shell.setSize(minimum.width, minimum.height);
            SettingsInfo info;
            info.dataDir = "C:/Users/tecnico/AppData/Local/BacklineDSP";
            info.appVersion = "0.1.0";
            info.engineVersion = "0.1.0";
            shell.setSettingsInfo(info);
            shell.refresh(0);

            const juce::String suffix = juce::String("-") + densityTag(density) + "-texto-" + scaleTag(scale) + ".png";
            save(shell, out.getChildFile("05-rack" + suffix));

            shell.rack().runAction("view:snapshots");
            shell.refresh(500);
            save(shell, out.getChildFile("05-snapshots" + suffix));
            shell.rack().runAction("view:rack");

            shell.openSettings(SettingsSection::Appearance);
            shell.refresh(1000);
            save(shell, out.getChildFile("05-ajustes-apariencia" + suffix));
            shell.settings().scrollToEnd(); // el selector de tamaño de texto queda al final de la sección
            save(shell, out.getChildFile("05-ajustes-apariencia-fin" + suffix));
        }
    return 0;
}
