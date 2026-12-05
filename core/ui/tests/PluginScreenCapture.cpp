// WS-032 (a): capturas de la pantalla del plugin SIN ventana: monta RackView fuera del escritorio y guarda PNG con
// createComponentSnapshot. No roba el primer plano, no manda entrada al sistema y no abre ningun dispositivo de audio.
// No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-plugin-capture <directorio-de-salida>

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

struct Variant
{
    Density density;
    ThemeMode theme;
    juce::String name() const
    {
        return juce::String(densityName(density)) + "-" + (theme == ThemeMode::Dark ? "dark" : "light");
    }
};

const Variant kAll[] = {{Density::Normal, ThemeMode::Dark},
                        {Density::Touch, ThemeMode::Dark},
                        {Density::Normal, ThemeMode::Light},
                        {Density::Touch, ThemeMode::Light}};

struct Rig
{
    Rig(Density d, ThemeMode t)
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                  error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        RackViewOptions options;
        options.density = d;
        options.theme = t;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(1280, d == Density::Touch ? 900 : 800);
    }
    void act(const juce::String& action)
    {
        const auto result = rack->runAction(action);
        if (result != "ok")
            std::cout << "  accion '" << action << "' -> " << result << "\n";
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-plugin-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile(name + ".png"); };

    // 1. UI generica con muchos parametros (7 bandas) en las cuatro combinaciones, y desplazada.
    for (const auto& v : kAll)
    {
        Rig r(v.density, v.theme);
        r.act("plugin:pl2");
        r.act("plugin:set:1:0.8");
        save(*r.rack, file("05-plugin-generica-" + v.name()));
    }
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.act("plugin:pl2");
        r.act("plugin:scroll:700");
        save(*r.rack, file(juce::String("05-plugin-generica-scroll-") + densityName(d) + "-dark"));
    }

    // 2. Plugin sencillo con parametros por pasos, de dos valores y un medidor de solo lectura.
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.act("plugin:pl3");
        save(*r.rack, file(juce::String("05-plugin-sencillo-") + densityName(d) + "-dark"));
    }

    // 3. Edicion del valor en texto.
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.act("plugin:pl3");
        r.act("plugin:edit:2");
        save(*r.rack, file("05-plugin-texto-normal-dark"));
    }

    // 4. Editor nativo abierto: marcador y boton "UI generica" (y Fijar activo).
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.act("plugin:pl3");
        r.act("plugin:editor");
        save(*r.rack, file(juce::String("05-plugin-editor-abierto-") + densityName(d) + "-dark"));
    }
    {
        Rig r(Density::Normal, ThemeMode::Light);
        r.act("plugin:pl3");
        r.act("plugin:pin");
        r.act("plugin:editor");
        save(*r.rack, file("05-plugin-editor-fijado-normal-light"));
    }

    // 5. Sin editor propio: solo la UI generica y sin botones de editor.
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.act("plugin:pl4");
        save(*r.rack, file(juce::String("05-plugin-sin-editor-") + densityName(d) + "-dark"));
    }

    // 6. Modo SHOW: parametros operativos.
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.act("show:1");
        r.act("plugin:pl3");
        save(*r.rack, file("05-plugin-show-normal-dark"));
    }

    // 7. Extremos de navegacion: primer y ultimo slot, con la flecha atenuada.
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.act("plugin:pl1");
        save(*r.rack, file("05-plugin-extremo-inicio-normal-dark"));
        r.act("plugin:close");
        r.act("plugin:pl8");
        save(*r.rack, file("05-plugin-extremo-final-normal-dark"));
    }
    // Cruce de canal con la flecha derecha.
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.act("plugin:pl2");
        r.act("plugin:next");
        save(*r.rack, file("05-plugin-cruce-canal-normal-dark"));
    }

    // 8. Menu del slot sin "Unsupported": reemplazar y copiar (antes/despues).
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.act("menu:pl3");
        save(*r.rack, file(juce::String("05-plugin-menu-slot-") + densityName(d) + "-dark"));
    }
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        save(*r.rack, file("05-plugin-reemplazar-0-antes-normal-dark"));
        r.act("replace:pl3");
        r.act("plugins:select:2");
        save(*r.rack, file("05-plugin-reemplazar-1-biblioteca-normal-dark"));
        r.act("plugins:pick");
        save(*r.rack, file("05-plugin-reemplazar-2-despues-normal-dark"));
    }
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        save(*r.rack, file("05-plugin-copiar-0-antes-normal-dark"));
        r.act("copy:pl3:ch3:1");
        save(*r.rack, file("05-plugin-copiar-1-despues-normal-dark"));
    }
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.act("show:1");
        r.act("replace:pl3");
        save(*r.rack, file("05-plugin-reemplazar-show-bloqueado-normal-dark"));
    }
    // ---- WS-032 (b): ventana real del motor (sin ventana: el mock hace de motor)
    // --------------------------------------- b1. Editor abierto: el marcador cuenta dónde la puso el motor (pantalla,
    // tamaño y si está fijada).
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.act("plugin:pl3");
        r.act("plugin:editor");
        save(*r.rack, file(juce::String("05-plugin-editor-marcador-b-") + densityName(d) + "-dark"));
    }
    // b2. Fijado: el marcador lo dice y «Fijar» está activo.
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.act("plugin:pl3");
        r.act("plugin:pin");
        r.act("plugin:editor");
        save(*r.rack, file("05-plugin-editor-fijado-b-normal-dark"));
    }
    // b3. Vuelta a la UI generica con el editor oculto (el motor lo conserva en memoria).
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.act("plugin:pl3");
        r.act("plugin:editor");
        r.engine->hideEditor(PluginId{3});
        save(*r.rack, file("05-plugin-ui-generica-tras-ocultar-b-normal-dark"));
    }
    // b4. El motor rechazó abrir el editor: la UI generica sigue y un aviso cuenta por qué.
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.act("plugin:pl3");
        r.engine->setEditorError(PluginId{3}, "El plugin no respondió al abrir su interfaz");
        save(*r.rack, file(juce::String("05-plugin-editor-rechazado-b-") + densityName(d) + "-dark"));
    }
    // b5. Sin editor propio (CLAP sin GUI): lo dice la barra y no hay botones de editor.
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Light);
        r.act("plugin:pl4");
        save(*r.rack, file(juce::String("05-plugin-sin-editor-propio-b-") + densityName(d) + "-light"));
    }
    // b6. Pantalla I/O: el dispositivo elegido no abrió y el motor restauró el anterior.
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.engine->setIoLastError("Fallo al abrir 'Volt 2': el dispositivo está ocupado por otra aplicación");
        r.act("view:io");
        save(*r.rack, file(juce::String("05-io-dispositivo-restaurado-b-") + densityName(d) + "-dark"));
    }

    return 0;
}
