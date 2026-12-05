// WS-179 (b): capturas SIN ventana de las dos cosas visibles de la parte de escritorio de «PÁNICO funciona siempre»:
//  - una ventana flotante de editor que el usuario dejó sobre PÁNICO se aparta y la franja de modos avisa (se dibuja la
//    posición anterior en rojo y la nueva en verde sobre la imagen de la ventana principal);
//  - la ayuda de PÁNICO, que ya dice cuándo llega el atajo y cuándo no.
// Todo se pinta en una imagen: ninguna ventana de escritorio, sin dispositivos y sin entrada simulada. Uso:
// backlinedsp-ws179b-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
juce::Image snapshot(juce::Component& c)
{
    return c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
}

void savePng(const juce::Image& image, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << "\n";
}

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

struct Rig
{
    explicit Rig(Density d, int width = 1366)
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        for (const std::uint32_t id : {3u, 4u, 2u})
            engine->setHasEditor(PluginId{id}, true);
        AppShellOptions o;
        o.density = d;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(width, 820);
        shell->setTextFocusProbe([] { return false; });
        shell->rack().floatingEditors().setAreasOverride({{0, 0, 1920, 1040}}); // nunca el escritorio real
        shell->rack().floatingEditors().setDisplayOverride(0);
        shell->setVisible(true); // sin ventana: sólo la marca
        shell->refresh(now);
    }
    void tick()
    {
        now += 100;
        shell->refresh(now);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

void outline(juce::Graphics& g, juce::Rectangle<int> r, juce::Colour colour, const juce::String& label, bool dashed)
{
    g.setColour(colour.withAlpha(0.18f));
    g.fillRect(r);
    g.setColour(colour);
    if (dashed)
    {
        const float dashes[] = {8.0f, 5.0f};
        juce::Path p;
        p.addRectangle(r.toFloat());
        juce::PathStrokeType stroke(3.0f);
        juce::Path dashedPath;
        stroke.createDashedStroke(dashedPath, p, dashes, 2);
        g.fillPath(dashedPath);
    }
    else
        g.drawRect(r, 3);
    g.setFont(juce::FontOptions(16.0f, juce::Font::bold));
    const auto textBox = juce::Rectangle<int>(r.getX() + 8, r.getBottom() - 30, r.getWidth() - 16, 24);
    g.setColour(juce::Colours::black.withAlpha(0.65f));
    g.fillRect(textBox);
    g.setColour(colour.brighter(0.3f));
    g.drawText(label, textBox, juce::Justification::centredLeft);
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws179b-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const juce::String tag = density == Density::Touch ? "tactil" : "normal";

        // 1. Una flotante abierta y arrastrada sobre PÁNICO y SHOW: se aparta y el aviso sale en la franja de modos
        {
            Rig rig(density);
            auto& floats = rig.shell->rack().floatingEditors();
            rig.engine->setEditorNaturalSize(PluginId{4}, 480, 352, true, false);
            floats.open(PluginId{4}, false);
            const auto first = rig.engine->pluginDetail(PluginId{4}).placement;
            (void)first;
            const auto& calls = rig.engine->editorCalls();
            rig.engine->simulateEditorMoved(PluginId{4}, calls.back().placement.x, calls.back().placement.y);
            floats.refresh(true);
            const auto zones = floats.currentZones();
            const auto panic = zones.front(); // PÁNICO es la primera zona (la barra la añade primero)
            // El usuario la arrastra hasta dejarla sobre SHOW y PÁNICO
            rig.engine->simulateEditorMoved(PluginId{4}, panic.getX() - 300, panic.getY() + 10);
            // `floats.refresh()` ya se ha disparado con el aviso de cambio de estado; la imagen sale tras la
            // recolocación
            const auto placement = rig.engine->pluginDetail(PluginId{4}).placement;
            const juce::Rectangle<int> now(placement.x, placement.y, placement.width, placement.height);
            const juce::Rectangle<int> before(panic.getX() - 300, panic.getY() + 10, placement.width, placement.height);
            rig.tick();
            auto image = snapshot(*rig.shell);
            {
                juce::Graphics g(image);
                outline(g, before, juce::Colour(0xffe5484d), juce::String::fromUTF8("antes: sobre SHOW y PÁNICO"),
                        true);
                outline(g, now, juce::Colour(0xff3fb950), juce::String::fromUTF8("ahora: recolocada, sin ocultarla"),
                        false);
            }
            savePng(image, out.getChildFile("01-flotante-recolocada-" + tag + ".png"));
        }

        // 2. La ayuda de PÁNICO (la burbuja sobre el botón): cuándo llega el atajo y cuándo no
        {
            Rig rig(density);
            auto* target = findHelp(*rig.shell, "topbar.panic");
            if (target == nullptr)
            {
                std::cerr << "No hay control con la ayuda topbar.panic\n";
                return 3;
            }
            rig.shell->helpLayer().showFor(target);
            rig.tick();
            savePng(snapshot(*rig.shell), out.getChildFile("02-ayuda-panico-" + tag + ".png"));
        }

        // 3. Sin sitio libre: la ventana se oculta y quedan el aviso fijo junto a PÁNICO y el ojo en rojo
        {
            Rig rig(density);
            auto& floats = rig.shell->rack().floatingEditors();
            juce::uint32 clock = 100000;
            floats.setClockForTests([&clock] { return clock; });
            rig.engine->setEditorNaturalSize(PluginId{4}, 1300, 200, true, false);
            floats.open(PluginId{4}, false);
            floats.setAreasOverride({{0, 0, 1366, 140}}); // pantalla donde no cabe fuera de la barra
            rig.engine->simulateEditorMoved(PluginId{4}, 30, 0);
            floats.refresh();
            clock += 300;
            floats.refresh();
            rig.tick();
            savePng(snapshot(*rig.shell), out.getChildFile("03-ventana-oculta-aviso-y-ojo-" + tag + ".png"));
        }

        // 4. El motor no oculta la ventana (la acepta y sigue a la vista): el aviso sale del hecho y sigue fijo
        {
            Rig rig(density);
            auto& floats = rig.shell->rack().floatingEditors();
            juce::uint32 clock = 100000;
            floats.setClockForTests([&clock] { return clock; });
            rig.engine->setEditorNaturalSize(PluginId{4}, 1300, 200, true, false);
            floats.open(PluginId{4}, false);
            floats.setAreasOverride({{0, 0, 1366, 140}});
            rig.engine->setIgnoreEditorHide(PluginId{4}, true);
            rig.engine->simulateEditorMoved(PluginId{4}, 30, 0);
            floats.refresh();
            clock += 300;
            floats.refresh();
            rig.tick();
            savePng(snapshot(*rig.shell), out.getChildFile("04-ventana-sobre-panico-aviso-y-ojo-" + tag + ".png"));
        }

        // 5. Con SHOW activo, en una ventana ancha (aviso en el título, sin tapar el nombre del show) y en una estrecha
        // (franja propia)
        for (const int width : {1366, 800})
        {
            Rig rig(density, width);
            (void)rig.engine->setShowMode(true);
            rig.engine->update(0.1);
            auto& floats = rig.shell->rack().floatingEditors();
            rig.engine->setEditorNaturalSize(PluginId{4}, 300, 200, true, false);
            floats.open(PluginId{4}, false);
            const auto zones = floats.currentZones();
            rig.engine->simulateEditorMoved(PluginId{4}, zones.front().getX() - 10, 0);
            floats.refresh();
            rig.tick();
            savePng(snapshot(*rig.shell),
                    out.getChildFile("05-show-" + juce::String(width) + "-aviso-" + tag + ".png"));
        }
    }

    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "componentes de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    return desktopBefore == desktopAfter ? 0 : 4;
}
