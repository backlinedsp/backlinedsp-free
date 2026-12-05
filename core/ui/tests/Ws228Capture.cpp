// WS-228: capturas SIN ventana del nodo de salida de la Cadena con la latencia del canal en su cabecera: canal lineal,
// con dos ramas en paralelo, un bus y latencia 0. Clásico oscuro, Normal (1366 x 768) y Táctil (1920 x 1080, para que
// el panel lateral no recorte SALIDA). Ninguna ventana de escritorio, ningún dispositivo, ninguna entrada simulada.
// Uso: backlinedsp-ws228-capture <directorio-de-salida>.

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
void saveImage(const juce::Image& image, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << "\n";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws228-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    struct Scenario
    {
        const char* name;
        std::uint32_t channel;
        bool branches;
    };
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string tag = density == Density::Touch ? "tactil" : "normal";
        const int w = density == Density::Touch ? 1920 : 1366;
        const int h = density == Density::Touch ? 1080 : 768;
        for (const auto& sc : {Scenario{"01-lineal", 1, false}, Scenario{"02-dos-ramas", 2, true},
                               Scenario{"03-bus", 3, false}, Scenario{"04-latencia-0", 4, false}})
        {
            auto session = makeSession();
            session.channels[0].chain = {
                PluginId{1}}; // un solo plugin: SALIDA cabe entero sin desplazar el lienzo a 1366
            if (sc.branches)
                session.channels[1].routing = {link(epIn(), epPlugin(3)), link(epIn(), epPlugin(4)),
                                               link(epPlugin(3), epPre()), link(epPlugin(4), epPre())};
            MockEngine engine(session, EditionLimits::unlimited());
            RackViewOptions options;
            options.density = density;
            options.animate = false;
            options.theme = ThemeMode::Dark;
            RackView rack(engine, options);
            rack.setSize(w, h);
            rack.setVisible(true);
            rack.showMode(Mode::Chain);
            rack.chainView()->setChannel(ch(sc.channel));
            const auto st = consoleCanvas(engine.chainState(ch(sc.channel)));
            std::cout << sc.name << " " << tag << ": cabecera «" << outputLatencyCaption(st) << "», esquina «"
                      << routeLatencyText(st, NodeId{}) << "»\n";
            saveImage(rack.createComponentSnapshot(rack.getLocalBounds(), true, 1.0f),
                      out.getChildFile(juce::String(sc.name) + "-" + tag + ".png"));
        }
    }
    return 0;
}
