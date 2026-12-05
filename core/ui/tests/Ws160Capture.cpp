// WS-160: capturas SIN ventana de la ayuda en las capas de la ventana principal (Ajustes, paleta de comandos,
// emparejado del remoto, diálogo de cierre y franja de conexión), en Normal y en Táctil. La ayuda es un componente de
// la propia ventana: se pinta en una imagen, sin crear ninguna ventana de escritorio, sin abrir dispositivos y sin
// simular entrada. Uso: backlinedsp-ws160-capture <directorio-de-salida>. No es un test: se lanza a mano.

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

struct Rig
{
    explicit Rig(Density d, ThemeMode theme = ThemeMode::Dark)
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        AppShellOptions o;
        o.density = d;
        o.theme = theme;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(1366, 820);
        shell->setTextFocusProbe([] { return false; });
        SettingsInfo info;
        info.dataDir = "C:/Usuarios/tecnico/AppData/Local/BacklineDSP";
        info.appVersion = "0.10.0";
        info.engineVersion = "0.10.0";
        info.noticesPath = "C:/BacklineDSP/THIRD_PARTY_NOTICES.md";
        shell->setSettingsInfo(info);
        shell->setVisible(true); // sin ventana: sólo la marca
        shell->refresh(now);
    }
    void tick()
    {
        now += 100;
        shell->refresh(now);
    }
    /// Enseña la ayuda de `id` como si el dedo acabara de tocar el control en modo ayuda.
    void touch(const juce::String& id)
    {
        auto* target = findHelp(*shell, id);
        if (target == nullptr)
        {
            std::cerr << "No hay control con la ayuda " << id << "\n";
            std::exit(3);
        }
        shell->helpLayer().showFor(target);
    }
    /// Enseña la ayuda de `id` como en el modo «?», al pasar el ratón sobre el control.
    void hover(const juce::String& id)
    {
        auto* target = findHelp(*shell, id);
        if (target == nullptr)
        {
            std::cerr << "No hay control con la ayuda " << id << "\n";
            std::exit(3);
        }
        shell->helpLayer().showFor(target);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

CloseView closeView()
{
    CloseView v;
    v.confirm = true;
    v.kind = NoticeKind::Warning;
    v.title = "¿Guardar los cambios antes de salir?";
    v.detail = "«Directo viernes» tiene cambios sin guardar.";
    v.choices = {{CloseAction::SaveAndQuit, "Guardar y salir"},
                 {CloseAction::DiscardAndQuit, "Salir sin guardar"},
                 {CloseAction::Cancel, "Cancelar"}};
    return v;
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws160-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const juce::String tag = density == Density::Touch ? "tactil" : "normal";
        {
            // Ajustes › Apariencia en modo ayuda: el dedo está sobre «Táctil» de la densidad.
            Rig rig(density);
            rig.shell->openSettings(SettingsSection::Appearance);
            rig.tick();
            rig.shell->rack().setHelpMode(true);
            rig.touch("settings.density-touch");
            save(*rig.shell, out.getChildFile("20-ayuda-ajustes-apariencia-" + tag + ".png"));
        }
        {
            // Ajustes › Datos, con la ayuda sobre «Exportar informe de diagnóstico».
            Rig rig(density);
            rig.shell->openSettings(SettingsSection::Data);
            rig.tick();
            rig.hover("settings.diag-export");
            save(*rig.shell, out.getChildFile("21-ayuda-ajustes-datos-raton-" + tag + ".png"));
        }
        {
            // Paleta de comandos en modo ayuda: el dedo está en el campo de búsqueda.
            Rig rig(density);
            rig.shell->openPalette();
            rig.shell->rack().setHelpMode(true);
            rig.touch("palette.search");
            save(*rig.shell, out.getChildFile("22-ayuda-paleta-" + tag + ".png"));
        }
        {
            // Emparejado del remoto en modo ayuda: el dedo está en «Permitir tablets en la red local».
            Rig rig(density);
            rig.shell->openPairing();
            rig.tick();
            rig.shell->rack().setHelpMode(true);
            rig.touch("pairing.toggle");
            save(*rig.shell, out.getChildFile("23-ayuda-emparejado-" + tag + ".png"));
        }
        {
            // Diálogo de cierre en modo ayuda: el dedo está en «Guardar y salir».
            Rig rig(density);
            rig.shell->showCloseView(closeView());
            rig.shell->rack().setHelpMode(true);
            rig.touch("close.save");
            save(*rig.shell, out.getChildFile("24-ayuda-cierre-" + tag + ".png"));
        }
        {
            // Franja de conexión (motor perdido) en modo ayuda: el dedo está en «Relanzar motor».
            Rig rig(density);
            rig.shell->setInputsProvider(
                []
                {
                    ShellInputs in;
                    in.connection = ConnectionStatus::Lost;
                    in.hasState = true;
                    return in;
                });
            rig.tick();
            rig.shell->rack().setHelpMode(true);
            rig.touch("shell.retry");
            save(*rig.shell, out.getChildFile("25-ayuda-franja-conexion-" + tag + ".png"));
        }
        {
            // H2: con un velo abierto (paleta, emparejado, cierre) el botón PÁNICO queda libre y sin oscurecer.
            Rig palette(density);
            palette.shell->openPalette();
            save(*palette.shell, out.getChildFile("29-panico-con-paleta-" + tag + ".png"));
            Rig pairing(density);
            pairing.shell->openPairing();
            pairing.tick();
            save(*pairing.shell, out.getChildFile("30-panico-con-emparejado-" + tag + ".png"));
            Rig closing(density);
            closing.shell->showCloseView(closeView());
            save(*closing.shell, out.getChildFile("31-panico-con-cierre-" + tag + ".png"));
            Rig helped(density);
            helped.shell->showCloseView(closeView());
            helped.shell->rack().setHelpMode(true);
            helped.touch("close.cancel");
            save(*helped.shell, out.getChildFile("32-panico-con-cierre-modo-ayuda-" + tag + ".png"));
        }
        {
            // Modo ayuda recién activado con Ajustes abierta: el aviso de cómo salir y «?» a la vista.
            Rig rig(density);
            rig.shell->openSettings(SettingsSection::Midi);
            rig.tick();
            rig.shell->rack().setHelpMode(true);
            save(*rig.shell, out.getChildFile("26-modo-ayuda-ajustes-entrada-" + tag + ".png"));
        }
    }
    {
        // Tema claro: la ayuda de una capa se lee igual (Ajustes y diálogo de cierre).
        Rig settings(Density::Normal, ThemeMode::Light);
        settings.shell->openSettings(SettingsSection::Appearance);
        settings.tick();
        settings.shell->rack().setHelpMode(true);
        settings.touch("settings.theme-light");
        save(*settings.shell, out.getChildFile("27-ayuda-ajustes-claro.png"));
        Rig closing(Density::Normal, ThemeMode::Light);
        closing.shell->showCloseView(closeView());
        closing.shell->rack().setHelpMode(true);
        closing.touch("close.discard");
        save(*closing.shell, out.getChildFile("28-ayuda-cierre-claro.png"));
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    return desktopAfter == desktopBefore ? 0 : 4;
}
