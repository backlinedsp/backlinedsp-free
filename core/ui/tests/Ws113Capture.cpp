// WS-113: capturas del panel de edición v3 SIN ventana: monta PluginScreen, RackView y AppShell fuera del escritorio
// sobre el motor simulado y guarda PNG con createComponentSnapshot. No roba el primer plano, no abre dispositivos ni
// ventanas de editor reales y no simula entrada. Las ventanas nativas del motor no salen en estas capturas: el hueco se
// marca con una leyenda. El flujo con el motor real y el plugin real (con la ventana compuesta en el hueco) lo hace
// `ws113 real` con WS_113_OUT. No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws113-capture <directorio-de-salida>
// Estados (cada uno en Normal y Táctil, oscuro y claro):
//   05-panel-pestanas       el panel: barra, franja de pestañas con el selector de canal y el hueco
//   05-respaldo-sin-editor  plugin sin editor propio: la lista genérica es la vista y un chip lo dice
//   05-respaldo-rechazo     el motor rechazó el editor: la lista, el aviso y «Editor» para reintentar
//   05-hoja-parametros      la hoja «Parámetros» sobre el editor
//   05-ajuste-escalado      el editor no cabe y el motor lo escala (la barra sólo lleva «Flotante»; WS-239)
//   05-ajuste-desplazable   el editor no cabe ni escalado: se desplaza
//   05-flotante-marcador    el plugin está en su ventana flotante: marcador, «Traer al hueco» y «Cerrar todas»
//   05-rack-indicador       el Rack con el indicador «ventana abierta» en la tarjeta
//   05-biblioteca-seguir    el cajón de la biblioteca con «Añadir y seguir»
//   05-pestanas-muchas      una cadena larga: las pestañas se estrechan y se desplazan

#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
void saveImage(const juce::Image& image, const juce::File& file)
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

void save(juce::Component& c, const juce::File& file)
{
    saveImage(c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f), file);
}

/// La captura de la pantalla con una leyenda en el hueco (la ventana nativa del motor no sale en un snapshot).
void saveWithLegend(PluginScreen& screen, const juce::File& file, const juce::String& legend)
{
    auto image = screen.createComponentSnapshot(screen.getLocalBounds(), true, 1.0f);
    if (screen.editorBodyActive() && !screen.bodyBounds().isEmpty())
    {
        juce::Graphics g(image);
        g.setColour(juce::Colours::white.withAlpha(0.38f));
        g.setFont(15.0f);
        g.drawFittedText(legend, screen.bodyBounds().reduced(24), juce::Justification::centred, 3);
    }
    saveImage(image, file);
}

std::unique_ptr<MockEngine> loadMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    engine->setHasEditor(PluginId{4}, true);
    return engine;
}

struct Rig
{
    Rig(Density d, ThemeMode mode, std::uint32_t plugin, int width, int height)
        : engine(loadMock()), screen(std::make_unique<PluginScreen>(*engine)), floats(*engine)
    {
        floats.setAreasOverride({{0, 0, 1920, 1040}});
        floats.setDisplayOverride(0);
        screen->setStyle(Theme(mode), d);
        screen->setSize(width, height);
        screen->setLibraryPrefs(&prefs);
        screen->setFloatingEditors(&floats);
        floats.onChanged = [this] { screen->floatingChanged(); };
        engine->setListener(
            [this](const RackChange&)
            {
                screen->refresh();
                floats.refresh();
            });
        start = plugin;
    }
    void enter()
    {
        screen->showPlugin(PluginId{start});
    }
    LibraryPrefs prefs; // en memoria: no escribe nada en el disco del usuario
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<PluginScreen> screen;
    FloatingEditors floats;
    std::uint32_t start = 3;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws113-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const juce::String legend = juce::String::fromUTF8("Aquí va la ventana nativa del editor (la pone el motor)");
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
        for (const auto d : {Density::Normal, Density::Touch})
        {
            const juce::String tag = juce::String(mode == ThemeMode::Dark ? "oscuro" : "claro") + "-" + densityName(d);
            const int h = d == Density::Touch ? 900 : 760;
            {
                Rig r(d, mode, 3, 1280, h);
                r.enter();
                saveWithLegend(*r.screen, out.getChildFile("05-panel-pestanas-" + tag + ".png"), legend);
            }
            {
                // Un plugin sin editor propio: la lista genérica es la vista y el chip lo dice
                Rig r(d, mode, 2, 1280, h);
                r.engine->setHasEditor(PluginId{2}, false);
                r.enter();
                save(*r.screen, out.getChildFile("05-respaldo-sin-editor-" + tag + ".png"));
            }
            {
                // El motor rechazó el editor: la lista, el aviso y «Editor» para reintentar
                Rig r(d, mode, 3, 1280, h);
                r.engine->setRejectEditorOpen(PluginId{3}, "El plugin no respondió al abrir su interfaz");
                r.enter();
                save(*r.screen, out.getChildFile("05-respaldo-rechazo-" + tag + ".png"));
            }
            {
                // La hoja «Parámetros» sobre el editor
                Rig r(d, mode, 3, 1280, h);
                r.enter();
                r.screen->openParamsSheet();
                save(*r.screen, out.getChildFile("05-hoja-parametros-" + tag + ".png"));
            }
            {
                // El editor no cabe a su tamaño y el motor lo escala
                Rig r(d, mode, 3, 1280, h);
                r.engine->setEditorNaturalSize(PluginId{3}, 1600, 1000);
                r.enter();
                saveWithLegend(*r.screen, out.getChildFile("05-ajuste-escalado-" + tag + ".png"), legend);
            }
            {
                // Ni escalado cabe: el motor lo recorta con desplazamiento
                Rig r(d, mode, 3, 1280, h);
                r.engine->setEditorNaturalSize(PluginId{3}, 3000, 2000);
                r.enter();
                saveWithLegend(*r.screen, out.getChildFile("05-ajuste-desplazable-" + tag + ".png"), legend);
            }
            {
                // El plugin está en una ventana flotante: marcador, «Traer al hueco» y «Cerrar todas»
                Rig r(d, mode, 3, 1280, h);
                r.engine->setEditorNaturalSize(PluginId{3}, 900, 600);
                r.enter();
                r.screen->floatEditor(true);
                r.screen->tabsBar().tab(1)->activate();
                r.screen->floatEditor(true);
                r.screen->tabsBar().tab(0)->activate();
                save(*r.screen, out.getChildFile("05-flotante-marcador-" + tag + ".png"));
            }
            {
                // Una cadena larga: las pestañas se estrechan y se desplazan para dejar entera la activa
                Rig r(d, mode, 3, 1280, h);
                const auto channel = r.engine->state().channels[1].id;
                for (int i = 0; i < 7; ++i)
                    r.engine->addPlugin(channel, "Plugin nuevo");
                r.enter();
                r.screen->tabsBar().tab(r.screen->tabsBar().tabCount() - 1)->activate();
                saveWithLegend(*r.screen, out.getChildFile("05-pestanas-muchas-" + tag + ".png"), legend);
            }
            {
                // El Rack con el indicador «ventana abierta» en la tarjeta
                auto engine = loadMock();
                RackViewOptions options;
                options.density = d;
                options.theme = mode;
                options.animate = false;
                RackView rack(*engine, options);
                rack.setPluginLibrary(engine.get());
                rack.setSize(1366, d == Density::Touch ? 900 : 780);
                rack.floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
                rack.floatingEditors().setDisplayOverride(0);
                engine->setEditorNaturalSize(PluginId{3}, 900, 600);
                rack.runAction("plugin:pl3");
                rack.runAction("plugin:float");
                rack.runAction("plugin:close");
                save(rack, out.getChildFile("05-rack-indicador-" + tag + ".png"));
            }
            {
                // El cajón de la biblioteca en modo elegir con «Añadir y seguir»
                auto engine = loadMock();
                RackViewOptions options;
                options.density = d;
                options.theme = mode;
                options.animate = false;
                RackView rack(*engine, options);
                rack.setPluginLibrary(engine.get());
                rack.setSize(1366, d == Density::Touch ? 900 : 780);
                const auto channel = engine->state().channels[1].id;
                rack.showPlugins(true, PluginLibraryView::PickTarget{
                                           channel, static_cast<int>(engine->state().channels[1].slots.size())});
                rack.runAction("plugins:select:3");
                save(rack, out.getChildFile("05-biblioteca-seguir-" + tag + ".png"));
            }
        }
    return 0;
}
