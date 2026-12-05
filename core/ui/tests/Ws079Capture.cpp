// WS-079: capturas de la pantalla de plugin v2 SIN ventana: monta PluginScreen fuera del escritorio y guarda PNG con
// createComponentSnapshot. No roba el primer plano, no manda entrada al sistema ni abre dispositivos. No forma parte de
// ctest; se lanza a mano.
//
// Uso: backlinedsp-ws079-capture <directorio-de-salida>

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
    Rig(Density d, ThemeMode mode, std::uint32_t plugin, int width, int height)
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                  error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        engine->setThumbnail(PluginId{plugin}, true);
        screen = std::make_unique<PluginScreen>(*engine);
        screen->setStyle(Theme(mode), d);
        screen->setSize(width, height);
        engine->setListener([this](const RackChange&) { screen->refresh(); });
        screen->setLibraryPrefs(&prefs);
        screen->showPlugin(PluginId{plugin});
    }
    void move(const std::string& name, float value)
    {
        for (const auto& p : engine->pluginDetail(screen->plugin()).params)
            if (p.name == name)
            {
                engine->paramGesture({screen->plugin(), p.id}, GesturePhase::Begin);
                engine->setParam({screen->plugin(), p.id}, value);
                engine->paramGesture({screen->plugin(), p.id}, GesturePhase::End);
            }
    }
    LibraryPrefs prefs; // en memoria: no escribe nada en el disco del usuario
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<PluginScreen> screen;
};

int sectionIndex(PluginScreen& screen, const juce::String& label)
{
    for (int i = 0; i < screen.paramList().sectionCount(); ++i)
        if (screen.paramList().sectionLabel(i) == label)
            return i;
    return -1;
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws079-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
        for (const auto d : {Density::Normal, Density::Touch})
        {
            const juce::String tag = juce::String(mode == ThemeMode::Dark ? "oscuro" : "claro") + "-" + densityName(d);
            const int h = d == Density::Touch ? 960 : 860;
            {
                // Clave en tarjetas, grupos plegados, cabecera con miniatura
                Rig r(d, mode, 3, 1280, h);
                save(*r.screen, out.getChildFile("05-clave-" + tag + ".png"));
            }
            {
                // Grupo abierto y estado B con diferencias
                Rig r(d, mode, 3, 1280, h);
                r.screen->paramList().toggleSection(sectionIndex(*r.screen, "Banda 1"));
                r.move("Entrada", 0.8f);
                r.screen->switchAb(AbSlot::B);
                r.move("Entrada", 0.25f);
                r.move("Banda 1|Ganancia", 0.9f);
                r.screen->refresh();
                save(*r.screen, out.getChildFile("05-ab-grupo-abierto-" + tag + ".png"));
            }
            {
                // Busqueda: despliega el grupo y resalta
                Rig r(d, mode, 2, 1280, h);
                r.screen->setSearch("ganancia");
                save(*r.screen, out.getChildFile("05-busqueda-" + tag + ".png"));
            }
            {
                // Escuchar sin plugin mantenido
                Rig r(d, mode, 3, 1280, h);
                r.screen->listenPress();
                save(*r.screen, out.getChildFile("05-escuchar-" + tag + ".png"));
                r.screen->listenRelease();
            }
        }
    {
        // Ancho estrecho: la rejilla de Clave baja a 2 columnas y las herramientas a dos filas
        Rig r(Density::Normal, ThemeMode::Dark, 3, 700, 860);
        save(*r.screen, out.getChildFile("05-estrecho-oscuro-normal.png"));
    }
    {
        // Sin perfil de claves (sin LibraryPrefs): solo grupos plegables, sin pines
        Rig r(Density::Normal, ThemeMode::Dark, 2, 1280, 860);
        r.screen->setLibraryPrefs(nullptr);
        r.screen->openAllGroups(false);
        save(*r.screen, out.getChildFile("05-sin-perfil-oscuro-normal.png"));
    }
    for (const auto scale : {TextScale::Large, TextScale::XLarge})
    {
        setCurrentTextScale(scale);
        Rig r(Density::Normal, ThemeMode::Dark, 3, 1280, 900);
        r.screen->toggleBypass();
        save(*r.screen, out.getChildFile(juce::String("05-texto-") +
                                         (scale == TextScale::Large ? "grande" : "muygrande") + "-oscuro-normal.png"));
    }
    setCurrentTextScale(TextScale::Normal);
    return 0;
}
