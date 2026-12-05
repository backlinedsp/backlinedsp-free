// WS-090: capturas de "Quitar bus / canal" en el Rack y en la vista Cadena SIN ventana: monta RackView fuera del
// escritorio y guarda PNG con createComponentSnapshot. No roba el primer plano, no abre dispositivos ni simula
// entrada. No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws090-capture <directorio-de-salida>

#include "ChainTestSupport.h"
#include "backlinedsp/ui/RackView.h"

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
    explicit Rig(Density d)
    {
        engine = std::make_unique<MockEngine>(demoSession(), EditionLimits::unlimited());
        // Un canal extra y un bus nuevo ("Delay corto", ch6) al que mandan tres envios.
        engine->addChannel("Teclado");
        engine->addBus("Delay corto", 2);
        const ChannelId bus = engine->state().channels.back().id;
        engine->addSend(ch(1), SendTarget::toBus(bus), false);
        engine->addSend(ch(2), SendTarget::toBus(bus), true);
        engine->addSend(ch(1), SendTarget::toBus(bus), true);
        RackViewOptions options;
        options.density = d;
        options.theme = ThemeMode::Dark;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(1500, d == Density::Touch ? 900 : 800);
        busId = bus;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChannelId busId;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws090-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile(name + ".png"); };

    for (const Density d : {Density::Normal, Density::Touch})
    {
        const juce::String tag = d == Density::Touch ? "touch" : "normal";

        { // Rack: menu "..." de la tira de un bus y su confirmacion.
            Rig r(d);
            const auto bus = "ch" + std::to_string(r.busId.value);
            r.rack->runAction("chmenu:" + juce::String(bus));
            save(*r.rack, file("05-rack-menu-bus-" + tag));
            r.rack->runAction("chpick:remove-channel");
            save(*r.rack, file("05-rack-confirmar-" + tag));
            r.rack->runAction("chpick:remove-confirm");
            save(*r.rack, file("05-rack-tras-quitar-" + tag));
        }
        { // Rack: el canal 1 (WS-197: ya no es fijo) pide confirmacion como cualquier otro.
            Rig r(d);
            r.rack->runAction("chmenu:ch1");
            save(*r.rack, file("05-rack-menu-base-" + tag));
            r.rack->runAction("chpick:remove-channel");
            save(*r.rack, file("05-rack-canal1-confirmar-" + tag));
        }
        { // Cadena: boton "Quitar bus", confirmacion y vuelta al canal anterior.
            Rig r(d);
            const auto bus = "view:chain:ch" + std::to_string(r.busId.value);
            r.rack->runAction(juce::String(bus));
            save(*r.rack, file("05-chain-bus-boton-" + tag));
            r.rack->runAction("chain:remove");
            save(*r.rack, file("05-chain-confirmar-" + tag));
            r.rack->runAction("chain:confirm:yes");
            save(*r.rack, file("05-chain-tras-quitar-" + tag));
        }
        { // Cadena: con SHOW la baja esta bloqueada.
            Rig r(d);
            r.rack->runAction("view:chain:ch" + juce::String(static_cast<int>(r.busId.value)));
            r.engine->setShowMode(true);
            r.rack->runAction("chain:remove");
            save(*r.rack, file("05-chain-bloqueado-show-" + tag));
        }
    }
    return 0;
}
