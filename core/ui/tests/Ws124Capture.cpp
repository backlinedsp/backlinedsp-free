// WS-124: capturas de la vista Cadena con la ayuda de los nodos SIN ventana: monta ChainView fuera del escritorio y
// guarda PNG con createComponentSnapshot (globo de la pulsacion larga, franja de detalle, hoja «?» y estado vacio, en
// Normal y Tactil). No roba el primer plano ni abre ningun dispositivo de audio. No forma parte de ctest; se lanza a
// mano.
//
// Uso: backlinedsp-ws124-capture <directorio-de-salida>

#include "CaptureLanguage.h"
#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"

#include <iostream>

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

SessionModel demoSession()
{
    auto s = makeSession();
    s.name = "Directo sala A";
    s.channels[0].name = "Voz principal";
    s.channels[1].name = "Bajo DI";
    s.plugins[0].label = "EQ voz";
    s.plugins[1].label = "Din\xC3\xA1mica voz";
    s.plugins[2].label = "Comp bajo";
    s.plugins[3].label = "EQ bajo";
    s.plugins[4].label = "Reverb sala";
    makeParallel(s.channels[1]);
    return s;
}

struct Rig
{
    explicit Rig(Density d)
        : engine(std::make_unique<MockEngine>(demoSession(), EditionLimits::unlimited())), view(*engine)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1280, d == Density::Touch ? 820 : 720);
        engine->setListener([this](const RackChange&) { view.refresh(); });
    }
    ~Rig()
    {
        engine->setListener({});
    }
    NodeId firstOf(ChainNodeKind kind) const
    {
        for (const auto& n : view.state().nodes)
            if (n.kind == kind)
                return n.id;
        return {};
    }
    void longPress(NodeId id)
    {
        Hit hit;
        hit.kind = HitKind::Node;
        hit.node = id;
        view.canvas().triggerLongPress(hit);
    }
    std::unique_ptr<MockEngine> engine;
    ChainView view;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-346: BACKLINEDSP_TEST_LANG=en saca la hoja «?» en
                                                           // inglés
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws124-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile(name + ".png"); };

    for (const Density d : {Density::Normal, Density::Touch})
    {
        const juce::String tag = d == Density::Touch ? "tactil" : "normal";

        // Globo de la pulsacion larga sobre una Suma y sobre un Envio (Bajo DI, en paralelo, con un envio al bus)
        {
            Rig r(d);
            r.view.setChannel(ch(2));
            r.engine->addSend(ch(2), SendTarget::toBus(ch(3)), false);
            r.engine->addSumNode(ch(2)); // WS-203: la unión se crea por la fuente
            r.view.refresh();
            r.longPress(r.firstOf(ChainNodeKind::Sum));
            save(r.view, file("05-01-globo-suma-" + tag));
            // WS-346 (ronda 3): el envío y el fader ya no son nodos del lienzo (WS-163 b, están en la columna): la
            // pulsación larga sobre ellos no enseñaba ningún globo y sus capturas «05-02» y «05-03» salían sin ayuda.
        }
        // Globo del cable key (sidechain)
        {
            Rig r(d);
            r.engine->connect(ch(2), epOther(1), epPlugin(3), InputPort::Sidechain);
            r.view.setChannel(ch(2));
            for (std::size_t i = 0; i < r.view.state().edges.size(); ++i)
                if (r.view.state().edges[i].port == InputPort::Sidechain)
                {
                    Hit hit;
                    hit.kind = HitKind::Edge;
                    hit.edge = static_cast<int>(i);
                    r.view.canvas().triggerLongPress(hit);
                    break;
                }
            save(r.view, file("05-04-globo-sidechain-" + tag));
        }
        // Franja de detalle: el nodo Suma seleccionado y el envio seleccionado
        {
            Rig r(d);
            r.view.setChannel(ch(2));
            r.engine->addSend(ch(2), SendTarget::toBus(ch(3)), false);
            r.engine->addSumNode(ch(2)); // WS-203: la unión se crea por la fuente
            r.view.refresh();
            r.view.selectNode(r.firstOf(ChainNodeKind::Sum));
            save(r.view, file("05-05-franja-suma-" + tag));
            // (WS-346, ronda 3: se quitó «05-06-franja-envio»: el envío no es un nodo y seleccionarlo no abría franja.)
        }
        // Hoja «?»
        {
            Rig r(d);
            r.view.setChannel(ch(2));
            r.view.openHelpSheet();
            save(r.view, file("05-07-hoja-tipos-" + tag));
        }
        // Estado vacio: Guitarra no tiene plugins
        {
            Rig r(d);
            r.view.setChannel(ch(4));
            save(r.view, file("05-08-estado-vacio-" + tag));
        }
    }
    return 0;
}
