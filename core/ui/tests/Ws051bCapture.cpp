// WS-051 (b): capturas sin ventana real del botón "Exportar informe de diagnóstico" en I/O y en Ajustes (AppShell sobre
// el motor simulado). Guarda PNG con createComponentSnapshot: no roba el primer plano, no abre dispositivos, no abre el
// explorador (la acción de "Abrir carpeta" no se conecta y nunca se pulsa), no abre ningún diálogo de archivos y no
// simula entrada. No forma parte de ctest; se lanza a mano:
//
//   backlinedsp-ws051b-capture <directorio-de-salida>
//
// Genera `05-io-diagnostico-<normal|touch>-b.png`, `05-io-toast-<normal|touch>-b.png`,
// `05-ajustes-datos-<normal|touch>-b.png` (con el aviso y los botones, y el toast encima) y `05-fallo-normal-b.png`.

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

std::unique_ptr<MockEngine> loadMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
    return engine;
}

struct Session
{
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
};

Session open(Density density)
{
    Session s;
    s.engine = loadMock();
    if (!s.engine)
        return s;
    s.engine->setDiagnosticsFolder("C:/Users/tecnico/AppData/Local/BacklineDSP/diagnostics");
    AppShellOptions options;
    options.density = density;
    options.theme = ThemeMode::Dark;
    options.animate = false;
    options.autoRefresh = false;
    s.shell = std::make_unique<AppShell>(*s.engine, options);
    const bool touch = density == Density::Touch;
    s.shell->setSize(touch ? 1024 : 1280, touch ? 768 : 760);
    SettingsInfo info;
    info.dataDir = "C:/Users/tecnico/AppData/Local/BacklineDSP";
    info.appVersion = "0.1.0";
    info.engineVersion = "0.1.0";
    info.noticesPath = "C:/Program Files/BacklineDSP/THIRD_PARTY_NOTICES.md";
    s.shell->setSettingsInfo(info);
    s.shell->refresh(0);
    // Ni "Abrir carpeta" ni "Guardar como…" están conectados: aquí nada abre el explorador ni un diálogo.
    return s;
}

const char* tag(Density d)
{
    return d == Density::Touch ? "touch" : "normal";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws051b-capture <directorio-de-salida>\n";
        return 2;
    }
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile(argv[1]);

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const auto name = [&](const char* base) { return juce::String("05-") + base + "-" + tag(density) + "-b.png"; };

        // I/O: sección Diagnóstico, antes y después de exportar.
        {
            auto s = open(density);
            if (!s.shell)
                return 1;
            s.shell->rack().runAction("view:io");
            auto* io = s.shell->rack().ioView();
            if (io == nullptr)
                return 1;
            s.shell->refresh(1000);
            io->scrollLeftTo(io->leftContentHeight());
            save(*s.shell, out.getChildFile(name("io-diagnostico")));

            io->exportButton().onClick();
            s.shell->refresh(1100);
            save(*s.shell, out.getChildFile(name("io-toast")));
        }
        // Ajustes › Datos y sesión, con el informe ya exportado.
        {
            auto s = open(density);
            if (!s.shell)
                return 1;
            s.shell->openSettings(SettingsSection::Data);
            s.shell->refresh(1000);
            s.shell->settings().scrollToEnd();
            save(*s.shell, out.getChildFile(name("ajustes-datos-previo")));
            s.shell->settings().exportButton()->onClick();
            s.shell->refresh(1100);
            save(*s.shell, out.getChildFile(name("ajustes-datos")));
        }
    }
    // Un fallo del motor: aviso de error, sin botón de carpeta.
    {
        auto s = open(Density::Normal);
        if (!s.shell)
            return 1;
        s.shell->openSettings(SettingsSection::Data);
        s.engine->failNextDiagnostics("El disco está lleno (session.io)");
        s.shell->refresh(1000);
        s.shell->settings().scrollToEnd();
        s.shell->settings().exportButton()->onClick();
        s.shell->refresh(1100);
        save(*s.shell, out.getChildFile("05-fallo-normal-b.png"));
    }
    return 0;
}
