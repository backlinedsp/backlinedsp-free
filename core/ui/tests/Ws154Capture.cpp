// WS-154: capturas SIN ventana de la ayuda emergente y del modo ayuda («?»). La burbuja es un componente hijo de la
// vista: se pinta en una imagen, sin crear ninguna ventana de escritorio, sin abrir dispositivos y sin simular entrada.
// Uso: backlinedsp-ws154-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "CaptureLanguage.h"
#include "backlinedsp/ui/HelpLayer.h"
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
    explicit Rig(Density d, int height = 768, ThemeMode theme = ThemeMode::Dark)
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        RackViewOptions options;
        options.density = d;
        options.theme = theme;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(1366, height);
        rack->setVisible(true); // sin ventana: sólo la marca, para que el modo ayuda encuentre el control bajo el toque
        engine->injectXruns(7);
        engine->update(0.1);
    }
    /// Enseña la burbuja de la ayuda de `id` llamando a `showFor` (la imagen de lo que saldría en modo «?»; no pasa por
    /// el ratón ni entra en el modo).
    void hover(const juce::String& id)
    {
        auto* target = findHelp(*rack, id);
        if (target == nullptr)
        {
            std::cerr << "No hay control con la ayuda " << id << "\n";
            std::exit(3);
        }
        rack->helpLayer().showFor(target);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-346: BACKLINEDSP_TEST_LANG=en saca las ayudas en inglés
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws154-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string tag = density == Density::Touch ? "tactil" : "normal";
        {
            // Rack: la ayuda del trim de un canal al pasar el ratón.
            Rig rig(density);
            rig.rack->showMode(Mode::Rack);
            rig.hover("rack.trim");
            save(*rig.rack, out.getChildFile("10-ayuda-rack-" + juce::String(tag) + ".png"));
        }
        {
            // Barra superior: el contador de xruns explica qué es un xrun y qué hacer.
            Rig rig(density);
            rig.rack->showMode(Mode::Rack);
            rig.hover("topbar.xruns");
            save(*rig.rack, out.getChildFile("11-ayuda-xruns-" + juce::String(tag) + ".png"));
        }
        {
            // Cadena: la ayuda de «Va a» (WS-163 b: antes la del botón «Envío», que ya no existe).
            Rig rig(density);
            rig.rack->showMode(Mode::Chain);
            rig.hover("chain.col-route");
            save(*rig.rack, out.getChildFile("12-ayuda-cadena-" + juce::String(tag) + ".png"));
        }
        {
            // Canales › Dispositivo: el contador «Xruns: N» y su botón de reiniciar.
            // Ventana alta (1366x1500) para que el bloque «Diagnóstico» quede a la vista sin desplazar la lista.
            Rig rig(density, 1500);
            rig.rack->showMode(Mode::Channels);
            rig.rack->channelsView()->setTab(ChannelsTab::Device);
            rig.hover("io.xruns");
            save(*rig.rack, out.getChildFile("13-ayuda-dispositivo-xruns-" + juce::String(tag) + ".png"));
        }
        {
            // Modo ayuda: «?» activo, la franja de aviso y la ayuda del control tocado.
            Rig rig(density);
            rig.rack->showMode(Mode::Rack);
            save(*rig.rack, out.getChildFile("14-boton-ayuda-reposo-" + juce::String(tag) + ".png"));
            rig.rack->modeBar().helpButton().onClick();
            save(*rig.rack, out.getChildFile("15-modo-ayuda-entrada-" + juce::String(tag) + ".png"));
            auto* fader = findHelp(*rig.rack, "rack.trim");
            if (fader != nullptr)
                rig.rack->helpLayer().showFor(fader);
            save(*rig.rack, out.getChildFile("15-modo-ayuda-toque-" + juce::String(tag) + ".png"));
        }
        {
            // Modo ayuda sobre la pantalla de plugin (el hueco del editor nativo queda libre de burbujas).
            Rig rig(density);
            for (const auto& c : rig.engine->state().channels)
                if (!c.slots.empty())
                {
                    rig.rack->showPluginScreen(true, c.slots.front().id);
                    break;
                }
            rig.rack->setHelpMode(true);
            if (auto* target = findHelp(*rig.rack, "plugin.listen"))
                rig.rack->helpLayer().showFor(target);
            save(*rig.rack, out.getChildFile("16-modo-ayuda-plugin-" + juce::String(tag) + ".png"));
        }
    }
    {
        // Tema claro: la burbuja y el aviso del modo ayuda se leen igual (Rack y Cadena).
        Rig rack(Density::Normal, 768, ThemeMode::Light);
        rack.rack->showMode(Mode::Rack);
        rack.hover("rack.trim");
        save(*rack.rack, out.getChildFile("17-ayuda-rack-claro.png"));
        Rig chain(Density::Normal, 768, ThemeMode::Light);
        chain.rack->showMode(Mode::Chain);
        chain.hover("chain.col-route");
        save(*chain.rack, out.getChildFile("18-ayuda-cadena-claro.png"));
        Rig mode(Density::Normal, 768, ThemeMode::Light);
        mode.rack->showMode(Mode::Rack);
        mode.rack->setHelpMode(true);
        save(*mode.rack, out.getChildFile("19-modo-ayuda-entrada-claro.png"));
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    return desktopAfter == desktopBefore ? 0 : 4;
}
