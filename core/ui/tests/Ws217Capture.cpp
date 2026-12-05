// WS-217 (D4): captura SIN ventana de los rótulos de los cables con tres ramas de latencias distintas, antes y después
// de la corrección. La vista se pinta en una imagen (MockEngine, Clásico oscuro, Normal, 1920x1080): no se crea ninguna
// ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna entrada. Uso:
// backlinedsp-ws217-capture <fichero.png>. Escribe por la salida estándar los rótulos, sus rectángulos y cuántos se
// pisan (entre sí y con el rótulo «N ramas · PDC» de la unión). No es un test: se lanza a mano.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
bool overlaps(const juce::Rectangle<int>& a, const juce::Rectangle<int>& b)
{
    return !a.isEmpty() && !b.isEmpty() && a.intersects(b);
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws217-capture <fichero.png>\n";
        return 2;
    }
    const auto file = juce::File(juce::String::fromUTF8(argv[1]));

    // Voz en paralelo con tres ramas: EQ (pl1), Comp paralelo (pl7) y Saturador (pl8); sus latencias simuladas salen
    // del número del plugin, así que difieren.
    auto s = makeSession();
    s.plugins.push_back(makePlugin(7, "Comp paralelo"));
    s.plugins.push_back(makePlugin(8, "Saturador"));
    s.nextId.pl = 9;
    auto& voz = s.channels[0];
    voz.chain = {PluginId{1}, PluginId{2}, PluginId{7}, PluginId{8}};
    voz.nodes = {HostNodeModel{makeNodeId(NodeSpace::Host, 1), HostNodeKind::Sum}};
    voz.routing = {link(epIn(), epPlugin(1)),    link(epIn(), epPlugin(7)),    link(epIn(), epPlugin(8)),
                   link(epPlugin(1), epNode(1)), link(epPlugin(7), epNode(1)), link(epPlugin(8), epNode(1)),
                   link(epNode(1), epPlugin(2)), link(epPlugin(2), epPre())};
    s.nextId.nd = 2;

    MockEngine engine(std::move(s), EditionLimits::unlimited());
    engine.simulateDevicePorts(8, 4);
    RackViewOptions options;
    options.density = Density::Normal;
    options.animate = false;
    options.theme = ThemeMode::Dark;
    RackView rack(engine, options);
    rack.setPluginLibrary(&engine);
    rack.setSize(1920, 1080);
    rack.setVisible(true); // sin ventana: sólo la marca
    rack.showMode(Mode::Chain);
    auto* v = rack.chainView();
    v->setChannel(ch(1));
    v->setChainThumbnails(false);
    v->setZoomLevel(0);
    v->clearSelection();
    v->refresh();

    const auto& canvas = v->canvas();
    const auto join = canvas.joinLabelOf(makeNodeId(NodeSpace::Host, 1));
    const juce::Rectangle<int> joinRect(join.x, join.y, join.w, join.h);
    int labels = 0;
    int clashes = 0;
    const auto count = static_cast<std::size_t>(v->state().edges.size());
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto a = canvas.edgeLabelRect(i);
        if (a.isEmpty())
            continue;
        ++labels;
        std::cout << "rotulo " << i << " en " << a.toString() << "\n";
        if (overlaps(a, joinRect))
        {
            ++clashes;
            std::cout << "  pisa el rotulo de la union\n";
        }
        for (std::size_t j = i + 1; j < count; ++j)
            if (overlaps(a, canvas.edgeLabelRect(j)))
            {
                ++clashes;
                std::cout << "  pisa al rotulo " << j << "\n";
            }
    }
    std::cout << "rotulos de cable: " << labels << ", solapes: " << clashes << "\n";

    auto area = rack.getLocalArea(&v->canvas(), v->canvas().getLocalBounds());
    area = area.getIntersection(rack.getLocalBounds());
    const auto image = rack.createComponentSnapshot(area, true, 1.0f);
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "IMG " << file.getFullPathName() << " " << image.getWidth() << "x" << image.getHeight() << "\n";
    return clashes == 0 ? 0 : 1;
}
