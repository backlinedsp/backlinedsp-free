// WS-155: capturas SIN ventana del ojo («ver en ventana flotante») en el Rack y en la Cadena, con un ojo abierto
// (ámbar) y otro cerrado. Todo es offscreen: RackView sobre MockEngine, sin ventanas de escritorio, sin abrir
// dispositivos, sin editores reales y sin simular entrada. Uso: backlinedsp-ws155-capture <directorio-de-salida>. No es
// un test: se lanza a mano.

#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>
#include <memory>
#include <string>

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
    explicit Rig(Density d, ThemeMode theme = ThemeMode::Dark, int width = 0, int height = 0)
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        engine->setHasEditor(PluginId{4}, false); // para enseñar también un ojo atenuado
        RackViewOptions options;
        options.density = d;
        options.theme = theme;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(width > 0 ? width : (d == Density::Touch ? 1920 : 1366),
                      height > 0 ? height : (d == Density::Touch ? 1080 : 768));
        rack->setVisible(true); // sin ventana: sólo la marca
        auto& floats = rack->floatingEditors();
        floats.setAreasOverride({{0, 0, 1920, 1040}}); // área virtual: nunca el escritorio real
        floats.setDisplayOverride(0);
        floats.setForegroundRequests(false);
        engine->update(0.1);
    }
    PluginCardView* card(PluginId id)
    {
        for (int i = 0; i < rack->columnCount(); ++i)
            if (auto* c = rack->column(i)->cards().cardFor(id))
                return c;
        return nullptr;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

/// El primer componente visible bajo `root` marcado con la ayuda `id`.
juce::Component* findHelp(juce::Component& root, const juce::String& id)
{
    for (auto* child : root.getChildren())
    {
        if (!child->isVisible())
            continue;
        if (help::idOf(*child) == id)
            return child;
        if (auto* found = findHelp(*child, id))
            return found;
    }
    return nullptr;
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws155-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    int failures = 0;

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string tag = density == Density::Touch ? "tactil" : "normal";
        {
            // Rack: ojos cerrados (reposo).
            Rig rig(density);
            rig.rack->showMode(Mode::Rack);
            save(*rig.rack, out.getChildFile("10-rack-ojos-cerrados-" + juce::String(tag) + ".png"));
            // Rack: el plugin 3 con su ventana flotante abierta (ojo ámbar); el 1 y el 5 cerrados; el 4, sin editor.
            rig.card(PluginId{3})->eyeButton().onClick();
            if (!rig.rack->floatingEditors().contains(PluginId{3}) || !rig.card(PluginId{3})->eyeButton().isToggled())
            {
                std::cerr << "FALLO: el ojo del plugin 3 no quedó abierto\n";
                ++failures;
            }
            save(*rig.rack, out.getChildFile("11-rack-ojo-abierto-" + juce::String(tag) + ".png"));
            // Varias ventanas a la vez.
            for (const auto id : {PluginId{1}, PluginId{5}})
                if (auto* c = rig.card(id))
                    c->eyeButton().onClick();
            std::cout << "ventanas flotantes abiertas: " << rig.rack->floatingCount() << "\n";
            save(*rig.rack, out.getChildFile("12-rack-varias-ventanas-" + juce::String(tag) + ".png"));
            // Ayuda del ojo (lo que enseña el modo «?»).
            if (auto* target = findHelp(*rig.rack, "plugin.eye"))
            {
                rig.rack->helpLayer().showFor(target);
                save(*rig.rack, out.getChildFile("13-rack-ayuda-ojo-" + juce::String(tag) + ".png"));
                rig.rack->helpLayer().hide();
            }
            if (auto* target = findHelp(*rig.rack, "plugin.eye-noeditor"))
            {
                rig.rack->helpLayer().showFor(target);
                save(*rig.rack, out.getChildFile("14-rack-ayuda-ojo-sin-editor-" + juce::String(tag) + ".png"));
                rig.rack->helpLayer().hide();
            }
            // «Cerrar todas»: los ojos vuelven a la normalidad.
            rig.rack->closeAllFloatingWindows();
            save(*rig.rack, out.getChildFile("15-rack-tras-cerrar-todas-" + juce::String(tag) + ".png"));
        }
        {
            // Cadena: un nodo con ojo abierto (ámbar) y otro cerrado.
            Rig rig(density);
            rig.rack->showMode(Mode::Chain);
            auto* chain = rig.rack->chainView();
            if (chain == nullptr)
            {
                std::cerr << "FALLO: no hay vista Cadena\n";
                return 3;
            }
            for (const auto& c : rig.engine->state().channels)
                for (const auto& s : c.slots)
                    if (s.id == PluginId{3})
                        chain->setChannel(c.id);
            save(*rig.rack, out.getChildFile("20-cadena-ojos-cerrados-" + juce::String(tag) + ".png"));
            const auto node = makeNodeId(NodeSpace::Plugin, 3);
            if (auto* eye = chain->canvas().eyeFor(node))
                eye->onClick();
            else
            {
                std::cerr << "FALLO: el nodo del plugin 3 no tiene ojo\n";
                ++failures;
            }
            if (!rig.rack->floatingEditors().contains(PluginId{3}))
                ++failures;
            save(*rig.rack, out.getChildFile("21-cadena-ojo-abierto-" + juce::String(tag) + ".png"));
            if (auto* target = findHelp(*rig.rack, "plugin.eye"))
            {
                rig.rack->helpLayer().showFor(target);
                save(*rig.rack, out.getChildFile("22-cadena-ayuda-ojo-" + juce::String(tag) + ".png"));
                rig.rack->helpLayer().hide();
            }
        }
    }
    {
        // Táctil a 1366 x 768: las tiras (202 px) no dejan sitio al ojo; mandan el nombre y el bypass y la tarjeta
        // conserva el indicador «ventana abierta» tras el nombre.
        Rig rig(Density::Touch, ThemeMode::Dark, 1366, 768);
        rig.rack->showMode(Mode::Rack);
        (void)rig.rack->toggleFloatingEditor(PluginId{3});
        save(*rig.rack, out.getChildFile("16-rack-tactil-1366-sin-ojo.png"));
    }
    {
        // Tema claro: el ámbar del ojo abierto se lee igual.
        Rig rig(Density::Normal, ThemeMode::Light);
        rig.rack->showMode(Mode::Rack);
        rig.card(PluginId{3})->eyeButton().onClick();
        save(*rig.rack, out.getChildFile("30-rack-ojo-abierto-claro.png"));
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    return failures == 0 && desktopAfter == desktopBefore ? 0 : 4;
}
