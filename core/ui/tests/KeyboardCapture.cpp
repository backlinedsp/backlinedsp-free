// WS-059: capturas de la paleta de comandos, del botón "⌘" y de la barra de la pantalla del plugin SIN ventana: monta
// AppShell fuera del escritorio sobre el motor simulado y guarda PNG con createComponentSnapshot. No roba el primer
// plano, no abre dispositivos de audio y no manda entrada al sistema. No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-keyboard-capture <directorio-de-salida>

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"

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

struct Rig
{
    Rig(Density d, ThemeMode t)
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                  error))
        {
            std::cerr << "no se pudo cargar el fixture: " << error << "\n";
            std::exit(1);
        }
        engine->setSnapshotKeyTrigger(engine->state().snapshots[1].id, "F2");
        engine->setSnapshotKeyTrigger(engine->state().snapshots[2].id, "ctrl+1");
        AppShellOptions options;
        options.animate = false;
        options.autoRefresh = false;
        options.density = d;
        options.theme = t;
        shell = std::make_unique<AppShell>(*engine, options);
        shell->setSize(1280, d == Density::Touch ? 900 : 800);
        shell->refresh(0);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
};

juce::String name(Density d, ThemeMode t)
{
    return juce::String(densityName(d)) + "-" + (t == ThemeMode::Dark ? "dark" : "light");
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-keyboard-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const auto file = [&](const juce::String& n) { return out.getChildFile(n + ".png"); };

    // 1. Paleta abierta (lista completa) en las cuatro combinaciones.
    for (const auto d : {Density::Normal, Density::Touch})
        for (const auto t : {ThemeMode::Dark, ThemeMode::Light})
        {
            Rig r(d, t);
            r.shell->openPalette();
            save(*r.shell, file("05-paleta-" + name(d, t)));
        }

    // 2. Con filtro "cancion" (sin tilde encuentra "Canción") y sin resultados.
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.shell->openPalette();
        r.shell->palette().setQuery("cancion");
        save(*r.shell, file("05-paleta-filtro-" + name(d, ThemeMode::Dark)));
    }
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.shell->openPalette();
        r.shell->palette().setQuery("zzzz");
        save(*r.shell, file("05-paleta-sin-resultados-normal-dark"));
    }

    // 3. En modo SHOW: sin Cadena, Plugins, I/O ni "Activar modo show".
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.engine->setShowMode(true);
        r.shell->refresh(10);
        r.shell->openPalette();
        save(*r.shell, file("05-paleta-show-" + name(d, ThemeMode::Dark)));
    }

    // 4. Elegida una fila lejana (la lista se desplaza).
    {
        Rig r(Density::Touch, ThemeMode::Dark);
        r.shell->openPalette();
        r.shell->palette().select(static_cast<int>(r.shell->palette().results().size()) - 1);
        save(*r.shell, file("05-paleta-desplazada-touch-dark"));
    }

    // 5. Barra inferior con el botón "⌘" (camino táctil).
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        save(*r.shell, file("05-barra-comandos-" + name(d, ThemeMode::Dark)));
    }

    // 6. Barra de la pantalla del plugin: 44 px en Normal y 56 px en Táctil.
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.shell->rack().runAction("plugin:pl2");
        std::cout << "  barra plugin " << densityName(d) << ": alto "
                  << r.shell->rack().pluginScreen()->headerBounds().getHeight() << " px\n";
        save(*r.shell, file("05-plugin-barra-" + name(d, ThemeMode::Dark)));
    }
    return 0;
}
