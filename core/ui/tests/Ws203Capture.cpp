// WS-203: capturas SIN ventana de la Cadena con «+ Rama en paralelo» / «+ Plugin detrás» y sin botón «Suma»: la barra,
// el menú del plugin, la biblioteca abierta desde la rama, el canal con dos ramas unidas por ⊕ (con la etiqueta de
// retardo del PDC fuera del texto de los nodos), el menú de la unión y el menú atenuado con SHOW. La vista se pinta en
// una imagen: no se crea ninguna ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna entrada.
// Uso: backlinedsp-ws203-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "backlinedsp/ui/ChainView.h"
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
    explicit Rig(Density d)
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
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(d == Density::Touch ? 1280 : 1366, d == Density::Touch ? 800 : 768);
        rack->setVisible(true); // sin ventana: sólo la marca
        rack->showMode(Mode::Chain);
        chain = rack->chainView();
        channel = engine->state().channels[0].id;
        chain->setChannel(channel);
        plugins = engine->state().channels[0].slots;
    }

    NodeId node(std::size_t slot) const
    {
        return makeNodeId(NodeSpace::Plugin, plugins[slot].id.value);
    }
    /// Elige la tarjeta `row` de la biblioteca abierta y «Elegir».
    void pick(int row)
    {
        rack->pluginsView()->selectRow(row);
        rack->pluginsView()->chooseSelected(false);
    }

    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChainView* chain = nullptr;
    ChannelId channel;
    std::vector<SlotView> plugins;
};

void describe(const Rig& rig, const char* title)
{
    std::cout << title << ": " << rig.chain->state().nodes.size() << " nodos, " << rig.chain->state().edges.size()
              << " cables\n";
    for (const auto& n : rig.chain->state().nodes)
        std::cout << "  nodo [" << n.label << "]\n";
    for (std::size_t i = 0; i < rig.chain->state().edges.size(); ++i)
        if (!rig.chain->canvas().edgeLabelRect(i).isEmpty())
            std::cout << "  etiqueta de cable " << i << " en "
                      << rig.chain->canvas().edgeLabelRect(i).toString().toStdString() << "\n";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws203-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    int failures = 0;

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const juce::String tag = density == Density::Touch ? "tactil" : "normal";
        const auto file = [&](const char* name) { return out.getChildFile(juce::String(name) + "-" + tag + ".png"); };
        std::cout << "== " << tag << "\n";
        Rig rig(density);
        if (rig.plugins.size() < 2)
        {
            ++failures;
            continue;
        }
        // 30: la barra sin «Suma» (canal lineal, el primer plugin seleccionado)
        rig.chain->selectNode(rig.node(0));
        describe(rig, "lineal");
        save(*rig.rack, file("30-barra-sin-suma"));

        // 31: el menú del plugin con «+ Rama en paralelo» y «+ Plugin detrás»
        rig.chain->openMenu(rig.node(0));
        save(*rig.rack, file("31-menu-plugin"));

        // 32: «+ Rama en paralelo» abre la biblioteca (el motor colocará el plugin al elegirlo)
        if (!rig.chain->chooseEntry("parallel-with") || !rig.rack->pluginsVisible())
        {
            ++failures;
            continue;
        }
        save(*rig.rack, file("32-biblioteca-rama"));

        // 33: «Elegir»: dos ramas unidas por ⊕ y el plugin nuevo seleccionado
        rig.pick(0);
        describe(rig, "dos ramas");
        save(*rig.rack, file("33-dos-ramas"));
        // 33b: sin selección el panel lateral se cierra y se ve la unión ⊕ con sus dos ramas
        rig.chain->clearSelection();
        save(*rig.rack, file("33b-dos-ramas-sin-panel"));

        // 34: tres ramas, con la unión seleccionada
        rig.chain->openMenu(rig.node(0));
        if (rig.chain->chooseEntry("parallel-with"))
            rig.pick(1);
        NodeId join;
        for (const auto& n : rig.chain->state().nodes)
            if (n.kind == ChainNodeKind::Sum)
                join = n.id;
        if (join.value == 0)
        {
            ++failures;
            continue;
        }
        rig.chain->selectNode(join);
        describe(rig, "tres ramas");
        save(*rig.rack, file("34-tres-ramas-union"));

        // 35: el menú de la unión con dos o más ramas (sin «Quitar unión»)
        rig.chain->openMenu(join);
        bool removeOffered = false;
        for (const auto& e : rig.chain->overlayEntries())
            removeOffered = removeOffered || e.id == "remove-sum";
        std::cout << "menu de la union con 3 ramas, 'Quitar union': " << (removeOffered ? "SI (fallo)" : "no") << "\n";
        failures += removeOffered ? 1 : 0;
        save(*rig.rack, file("35-menu-union"));
        rig.chain->closeOverlay();

        // 36: con SHOW el menú del plugin atenúa las dos entradas nuevas
        rig.engine->setShowMode(true);
        rig.chain->refresh();
        rig.chain->openMenu(rig.node(1));
        save(*rig.rack, file("36-menu-show"));
        rig.chain->closeOverlay();
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
