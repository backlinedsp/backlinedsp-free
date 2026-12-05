// WS-074: capturas de la pantalla de plugin con pines "Clave", SIN ventana: monta PluginScreen fuera del escritorio y
// guarda PNG con createComponentSnapshot. No roba el primer plano, no manda entrada al sistema ni abre dispositivos.
// No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-keyparams-capture <directorio-de-salida>

#include "backlinedsp/ui/PluginScreen.h"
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

struct Rig
{
    Rig(Density d, std::uint32_t plugin)
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                  error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        screen = std::make_unique<PluginScreen>(*engine);
        screen->setStyle(Theme(ThemeMode::Dark), d);
        screen->setSize(1280, d == Density::Touch ? 900 : 800);
        screen->setLibraryPrefs(&prefs);
        screen->showPlugin(PluginId{plugin});
    }
    LibraryPrefs prefs; // en memoria: no escribe nada en el disco del usuario
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<PluginScreen> screen;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-keyparams-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    for (const auto d : {Density::Normal, Density::Touch})
    {
        const juce::String dn = densityName(d);
        {
            // Heuristica: Clave arriba con las 5 estrellas llenas, sin boton de restablecer
            Rig r(d, 3);
            save(*r.screen, out.getChildFile("05-clave-heuristica-" + dn + ".png"));
        }
        {
            // Perfil del usuario: fijados Ataque y Modo, quitado Entrada; aparece «Restablecer claves»
            Rig r(d, 3);
            r.screen->toggleKeyParam(ParamId{1005});
            r.screen->toggleKeyParam(ParamId{1006});
            r.screen->toggleKeyParam(ParamId{1000});
            save(*r.screen, out.getChildFile("05-clave-usuario-" + dn + ".png"));
        }
        {
            // Tope de 8: el noveno expulsa al mas antiguo y la franja de estado lo cuenta
            Rig r(d, 3);
            for (const std::uint32_t id : {1005u, 1006u, 1007u, 1009u})
                r.screen->toggleKeyParam(ParamId{id});
            save(*r.screen, out.getChildFile("05-clave-tope-" + dn + ".png"));
        }
    }
    {
        // Un plugin con muchas bandas (32 parametros): la seccion Clave resume lo importante
        Rig r(Density::Normal, 2);
        save(*r.screen, out.getChildFile("05-clave-plugin-grande-normal.png"));
    }
    return 0;
}
