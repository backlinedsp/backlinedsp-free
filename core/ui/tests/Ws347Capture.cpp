// WS-347: capturas SIN ventana de los textos que hoy crea la interfaz o que salían en español con la interfaz en
// inglés: «Canal N» / «Grupo N» al crearlos, «Plugin nuevo» (añadir sin biblioteca), la sesión nueva sin título, la
// línea sobre la Pro de Ajustes, la dirección OSC de ejemplo de Mapping y el aviso de un editor que no abre (decidido
// por el código del motor). Con `BACKLINEDSP_TEST_LANG=en` salen en inglés; sin la variable, en español como siempre.
// Sobre MockEngine; la vista se pinta en una imagen: no se crea ninguna ventana de escritorio, no se abre ningún
// dispositivo y no se simula ninguna entrada. Uso: backlinedsp-ws347-capture <directorio-de-salida>. No es un test: se
// lanza a mano.

#include "CaptureLanguage.h"
#include "CaptureSession.h"
#include "CaptureSource.h" // WS-333: parámetros y controlador de ejemplo en inglés
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/ChannelsView.h"
#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/Theme.h"
#include "backlinedsp/ui/rack/MappingLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>
#include <memory>
#include <string>

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
int failures = 0;

void check(bool ok, const std::string& what)
{
    std::cout << (ok ? "  [ok] " : "  [FALLO] ") << what << "\n";
    if (!ok)
        ++failures;
}

void savePng(juce::Component& c, const juce::File& file)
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
        if (!backlinedsp::ui::capture_lang::loadMockEngine(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo,
                                                           EditionLimits::unlimited(), engine, error))
        {
            std::cerr << "no se pudo cargar el fixture: " << error << "\n";
            std::exit(1);
        }
        AppShellOptions options;
        options.density = d;
        options.theme = ThemeMode::Dark;
        options.animate = false;
        options.autoRefresh = false;
        holder = std::make_unique<backlinedsp::ui::capture_lang::CaptureSourceHolder>(*engine);
        shell = std::make_unique<AppShell>(holder->get(), options);
        shell->setSize(1366, 800);
        shell->setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
        SettingsInfo info;
        info.dataDir = "C:/Users/example/AppData/Local/BacklineDSP";
        info.appVersion = "1.0.0-beta.31";
        info.engineVersion = "1.0.0-beta.31";
        // La línea que pasa la edición Free (`AppRootOptions::editionNoteKey`), traducida como lo hace AppRoot.
        info.editionNote = backlinedsp::i18n::tr("app.edition.proNote");
        shell->setSettingsInfo(info);
        // Sin `setPluginLibrary`, «+ Plugin» añade un plugin de relleno (el camino de «Plugin nuevo»).
        tick();
    }
    void tick()
    {
        now += 100;
        shell->refresh(now);
    }
    void act(const juce::String& action)
    {
        const auto result = shell->rack().runAction(action);
        if (result != "ok")
            std::cout << "  accion '" << action << "' -> " << result << "\n";
        tick();
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<backlinedsp::ui::capture_lang::CaptureSourceHolder> holder;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws347-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    const auto lang = backlinedsp::ui::capture_lang::applyCaptureLanguage();
    std::cout << "idioma de captura: " << lang << "\n";
    FontRegistry::instance().ensureLoaded();
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string tag = density == Density::Touch ? "tactil" : "normal";
        const auto file = [&](const char* name) { return out.getChildFile(juce::String(name) + "-" + tag + ".png"); };
        std::cout << "== " << tag << "\n";

        // 01: Canales › «+ Canal»: el canal nuevo lleva «Channel N» / «Canal N».
        {
            Rig rig(density);
            rig.shell->rack().showChannels(true, ChannelsTab::Channels);
            rig.tick();
            const auto before = rig.engine->state().channels.size();
            rig.shell->rack().channelsView()->addChannelButton().onClick();
            rig.tick();
            const auto& channels = rig.engine->state().channels;
            check(channels.size() == before + 1, "01: se añadió un canal");
            if (channels.size() == before + 1)
                std::cout << "  canal nuevo: \"" << channels.back().name << "\"\n";
            savePng(*rig.shell, file("01-canal-nuevo"));
        }
        // 02: «+ Nuevo grupo…» del menú «Va a»: el panel propone «Group N» / «Grupo N».
        {
            Rig rig(density);
            rig.shell->rack().column(1)->routeRow().onClick();
            check(rig.shell->rack().routeMenuOpen(), "02: «Va a» abierto");
            check(rig.shell->rack().chooseRouteMenuEntry("group:new"), "02: «+ Nuevo grupo…»");
            auto* panel = rig.shell->rack().templateEntryPanel();
            check(panel != nullptr && panel->isOpen(), "02: panel del nombre abierto");
            if (panel != nullptr)
                std::cout << "  nombre propuesto: \"" << panel->name().toStdString() << "\"\n";
            savePng(*rig.shell, file("02-grupo-nuevo"));
        }
        // 03: «+ Plugin» de la Cadena sin biblioteca: el plugin de relleno se llama «New plugin» / «Plugin nuevo».
        {
            Rig rig(density);
            const auto channel = rig.engine->state().channels.at(0).id;
            rig.shell->rack().showChain(true, channel);
            rig.tick();
            const auto before = rig.engine->state().channels.at(0).slots.size();
            rig.shell->rack().requestAddPluginFromChain(channel);
            rig.tick();
            const auto& slots = rig.engine->state().channels.at(0).slots;
            check(slots.size() == before + 1, "03: se añadió un plugin");
            if (slots.size() == before + 1)
                std::cout << "  plugin nuevo: \"" << slots.back().label << "\"\n";
            rig.shell->rack().showChain(false); // vuelta al Rack: la tarjeta nueva se ve en la tira
            rig.tick();
            savePng(*rig.shell, file("03-plugin-nuevo"));
        }
        // 04: sesión nueva sin título (el motor publica «Sin título» sin ruta; el cliente lo pone en su idioma).
        {
            Rig rig(density);
            check(rig.engine->newSession() == CommandResult::Ok, "04: sesión nueva");
            rig.tick();
            rig.tick();
            std::cout << "  nombre publicado por el motor: \"" << rig.engine->state().showName << "\"\n";
            savePng(*rig.shell, file("04-sesion-nueva-sin-titulo"));
        }
        // 05: Ajustes › Datos y sesión › Versiones: la línea sobre la Pro.
        {
            Rig rig(density);
            rig.shell->openSettings(SettingsSection::Data);
            rig.tick();
            savePng(*rig.shell, file("05-ajustes-nota-de-edicion"));
        }
        // 06: Mapping: la fila OSC con la dirección de ejemplo del parámetro.
        {
            Rig rig(density);
            rig.engine->simulateOscEnabled(true, 9000);
            rig.shell->rack().showMapping(true);
            rig.tick();
            rig.act("mapping:source:OSC"); // el filtro OSC: sólo las filas OSC (con la dirección de ejemplo)
            // La columna «Detalle» corta la dirección (ya la cortaba): se vuelca el texto de la fila.
            for (const auto& row : buildMappingRows(rig.engine->state()))
                if (row.kind == MappingRow::Kind::Osc)
                    std::cout << "  fila OSC: \"" << row.detail << "\" | \"" << row.target << "\"\n";
            savePng(*rig.shell, file("06-mapping-direccion-osc"));
        }
        // 07: el editor del plugin no abre: aviso decidido por el código del motor, sin mirar el idioma del texto. Como
        // en la captura de la pantalla del plugin (WS-032), con el RackView solo y la biblioteca simulada.
        {
            std::unique_ptr<MockEngine> engine;
            std::string error;
            check(backlinedsp::ui::capture_lang::loadMockEngine(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo,
                                                                EditionLimits::unlimited(), engine, error),
                  "07: fixture");
            RackViewOptions options;
            options.density = density;
            options.theme = ThemeMode::Dark;
            options.animate = false;
            backlinedsp::ui::capture_lang::CaptureSourceHolder holder(*engine);
            RackView rack(holder.get(), options);
            rack.setPluginLibrary(engine.get());
            rack.setSize(1280, density == Density::Touch ? 900 : 800);
            check(rack.runAction("plugin:pl3") == "ok", "07: pantalla del plugin");
            engine->closeEditor(PluginId{3}); // el editor se abre solo al entrar (WS-113): se parte de «sin ventana»
            const bool english = backlinedsp::i18n::language() == "en";
            engine->setEditorError(PluginId{3},
                                   english ? "Couldn't create the editor for plugin pl3"
                                           : "No se pudo crear el editor de pl3",
                                   "plugin.noEditor.createFailed");
            const auto detail = engine->pluginDetail(PluginId{3});
            std::cout << "  detalle: hasEditor=" << detail.hasEditor << " editorErrorCode=\"" << detail.editorErrorCode
                      << "\"\n";
            savePng(rack, file("07-editor-no-abre"));
        }
    }

    check(juce::Desktop::getInstance().getNumComponents() == desktopBefore, "no quedó ninguna ventana de escritorio");
    return failures == 0 ? 0 : 1;
}
