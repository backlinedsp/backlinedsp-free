// WS-083: capturas de las colecciones de plugins, de "Copiar cadena a…" y de las plantillas de canal SIN ventana: monta
// AppShell fuera del escritorio sobre el motor simulado y guarda PNG con createComponentSnapshot. No roba el primer
// plano, no abre dispositivos ni simula entrada, y trabaja en una carpeta temporal propia (ninguna ruta del usuario
// sale en las imágenes). No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws083-capture <directorio-de-salida>

#include "ChainTestSupport.h"
#include "Ws087Support.h"
#include "backlinedsp/ui/AppShell.h"

#include <iostream>

using namespace chain_test;

namespace
{
SessionModel demoSession()
{
    auto s = makeSession();
    s.name = "Directo sala A";
    s.channels[0].name = "Voz principal";
    s.channels[0].color = "#4C8DFF";
    s.channels[1].name = "Bajo DI";
    s.channels[1].color = "#3DDC84";
    s.channels[2].name = "Bus FX";
    s.channels[2].color = "#F59E42";
    s.channels[3].name = "Guitarra";
    s.channels[3].color = "#E06AA8";
    s.plugins[0].label = "EQ voz";
    s.plugins[1].label = "Din\xC3\xA1mica voz";
    s.plugins[2].label = "Comp bajo";
    s.plugins[3].label = "EQ bajo";
    s.plugins[4].label = "Reverb sala";
    return s;
}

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
    Rig(Density d, ThemeMode mode)
    {
        engine = std::make_unique<MockEngine>(demoSession(), EditionLimits::unlimited());
        AppShellOptions o;
        o.density = d;
        o.theme = mode;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(d == Density::Touch ? 1500 : 1400, d == Density::Touch ? 940 : 860);
        shell->rack().setPluginLibrary(engine.get(), tmp.path / "datos");
        shell->refresh(now);
        populate();
    }

    void tick()
    {
        now += 100;
        shell->refresh(now);
    }

    /// Tres colecciones (una con un plugin que ya no esta instalado) y dos plantillas guardadas desde el propio rack.
    void populate()
    {
        auto& rack = shell->rack();
        rack.showPlugins(true);
        auto* lib = rack.pluginsView();
        auto& prefs = *rack.libraryPrefs();
        std::string voz, gtr, directo;
        prefs.createCollection("Voz", &voz);
        prefs.createCollection("Guitarra", &gtr);
        prefs.createCollection("Mis favoritos de directo", &directo);
        const auto add = [&](const std::string& id, int row)
        {
            const auto* p = lib->rowPlugin(row);
            prefs.addToCollection(id, keyOf(p->ref), p->ref.name);
        };
        for (int row : {0, 1, 4, 7})
            add(voz, row);
        prefs.addToCollection(voz, PluginKey{PluginFormatId::Vst3, "desinstalado"}, "Reverb Plato Legacy");
        for (int row : {8, 9, 11})
            add(gtr, row);
        for (int row : {1, 17})
            add(directo, row);
        vozId = voz;
        lib->refresh();
        rack.showPlugins(false);

        rack.runAction("tplopen:ch1");
        rack.templateEntryPanel()->setName(juce::String::fromUTF8("Voz principal \xC2\xB7 base"));
        rack.templateEntryPanel()->setDescription(juce::String::fromUTF8("EQ y din\xC3\xA1mica para el cantante"));
        rack.templateEntryPanel()->submit();
        rack.runAction("tplopen:ch2");
        rack.templateEntryPanel()->setName("Bajo limpio");
        rack.templateEntryPanel()->submit();
    }

    ws087::TempDir tmp;
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
    std::string vozId;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws083-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile(name + ".png"); };

    struct Variant
    {
        Density d;
        ThemeMode mode;
        const char* tag;
    };
    const Variant variants[] = {{Density::Normal, ThemeMode::Dark, "normal-oscuro"},
                                {Density::Touch, ThemeMode::Dark, "tactil-oscuro"},
                                {Density::Normal, ThemeMode::Light, "normal-claro"},
                                {Density::Touch, ThemeMode::Light, "tactil-claro"}};
    for (const auto& v : variants)
    {
        const juce::String tag = v.tag;
        { // Cajon: chip «Colección ▾» con su menu abierto.
            Rig r(v.d, v.mode);
            auto& rack = r.shell->rack();
            rack.showPlugins(true);
            auto* lib = rack.pluginsView();
            lib->openCollectionMenu();
            save(*r.shell, file("05-coleccion-menu-" + tag));
        }
        { // Cajon: lista filtrada por «Voz», con el plugin no instalado en gris y su «Quitar».
            Rig r(v.d, v.mode);
            auto& rack = r.shell->rack();
            rack.showPlugins(true);
            auto* lib = rack.pluginsView();
            lib->selectCollection(r.vozId);
            save(*r.shell, file("05-coleccion-filtrada-" + tag));
        }
        { // Cajon: vista previa con «Colección…» y su selector.
            Rig r(v.d, v.mode);
            auto& rack = r.shell->rack();
            rack.showPlugins(true);
            auto* lib = rack.pluginsView();
            lib->selectRow(0);
            save(*r.shell, file("05-coleccion-vista-previa-" + tag));
            lib->openCollectionPicker();
            save(*r.shell, file("05-coleccion-selector-" + tag));
        }
        { // Cajon: segmento «Plantillas» con sus tarjetas y «Aplicar a: n · Canal».
            Rig r(v.d, v.mode);
            auto& rack = r.shell->rack();
            rack.showPlugins(true);
            auto* lib = rack.pluginsView();
            lib->showTab(PluginLibraryView::Tab::Templates);
            save(*r.shell, file("05-plantillas-cajon-" + tag));
        }
        { // Menu del canal con las acciones nuevas, destinos de «Copiar cadena a…» y la confirmacion.
            Rig r(v.d, v.mode);
            auto& rack = r.shell->rack();
            rack.runAction("chmenu:ch1");
            save(*r.shell, file("05-menu-canal-" + tag));
            rack.runAction("chpick:copy-chain");
            save(*r.shell, file("05-copiar-cadena-destinos-" + tag));
            rack.runAction("chpick:copy-to:ch2");
            save(*r.shell, file("05-copiar-cadena-confirmar-" + tag));
        }
        { // Guardar como plantilla (panel de nombre y descripcion).
            Rig r(v.d, v.mode);
            auto& rack = r.shell->rack();
            rack.runAction("chmenu:ch3");
            rack.runAction("chpick:save-template");
            rack.templateEntryPanel()->setName(juce::String::fromUTF8("Bus FX \xC2\xB7 reverb"));
            rack.templateEntryPanel()->setDescription("Reverb de sala para los coros");
            save(*r.shell, file("05-plantilla-guardar-" + tag));
        }
        { // Aplicar plantilla desde el menu del canal.
            Rig r(v.d, v.mode);
            auto& rack = r.shell->rack();
            rack.runAction("chmenu:ch4");
            rack.runAction("chpick:apply-template");
            save(*r.shell, file("05-plantilla-aplicar-" + tag));
        }
        { // Ajustes › Plugins: colecciones y plantillas.
            Rig r(v.d, v.mode);
            r.shell->openSettings(SettingsSection::Plugins);
            r.tick();
            auto& settings = r.shell->settings();
            r.tick();
            save(*r.shell, file("05-ajustes-plugins-inicio-" + tag));
            settings.scrollToEnd();
            r.tick();
            save(*r.shell, file("05-ajustes-plugins-final-" + tag));
        }
    }
    return 0;
}
