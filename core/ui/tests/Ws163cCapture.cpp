// WS-163 (c): capturas SIN ventana de «+ Bus de efecto» y «Recibe de»: la columna con el botón al final de las filas,
// la biblioteca en modo «bus de efecto nuevo», la fila nueva a −∞ y subida, la Cadena de un bus con «RECIBE DE · N
// canales» (sin un bloque por envío), el panel «Recibe de» (con envíos y a −∞), con SHOW y con muchos canales
// desplazándose. La vista se pinta en una imagen: no se crea ninguna ventana de escritorio, no se abre ningún
// dispositivo y no se simula ninguna entrada. Uso: backlinedsp-ws163c-capture <directorio-de-salida>. No es un test: se
// lanza a mano.

#include "ChainTestSupport.h"
#include "SliderTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/PluginLibraryView.h"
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

/// «Voz» (1), «Bajo» (2, dos ramas), «Bus FX» (3), «Guitarra» (4) y `extraChannels` canales más («Teclas», «Coros»...).
SessionModel liveSession(int extraChannels)
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    static const char* names[] = {"Teclas", "Coros", "Batería", "Percusión", "Violín", "Acordeón", "Saxo", "Trompeta"};
    for (int i = 0; i < extraChannels; ++i)
        s.channels.push_back(makeChannel(static_cast<std::uint32_t>(5 + i), names[i % 8], 1 + (i % 4), 1 + (i % 2)));
    s.nextId.ch = static_cast<std::uint32_t>(5 + extraChannels);
    return s;
}

struct Rig
{
    Rig(Density d, int width, int height, ChannelId channel, int extraChannels = 0)
    {
        engine = std::make_unique<MockEngine>(liveSession(extraChannels), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get(), {});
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

void tapRow(ChainOutputColumn::RowView* row, float db)
{
    if (row == nullptr)
        return;
    dragSliderToX(row->fader, row->fader.xForDb(db));
}

void tapInput(Rig& rig)
{
    const auto* box = rig.chain->geometry().find(inNode(rig.chain->channel().value));
    if (box != nullptr)
        rig.chain->tapCanvas(box->rect.x + box->rect.w / 2, box->rect.y + box->rect.h / 2);
}

int reverbRow(PluginLibraryView& library)
{
    for (int i = 0; i < library.rowCount(); ++i)
        if (const auto* p = library.rowPlugin(i); p != nullptr && p->ref.name == "Reverb Sala")
            return i;
    return -1;
}

/// Un bus «Reverb» creado desde «Voz» con dos envíos más (Bajo a −15, Guitarra a −3).
void makeReverb(Rig& rig)
{
    rig.chain->setChannel(ch(1));
    rig.chain->column().addEffectBusButton().onClick();
    if (rig.rack->pluginsView() != nullptr)
        if (const int row = reverbRow(*rig.rack->pluginsView()); row >= 0)
            rig.rack->pluginsView()->selectRow(row);
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws163c-capture <directorio>\n";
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

            // 01: la columna de «Voz» con «+ Bus de efecto» al final de las filas (el Bus FX de siempre, a −12)
            {
                Rig rig(density, size.first, size.second, ch(1));
                tapRow(rig.chain->column().rowFor(ch(3)), -12.0f);
                save(*rig.rack, file("01-columna-bus-de-efecto"));
            }
            // 02: la biblioteca en modo «bus de efecto nuevo desde Voz»
            {
                Rig rig(density, size.first, size.second, ch(1));
                rig.chain->column().addEffectBusButton().onClick();
                if (!rig.rack->pluginsVisible() || !rig.rack->pluginsView()->pickTarget() ||
                    !rig.rack->pluginsView()->pickTarget()->newEffectBus)
                    ++failures;
                save(*rig.rack, file("02-biblioteca-bus-nuevo"));
            }
            // 03: el bus creado (bus, plugin y envío de una vez): la fila nueva a −∞ y, subida, a −12
            {
                Rig rig(density, size.first, size.second, ch(1));
                makeReverb(rig);
                if (!rig.rack->chainVisible() || rig.engine->state().channels.size() != 5)
                    ++failures;
                rig.chain->column().scrollToEnd();
                save(*rig.rack, file("03-bus-creado-a-menos-infinito"));
                tapRow(rig.chain->column().rowFor(rig.engine->state().channels.back().id), -12.0f);
                save(*rig.rack, file("03b-fila-subida"));
            }
            // 04: la Cadena del bus: «RECIBE DE · 3 canales» y su resumen, sin un bloque por envío
            {
                Rig rig(density, size.first, size.second, ch(1));
                makeReverb(rig);
                const auto reverb = rig.engine->state().channels.back().id;
                tapRow(rig.chain->column().rowFor(reverb), -12.0f);
                rig.chain->setChannel(ch(2));
                tapRow(rig.chain->column().rowFor(reverb), -15.0f);
                rig.chain->setChannel(ch(4));
                tapRow(rig.chain->column().rowFor(reverb), -3.0f);
                rig.chain->setChannel(reverb);
                save(*rig.rack, file("04-cadena-del-bus"));
                // 05: el panel «Recibe de»
                tapInput(rig);
                if (!rig.chain->receives().isOpen())
                    ++failures;
                save(*rig.rack, file("05-recibe-de"));
            }
            // 06: «Recibe de» con una fila sin envío a −∞ (Guitarra aún no manda)
            {
                Rig rig(density, size.first, size.second, ch(1));
                makeReverb(rig);
                const auto reverb = rig.engine->state().channels.back().id;
                tapRow(rig.chain->column().rowFor(reverb), -9.0f);
                rig.chain->setChannel(reverb);
                tapInput(rig);
                save(*rig.rack, file("06-recibe-de-con-filas-a-menos-infinito"));
            }
            // 07: SHOW: «+ Bus de efecto» atenuado y «Recibe de» con las filas sin envío atenuadas
            {
                Rig rig(density, size.first, size.second, ch(1));
                makeReverb(rig);
                const auto reverb = rig.engine->state().channels.back().id;
                tapRow(rig.chain->column().rowFor(reverb), -9.0f);
                rig.engine->setShowMode(true);
                rig.chain->refresh();
                rig.chain->column().scrollToEnd();
                save(*rig.rack, file("07-columna-show"));
                rig.chain->setChannel(reverb);
                tapInput(rig);
                if (!rig.chain->receives().isOpen())
                    ++failures;
                save(*rig.rack, file("07b-recibe-de-show"));
            }
            // 08: muchos canales: el panel se desplaza
            {
                Rig rig(density, size.first, size.second, ch(1), 8);
                makeReverb(rig);
                const auto reverb = rig.engine->state().channels.back().id;
                tapRow(rig.chain->column().rowFor(reverb), -9.0f);
                rig.chain->setChannel(reverb);
                tapInput(rig);
                save(*rig.rack, file("08-recibe-de-muchos-canales"));
                rig.chain->receives().viewport().setViewPosition(0, 100000);
                save(*rig.rack, file("08b-recibe-de-muchos-canales-abajo"));
                std::cout << "08 filas " << rig.chain->receives().rowCount() << ", caja "
                          << rig.chain->receives().boxBounds().toString() << "\n";
            }
        }
    }

    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
