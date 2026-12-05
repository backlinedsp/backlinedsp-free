// WS-092: capturas de la pantalla de plugin con el editor por defecto SIN ventana: monta PluginScreen y AppShell fuera
// del escritorio sobre el motor simulado y guarda PNG con createComponentSnapshot. No roba el primer plano, no abre
// dispositivos ni ventanas de editor reales y no simula entrada. No forma parte de ctest; se lanza a mano. La captura
// con el editor real encima se hace a mano con el escritorio delante.
//
// Uso: backlinedsp-ws092-capture <directorio-de-salida>

#include "backlinedsp/ui/AppShell.h"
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

std::unique_ptr<MockEngine> loadMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    return engine;
}

struct Rig
{
    Rig(Density d, ThemeMode mode, std::uint32_t plugin, int width, int height, bool autoOpen,
        const char* reject = nullptr)
        : engine(loadMock())
    {
        if (reject != nullptr)
            engine->setRejectEditorOpen(PluginId{plugin}, reject);
        screen = std::make_unique<PluginScreen>(*engine);
        screen->setStyle(Theme(mode), d);
        screen->setSize(width, height);
        engine->setListener([this](const RackChange&) { screen->refresh(); });
        screen->setLibraryPrefs(&prefs);
        if (!autoOpen)
            engine->setHasEditor(PluginId{plugin}, false); // WS-113: sin preferencia; sin editor = la lista de respaldo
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
        std::cerr << "uso: backlinedsp-ws092-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
        for (const auto d : {Density::Normal, Density::Touch})
        {
            const juce::String tag = juce::String(mode == ThemeMode::Dark ? "oscuro" : "claro") + "-" + densityName(d);
            const int h = d == Density::Touch ? 960 : 860;
            {
                // Editor por defecto: el hueco bajo la barra queda libre para la ventana del motor
                Rig r(d, mode, 3, 1280, h, true);
                save(*r.screen, out.getChildFile("05-hueco-editor-" + tag + ".png"));
            }
            {
                // UI genérica como alternativa (preferencia apagada o «UI genérica»)
                Rig r(d, mode, 3, 1280, h, false);
                save(*r.screen, out.getChildFile("05-generica-alternativa-" + tag + ".png"));
            }
            {
                // El motor rechazó abrir el editor: genérica con aviso
                Rig r(d, mode, 3, 1280, h, true, "El plugin no respondió al abrir su interfaz");
                save(*r.screen, out.getChildFile("05-aviso-fallo-" + tag + ".png"));
            }
            {
                // Plugin sin editor propio: sólo la genérica, sin aviso de error
                Rig r(d, mode, 4, 1280, h, true);
                save(*r.screen, out.getChildFile("05-sin-editor-" + tag + ".png"));
            }
            {
                // Ajustes › Apariencia con la preferencia nueva
                auto engine = loadMock();
                AppShellOptions options;
                options.density = d;
                options.theme = mode;
                options.animate = false;
                options.autoRefresh = false;
                AppShell shell(*engine, options);
                shell.setSize(1280, h);
                SettingsInfo info;
                info.dataDir = "C:/Users/tecnico/AppData/Local/BacklineDSP";
                info.appVersion = "0.10.0";
                info.engineVersion = "0.10.0";
                shell.setSettingsInfo(info);
                shell.refresh(0);
                shell.openSettings(SettingsSection::Appearance);
                shell.refresh(1000);
                save(shell, out.getChildFile("05-ajustes-apariencia-" + tag + ".png"));
            }
        }
    return 0;
}
