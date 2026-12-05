// WS-163 (b): capturas SIN ventana de la Cadena con la columna «Salida y envíos»: un canal lineal con envíos (unos
// existentes y otros a −∞), uno con ramas y una key, el panel de selección abierto (junto a la columna y, a 1366 px en
// Táctil, sobre ella), SHOW (fader y M vivos, lo demás atenuado con su motivo), un bucle bloqueado, «Va a», el nivel
// tecleable y muchos buses con la lista desplazándose. La vista se pinta en una imagen: no se crea ninguna ventana de
// escritorio, no se abre ningún dispositivo y no se simula ninguna entrada.
// Uso: backlinedsp-ws163b-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "ChainTestSupport.h"
#include "SliderTestSupport.h"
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
    std::cout << "guardado " << file.getFullPathName() << " (" << image.getWidth() << "x" << image.getHeight() << ")\n";
}

/// «Voz» (1, lineal), «Bajo» (2, dos ramas), «Bus FX» (3), «Guitarra» (4) y `extraBuses` buses más.
SessionModel liveSession(int extraBuses)
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    static const char* names[] = {"Delay", "Reverb sala", "Plate",   "Hall",    "Room",
                                  "Slap",  "Chorus",      "Flanger", "Vocal FX"};
    for (int i = 0; i < extraBuses; ++i)
    {
        auto bus = makeChannel(static_cast<std::uint32_t>(5 + i), names[i % 9], 0, 1);
        bus.kind = ChannelKind::Bus;
        s.channels.push_back(bus);
    }
    s.nextId.ch = static_cast<std::uint32_t>(5 + extraBuses);
    return s;
}

struct Rig
{
    Rig(Density d, int width, int height, ChannelId channel, int extraBuses = 2)
    {
        engine = std::make_unique<MockEngine>(liveSession(extraBuses), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: sólo la marca
        rack->showMode(Mode::Chain);
        chain = rack->chainView();
        chain->setChannel(channel);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChainView* chain = nullptr;
};

void describe(Rig& rig, const char* title)
{
    auto& column = rig.chain->column();
    const auto& split = rig.chain->widthSplit();
    if (auto* first = rig.chain->column().rowCount() > 0 ? rig.chain->column().rowFor(ch(3)) : nullptr)
        std::cout << "   fader de envio: " << first->fader.getWidth() << " px de ancho, recorrido "
                  << static_cast<int>(first->fader.xForDb(kMaxDb) - first->fader.xForDb(kMinDb))
                  << " px; zoom del lienzo " << rig.chain->geometry().zoom << "\n";
    std::cout << title << ": columna " << (column.isVisible() ? "visible" : "tapada por el panel") << " "
              << column.getWidth() << "x" << column.getHeight() << " px; lienzo " << split.canvas << " px, panel "
              << (rig.chain->sidePanelVisible() ? std::to_string(rig.chain->sidePanel().getWidth()) : std::string("no"))
              << ", reparto " << split.canvas << "/" << split.column << "/" << split.panel
              << (split.coversColumn ? " (el panel tapa la columna)" : "") << " | \""
              << column.data().route.toStdString() << "\" | \"" << column.data().pa.toStdString() << "\" | filas "
              << column.rowCount() << ", keys " << column.keyCount() << "\n";
}

void setLevel(Rig& rig, std::uint32_t bus, float db)
{
    auto* row = rig.chain->column().rowFor(ch(bus));
    if (row == nullptr)
        return;
    dragSliderToX(row->fader, row->fader.xForDb(db));
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws163b-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    int failures = 0;

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const juce::String tag = density == Density::Touch ? "tactil" : "normal";
        std::cout << "== " << tag << "\n";
        for (const auto size : {std::pair<int, int>{1366, 768}, std::pair<int, int>{1920, 1080}})
        {
            const juce::String res = juce::String(size.first) + "x" + juce::String(size.second);
            const auto file = [&](const char* name)
            { return out.getChildFile(juce::String(name) + "-" + tag + "-" + res + ".png"); };

            // 01: un canal lineal; un envío creado al soltar su fila (a -12) y otro a -20; la tercera fila sigue a -inf
            {
                Rig rig(density, size.first, size.second, ch(1));
                setLevel(rig, 3, -12.0f);
                setLevel(rig, 5, -20.0f);
                rig.engine->setTrimDb(ch(1), -3.0f);
                rig.chain->refresh();
                describe(rig, "01 lineal con envios");
                save(*rig.rack, file("01-columna"));
            }
            // 02: dos ramas, una key que manda y un envío silenciado en pre-fader
            {
                Rig rig(density, size.first, size.second, ch(2));
                rig.engine->addSend(ch(2), SendTarget::toSidechain(pl(1)), true, 0.0f, false);
                setLevel(rig, 3, -8.0f);
                auto* row = rig.chain->column().rowFor(ch(3));
                if (row != nullptr)
                {
                    row->mute.onClick();
                    row->pre.onClick();
                }
                rig.chain->refresh();
                describe(rig, "02 dos ramas con key y envio mute pre");
                save(*rig.rack, file("02-ramas-key"));
            }
            // 03: el panel de selección abierto sobre un plugin, junto a la columna (o sobre ella)
            {
                Rig rig(density, size.first, size.second, ch(1));
                setLevel(rig, 3, -12.0f);
                rig.chain->selectNode(plNode(2));
                describe(rig, "03 panel de seleccion abierto");
                save(*rig.rack, file("03-panel-abierto"));
                // 03b: el fin de canal seleccionado, desplazado hasta el final (lo que antes tapaba el panel)
                rig.chain->selectNode(preNode(1));
                rig.chain->scrollTo(rig.chain->canvas().contentWidth(), 0);
                describe(rig, "03b fin de canal seleccionado");
                save(*rig.rack, file("03b-fin-de-canal-panel"));
            }
            // 04: SHOW
            {
                Rig rig(density, size.first, size.second, ch(1));
                setLevel(rig, 3, -12.0f);
                rig.engine->setShowMode(true);
                rig.chain->refresh();
                describe(rig, "04 SHOW");
                save(*rig.rack, file("04-show"));
            }
            // 05: muchos buses: la lista se desplaza; «Va a» y el fader quedan fijos
            {
                Rig rig(density, size.first, size.second, ch(1), 9);
                setLevel(rig, 3, -12.0f);
                setLevel(rig, 8, -6.0f);
                describe(rig, "05 muchos buses (arriba)");
                save(*rig.rack, file("05-muchos-buses-arriba"));
                rig.chain->column().viewport().setViewPosition(0, rig.chain->column().listContentHeight());
                describe(rig, "05 muchos buses (desplazado)");
                save(*rig.rack, file("05-muchos-buses-abajo"));
                std::cout << "05 contenido de la lista " << rig.chain->column().listContentHeight() << " px, vista "
                          << rig.chain->column().viewport().getHeight() << " px\n";
            }
            // 05b: muchos buses con SHOW (filas bloqueadas, atenuadas)
            {
                Rig rig(density, size.first, size.second, ch(1), 9);
                setLevel(rig, 3, -12.0f);
                rig.engine->setShowMode(true);
                rig.chain->refresh();
                save(*rig.rack, file("05b-muchos-buses-show"));
            }
        }
        const auto file = [&](const char* name) { return out.getChildFile(juce::String(name) + "-" + tag + ".png"); };

        // 06: «Va a» abierto
        {
            Rig rig(density, 1366, 768, ch(1));
            rig.chain->column().routeCell().onClick();
            if (!rig.chain->overlayOpen())
                ++failures;
            save(*rig.rack, file("06-va-a-lista"));
        }
        // 07: el nivel tecleable (fila sin envío)
        {
            Rig rig(density, 1366, 768, ch(1));
            rig.chain->openLevelEntry(ch(3));
            if (!rig.chain->levelEntry().isOpen())
                ++failures;
            rig.chain->levelEntry().setName("-9,5");
            save(*rig.rack, file("07-valor-teclear"));
            rig.chain->levelEntry().setName("hola");
            (void)rig.chain->levelEntry().submit();
            save(*rig.rack, file("07b-valor-invalido"));
        }
        // 08: un bucle: «3 Bus FX» envía a «5 Delay»; desde «5 Delay» la fila de «3 Bus FX» está bloqueada
        {
            Rig rig(density, 1366, 768, ch(3));
            rig.engine->addSend(ch(3), SendTarget::toBus(ch(5)), false, -6.0f, false);
            rig.chain->setChannel(ch(5));
            describe(rig, "08 bucle bloqueado");
            save(*rig.rack, file("08-bucle-bloqueado"));
        }
        // 09: la hoja «Tipos de nodo» reescrita (Fader, Salida y Envío viven en la columna)
        {
            Rig rig(density, 1366, 768, ch(1));
            rig.chain->openHelpSheet();
            save(*rig.rack, file("09-hoja-tipos-de-nodo"));
            rig.chain->closeHelpSheet();
            // 10: un bus: su columna es la del propio bus (su «Va a», su fader y sus envíos a otros buses)
            rig.chain->setChannel(ch(3));
            describe(rig, "10 un bus");
            save(*rig.rack, file("10-bus"));
        }
    }

    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
