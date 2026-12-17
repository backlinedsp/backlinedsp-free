// WS-200: capturas SIN ventana de la Cadena con la base común de claridad: «Fader», canales como «2 Bajo», «KEY <- 1
// Voz», Entrada y Salida con su puerto («Ent 1», «Sal 1-2») y sin «Quitar canal» al seleccionarlos. La vista se pinta
// en una imagen: no se crea ninguna ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna
// entrada. Uso: backlinedsp-ws200-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "CaptureLanguage.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/Tr.h"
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

struct Rig
{
    explicit Rig(Density d)
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                  error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(1366, 768);
        rack->setVisible(true); // sin ventana: sólo la marca
        rack->showMode(Mode::Chain);
        chain = rack->chainView();
        first = engine->state().channels[0].id;
        chain->setChannel(first);
    }

    /// Lleva la key del primer plugin de otro canal con un envío pre-fader desde `first`.
    bool addKey()
    {
        for (const auto& c : engine->state().channels)
        {
            if (c.id == first || c.bus)
                continue;
            for (const auto& s : c.slots)
                if (!s.noSidechain)
                {
                    const ChannelId owner = c.id; // copia: addSend cambia el estado y invalida `c` y `s`
                    const bool ok = engine->addSend(first, SendTarget::toSidechain(s.id), true) == CommandResult::Ok;
                    if (ok)
                        keyOwner = owner;
                    return ok;
                }
        }
        return false;
    }

    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChainView* chain = nullptr;
    ChannelId first, keyOwner;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-326: BACKLINEDSP_TEST_LANG; sin ella, español
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws200-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    int failures = 0;

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const juce::String tag = density == Density::Touch ? "tactil" : "normal";
        const auto file = [&](const char* name) { return out.getChildFile(juce::String(name) + "-" + tag + ".png"); };
        const auto describe = [](Rig& rig)
        {
            for (const auto& n : rig.chain->state().nodes)
                std::cout << "  nodo [" << n.label << "] meta: " << nodeMetaText(rig.chain->state(), n)
                          << (n.badge.empty() ? "" : " | badge: " + n.badge) << "\n";
        };
        std::cout << "== " << tag << "\n";
        {
            Rig rig(density); // lineal
            std::cout << "lineal:\n";
            describe(rig);
            save(*rig.rack, file("20-lineal"));
        }
        {
            Rig rig(density); // con ramas en paralelo
            const auto& slots = rig.engine->state().channels[0].slots;
            if (slots.size() >= 2 && rig.engine->connect(rig.first, Endpoint{EndpointKind::In, 0},
                                                         Endpoint{EndpointKind::Plugin, slots[1].id.value},
                                                         InputPort::Main) == CommandResult::Ok)
            {
                rig.chain->setChannel(rig.first);
                std::cout << "paralelo: " << chainShapeNote(rig.chain->state()) << "\n";
                describe(rig);
                save(*rig.rack, file("21-paralelo"));
            }
            else
                ++failures;
        }
        {
            Rig rig(density); // con envío a un bus
            if (rig.engine->addBus("Reverb", 2) == CommandResult::Ok)
            {
                ChannelId bus;
                for (const auto& c : rig.engine->state().channels)
                    if (c.bus)
                        bus = c.id;
                (void)rig.engine->addSend(rig.first, SendTarget::toBus(bus), false, -12.0f, std::nullopt);
                rig.chain->setChannel(rig.first);
                std::cout << "con envio:\n";
                describe(rig);
                save(*rig.rack, file("22-envio"));
                rig.chain->setChannel(bus); // el bus: «Entrada del bus · Envíos» y «Envío de 1 Voz (post)»
                std::cout << "bus:\n";
                describe(rig);
                save(*rig.rack, file("23-bus"));
            }
            else
                ++failures;
        }
        {
            Rig rig(density); // con key de otro canal
            if (rig.addKey())
            {
                rig.chain->setChannel(rig.keyOwner);
                std::cout << "key (canal destino):\n";
                describe(rig);
                save(*rig.rack, file("24-key-en-el-compresor"));
                rig.chain->setChannel(rig.first);
                std::cout << "key (canal origen):\n";
                describe(rig);
                save(*rig.rack, file("25-key-en-el-origen"));
            }
            else
                ++failures;
        }
        {
            Rig rig(density); // Entrada seleccionada: sin «Quitar canal»
            rig.chain->selectNode(makeNodeId(NodeSpace::ChannelInput, rig.first.value));
            bool removeOffered = false;
            auto& panel = rig.chain->sidePanel();
            for (int i = 0; i < panel.buttonCount(); ++i)
                if (panel.button(i)->text().startsWith(ui::tr("app.chain.menu.remove"))) // WS-326: «Quitar» / «Remove»
                    removeOffered = true;
            std::cout << "Entrada seleccionada, 'Quitar' en el panel: " << (removeOffered ? "SI (fallo)" : "no")
                      << "\n";
            failures += removeOffered ? 1 : 0;
            save(*rig.rack, file("26-entrada-seleccionada"));
            rig.chain->selectNode(makeNodeId(NodeSpace::ChannelOutput, rig.first.value));
            save(*rig.rack, file("27-salida-seleccionada"));
        }
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
