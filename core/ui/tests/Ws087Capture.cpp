// WS-087: capturas sin ventana real de las carpetas de escaneo (Ajustes > Plugins y la barra de escaneo de la
// biblioteca). AppShell sobre el motor simulado y una biblioteca de mentira; carpetas temporales propias; el diálogo
// nativo de carpeta no se abre nunca (ruta inyectada). Guarda PNG con createComponentSnapshot: no roba el primer plano,
// no abre dispositivos ni simula entrada. No forma parte de ctest; se lanza a mano:
//
//   backlinedsp-ws087-capture <directorio-de-salida>
//
// Genera `05-carpetas-<estado>-<normal|touch>.png` (vacío, con carpetas, tras añadir, SHOW) y
// `05-biblioteca-carpetas-<normal|touch>.png`.

#include "Ws087Support.h"

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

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

const char* densityTag(Density d)
{
    return d == Density::Touch ? "touch" : "normal";
}

struct Session
{
    ws087::TempDir tmp;
    std::unique_ptr<MockEngine> engine;
    ws087::StubLibrary library;
    std::unique_ptr<AppShell> shell;
    std::string diskD, diskNas, diskUsb;

    /// `withFolders`: un perfil con tres carpetas guardadas, una de ellas desconectada.
    Session(Density density, bool withFolders)
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
        {
            std::cerr << "no se pudo cargar el fixture: " << error << "\n";
            return;
        }
        diskD = tmp.folder("D/Plugins VST3");
        diskNas = tmp.folder("NAS/Audio/Plugins");
        diskUsb = tmp.folder("USB-Estudio/Plugins");
        if (withFolders)
        {
            {
                LibraryPrefs prefs(tmp.path / "datos");
                prefs.addScanFolder(diskD);
                prefs.addScanFolder(diskNas);
                prefs.addScanFolder(diskUsb);
            }
            std::error_code ignored;
            std::filesystem::remove_all(diskUsb, ignored); // el disco USB no está enchufado
            for (int i = 0; i < 12; ++i)
                library.addPlugin(diskD + "/Fabricante", "Plugin D " + std::to_string(i), PluginFormatId::Vst3);
            for (int i = 0; i < 3; ++i)
                library.addPlugin(diskD, "Clap D " + std::to_string(i), PluginFormatId::Clap);
            library.addPlugin(diskNas, "Reverb NAS", PluginFormatId::Vst3);
        }
        AppShellOptions options;
        options.density = density;
        options.animate = false;
        options.autoRefresh = false;
        shell = std::make_unique<AppShell>(*engine, options);
        const bool touch = density == Density::Touch;
        shell->setSize(touch ? 1024 : 1280, touch ? 768 : 760);
        shell->rack().setPluginLibrary(&library, tmp.path / "datos");
        shell->refresh(0);
    }
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws087-capture <directorio-de-salida>\n";
        return 2;
    }
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile(argv[1]);

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const juce::String tag = densityTag(density);

        { // Sin carpetas añadidas todavía.
            Session s(density, false);
            if (!s.shell)
                return 1;
            s.shell->openSettings(SettingsSection::Plugins);
            s.shell->refresh(1000);
            save(*s.shell, out.getChildFile("05-carpetas-vacio-" + tag + ".png"));
        }
        { // Con tres carpetas: una con plugins, otra con uno y un disco desconectado en ámbar.
            Session s(density, true);
            if (!s.shell)
                return 1;
            s.shell->openSettings(SettingsSection::Plugins);
            s.shell->refresh(1000);
            save(*s.shell, out.getChildFile("05-carpetas-lista-" + tag + ".png"));
            s.shell->settings().scrollToEnd();
            save(*s.shell, out.getChildFile("05-carpetas-lista-final-" + tag + ".png"));

            // Tras añadir una carpeta (ruta inyectada): mensaje y "Escanear ahora" destacado.
            s.shell->settings().onPickFolder =
                [dir = s.tmp.folder("E/Mas plugins")](std::function<void(const std::string&)> chosen) { chosen(dir); };
            s.shell->settings().addFolderButton()->onClick();
            s.shell->refresh(1100);
            s.shell->settings().scrollToEnd();
            save(*s.shell, out.getChildFile("05-carpetas-anadida-" + tag + ".png"));
            // "Escanear ahora" lleva las carpetas válidas (la desconectada no).
            s.shell->settings().scanNowButton()->onClick();
            std::cout << "extraPaths del escaneo (" << s.library.extraAtScan.size() << "):";
            for (const auto& p : s.library.extraAtScan)
                std::cout << " " << p;
            std::cout << "\n";
        }
        { // Modo SHOW: sólo lectura.
            Session s(density, true);
            if (!s.shell)
                return 1;
            s.engine->setShowMode(true);
            s.shell->refresh(500);
            s.shell->openSettings(SettingsSection::Plugins);
            s.shell->refresh(1000);
            save(*s.shell, out.getChildFile("05-carpetas-show-" + tag + ".png"));
        }
        { // Biblioteca: botón "Carpetas…" en la barra de escaneo.
            Session s(density, true);
            if (!s.shell)
                return 1;
            s.shell->rack().showPlugins(true);
            s.shell->refresh(1000);
            save(*s.shell, out.getChildFile("05-biblioteca-carpetas-" + tag + ".png"));
        }
    }
    return 0;
}
