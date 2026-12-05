// WS-210: capturas SIN ventana del botón «Miniaturas» de la Cadena (Clásico oscuro): apagado, encendido con las
// miniaturas del mock, encendido sin miniatura (dibujo de familia), un compresor con «KEY ← 3 Bombo», en bypass, a 150
// %, la vista general y con SHOW, en Normal y Táctil, a 1366 x 768 y a 1920 x 1080. La vista se pinta en una imagen: no
// se crea ninguna ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna entrada. Uso:
// backlinedsp-ws210-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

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

/// Doce canales de directo, un bus y «Multi» con seis ramas en paralelo; «Comp bajo» (pl3, con celda KEY) y «EQ bajo»
/// (pl4) en el canal 2.
SessionModel liveSession()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    const char* names[] = {"Voz",      "Bajo",   "Bombo",          "Caja",
                           "Tom 1",    "Tom 2",  "A\xC3\xA9reo L", "A\xC3\xA9reo R",
                           "Guitarra", "Teclas", "Coros R",        "Coros L"};
    std::uint32_t id = 1;
    for (const char* name : names)
    {
        s.channels.push_back(makeChannel(id, name, static_cast<int>(id), static_cast<int>(id)));
        ++id;
    }
    s.channels[1].chain = {PluginId{3}, PluginId{4}};
    ChannelModel bus = makeChannel(13, "Bus FX", 0, 1);
    bus.kind = ChannelKind::Bus;
    s.channels.push_back(bus);
    ChannelModel multi = makeChannel(14, "Multi", 1, 1);
    for (std::uint32_t n = 10; n < 16; ++n)
    {
        multi.chain.push_back(PluginId{n});
        multi.routing.push_back(link(epIn(), epPlugin(n)));
        multi.routing.push_back(link(epPlugin(n), epPre()));
    }
    s.channels.push_back(multi);
    s.plugins = {makePlugin(3, "Comp bajo"), makePlugin(4, "EQ bajo"),   makePlugin(10, "Pro-Q 4"),
                 makePlugin(11, "Reverb"),   makePlugin(12, "Delay"),    makePlugin(13, "Gate"),
                 makePlugin(14, "Bus comp"), makePlugin(15, "Limitador")};
    s.plugins[0].sidechainChannels = 2; // con bus de key: lleva celda «KEY»
    s.plugins[1].sidechainChannels = 0;
    s.nextId.ch = 15;
    s.nextId.pl = 16;
    return s;
}

struct Rig
{
    Rig(Density d, int width, int height, std::uint32_t channel)
    {
        engine = std::make_unique<MockEngine>(liveSession(), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: sólo la marca
        rack->showMode(Mode::Chain);
        chain = rack->chainView();
        chain->setChannel(ch(channel));
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChainView* chain = nullptr;
};

void describe(Rig& rig, const char* title)
{
    int tall = 0, images = 0;
    for (const auto& node : rig.chain->state().nodes)
        if (node.kind == ChainNodeKind::Plugin)
        {
            const auto* box = rig.chain->geometry().find(node.id);
            tall += box != nullptr && box->tall ? 1 : 0;
            images += rig.chain->canvas().paintsThumbnail(node.id) ? 1 : 0;
        }
    std::cout << title << ": alto del lienzo " << rig.chain->canvas().contentHeight() << " px, módulos altos " << tall
              << ", con imagen " << images << ", peticiones " << rig.engine->thumbnailRequestCount() << "\n";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws210-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    int failures = 0;

    struct Size
    {
        int w, h;
        const char* tag;
    };
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto size : {Size{1366, 768, "1366"}, Size{1920, 1080, "1920"}})
        {
            const juce::String tag = juce::String(density == Density::Touch ? "tactil" : "normal") + "-" + size.tag;
            const auto file = [&](const char* name)
            { return out.getChildFile(juce::String(name) + "-" + tag + ".png"); };
            std::cout << "== " << tag << "\n";

            // 01: apagado (como antes)
            {
                Rig rig(density, size.w, size.h, 2);
                describe(rig, "apagado");
                save(*rig.rack, file("01-apagado"));
            }
            // 02: encendido, «Comp bajo» (KEY) con miniatura del mock y «EQ bajo» sin ninguna (dibujo de familia)
            {
                Rig rig(density, size.w, size.h, 2);
                rig.engine->setThumbnail(pl(3), true);
                rig.chain->thumbnailsButton().onClick();
                describe(rig, "encendido, uno con miniatura y otro sin ella");
                if (!rig.chain->canvas().paintsThumbnail(plNode(3)) || rig.chain->canvas().paintsThumbnail(plNode(4)))
                    ++failures;
                save(*rig.rack, file("02-encendido-uno-sin-miniatura"));
            }
            // 03: encendido, los dos con miniatura
            {
                Rig rig(density, size.w, size.h, 2);
                rig.engine->setThumbnail(pl(3), true);
                rig.engine->setThumbnail(pl(4), true);
                rig.chain->thumbnailsButton().onClick();
                describe(rig, "encendido, los dos con miniatura");
                save(*rig.rack, file("03-encendido-con-miniaturas"));
            }
            // 04: encendido y ninguna miniatura publicada (dibujo de familia con iniciales)
            {
                Rig rig(density, size.w, size.h, 2);
                rig.chain->thumbnailsButton().onClick();
                describe(rig, "encendido, ninguna miniatura");
                save(*rig.rack, file("04-encendido-sin-miniatura"));
            }
            // 05: el compresor con «KEY ← 3 Bombo» y su miniatura
            {
                Rig rig(density, size.w, size.h, 2);
                if (applyKeySource(*rig.engine, pl(3), ch(3)) != CommandResult::Ok)
                    ++failures;
                rig.engine->setThumbnail(pl(3), true);
                rig.engine->setThumbnail(pl(4), true);
                rig.chain->thumbnailsButton().onClick();
                rig.chain->refresh();
                auto* cell = rig.chain->canvas().keyCellFor(plNode(3));
                std::cout << "celda KEY: \"" << (cell != nullptr ? cell->displayText().toStdString() : "<ninguna>")
                          << "\"\n";
                if (cell == nullptr || !cell->displayText().contains("3 Bombo"))
                    ++failures;
                describe(rig, "KEY <- 3 Bombo");
                save(*rig.rack, file("05-key-con-miniatura"));
            }
            // 06: «Comp bajo» en bypass (miniatura atenuada)
            {
                Rig rig(density, size.w, size.h, 2);
                rig.engine->setThumbnail(pl(3), true);
                rig.engine->setThumbnail(pl(4), true);
                rig.engine->setBypass(pl(3), true);
                rig.chain->thumbnailsButton().onClick();
                rig.chain->refresh();
                describe(rig, "bypass");
                save(*rig.rack, file("06-bypass"));
            }
            // 07: a 150 %
            {
                Rig rig(density, size.w, size.h, 2);
                rig.engine->setThumbnail(pl(3), true);
                rig.engine->setThumbnail(pl(4), true);
                rig.chain->thumbnailsButton().onClick();
                rig.chain->setZoomLevel(2);
                describe(rig, "150 %");
                save(*rig.rack, file("07-zoom-150"));
            }
            // 08: seis ramas en paralelo, encendido y desplazado; y la vista general
            {
                Rig rig(density, size.w, size.h, 14);
                for (std::uint32_t n = 10; n < 16; ++n)
                    rig.engine->setThumbnail(pl(n), n % 2 == 0);
                rig.chain->thumbnailsButton().onClick();
                describe(rig, "seis ramas, arriba");
                save(*rig.rack, file("08-seis-ramas"));
                rig.chain->fitToScreen();
                describe(rig, "vista general");
                if (!rig.chain->overview())
                    ++failures;
                save(*rig.rack, file("09-vista-general"));
            }
            // 10: SHOW con las miniaturas encendidas (el botón vale; «+ Plugin» sale atenuado)
            {
                Rig rig(density, size.w, size.h, 2);
                rig.engine->setThumbnail(pl(3), true);
                rig.chain->thumbnailsButton().onClick();
                rig.engine->setShowMode(true);
                rig.chain->refresh();
                describe(rig, "SHOW");
                save(*rig.rack, file("10-show"));
            }
        }

    // WS-213 (doble panel): «⋯» abre sólo el menú; tocar el cuerpo del módulo abre el panel de la selección.
    for (const auto density : {Density::Normal, Density::Touch})
        for (const bool body : {false, true})
        {
            Rig rig(density, 1366, 768, 2);
            const auto* box = rig.chain->geometry().find(plNode(3));
            if (box == nullptr)
            {
                ++failures;
                continue;
            }
            if (body)
            {
                const auto t = nodeParts(*box, false).title;
                rig.chain->tapCanvas(t.x + t.w / 2, t.y + t.h / 2);
            }
            else
                rig.chain->tapCanvas(box->menuButton.x + box->menuButton.w / 2,
                                     box->menuButton.y + box->menuButton.h / 2);
            std::cout << (body ? "cuerpo" : "puntos") << " " << (density == Density::Touch ? "tactil" : "normal")
                      << ": menú abierto " << rig.chain->overlayOpen() << ", panel lateral visible "
                      << rig.chain->sidePanelVisible() << "\n";
            if (rig.chain->overlayOpen() == body || rig.chain->sidePanelVisible() != body)
                ++failures;
            save(*rig.rack, out.getChildFile(juce::String("11-ws213-") + (body ? "cuerpo-" : "puntos-menu-") +
                                             (density == Density::Touch ? "tactil" : "normal") + "-1366.png"));
        }

    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
