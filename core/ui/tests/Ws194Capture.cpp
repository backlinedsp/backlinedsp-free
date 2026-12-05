// WS-194: capturas SIN ventana de la ayuda de la Cadena en modo «?»: la burbuja explica el nodo o el cable señalado y,
// sólo sobre el fondo, da el texto general del lienzo. También la Cadena fuera del modo con el puntero sobre un nodo
// (no sale burbuja). La burbuja es un componente hijo de la vista: se pinta en una imagen, sin crear ninguna ventana de
// escritorio, sin abrir dispositivos y sin simular entrada del sistema.
// Uso: backlinedsp-ws194-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <functional>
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

/// Rectángulo de `c` que se ve de verdad dentro de `root` (recortado por todos sus ancestros).
juce::Rectangle<int> visibleIn(juce::Component& root, juce::Component& c)
{
    auto r = c.getLocalBounds();
    const juce::Component* p = &c;
    while (p != &root && p->getParentComponent() != nullptr)
    {
        auto* parent = p->getParentComponent();
        r = (r + p->getPosition()).getIntersection(parent->getLocalBounds());
        p = parent;
    }
    return p == &root ? r : juce::Rectangle<int>();
}

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> pos)
{
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(), juce::ModifierKeys(),
                            1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, pos.toFloat(), now, 1, false);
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
        rack->setVisible(
            true); // sin ventana: sólo la marca, para que el modo ayuda encuentre el control bajo el puntero
        rack->showMode(Mode::Chain);
        chain = rack->chainView();
        (void)engine->addBus("Bus de prueba", 2);
        ChannelId bus;
        for (const auto& c : engine->state().channels)
            if (c.bus)
                bus = c.id;
        const auto first = engine->state().channels[0].id;
        (void)engine->addSend(first, SendTarget::toBus(bus), false);
        chain->setChannel(first);
        (void)engine->addSumNode(first); // WS-203: sin botón «Suma»
        chain->refresh();
    }

    /// Un punto (coordenadas del Rack) sobre el propio lienzo donde `want` acepta lo que hay.
    bool pointOnCanvas(const std::function<bool(const Hit&)>& want, juce::Point<int>& out)
    {
        auto& canvas = chain->canvas();
        const auto visible = visibleIn(*rack, canvas);
        for (int y = visible.getY(); y < visible.getBottom(); y += 3)
            for (int x = visible.getX(); x < visible.getRight(); x += 3)
            {
                const juce::Point<int> p{x, y};
                if (help::ownerOf(rack->getComponentAt(p)) != &canvas)
                    continue;
                const auto local = canvas.getLocalPoint(rack.get(), p);
                if (want(canvas.hitAt({local.x, local.y})))
                {
                    out = p;
                    return true;
                }
            }
        return false;
    }

    /// Desplaza hasta el primer nodo de ese tipo y devuelve un punto sobre él.
    bool pointOnNode(ChainNodeKind kind, juce::Point<int>& out)
    {
        for (const auto& n : chain->state().nodes)
            if (n.kind == kind)
            {
                if (const auto* box = chain->canvas().geometry().find(n.id))
                    chain->scrollTo(std::max(0, box->rect.x - 20), std::max(0, box->rect.y - 20));
                const auto id = n.id;
                return pointOnCanvas([id](const Hit& h)
                                     { return h.kind != HitKind::None && h.kind != HitKind::Edge && h.node == id; },
                                     out);
            }
        return false;
    }

    /// Entra en el modo «?», pasa el puntero por `p` y guarda la imagen.
    void pointAndSave(juce::Point<int> p, const juce::File& file)
    {
        rack->setHelpMode(true);
        auto& layer = rack->helpLayer();
        layer.mouseMove(mouseAt(layer, p));
        std::cout << (layer.bubbleVisible() ? "burbuja: " : "SIN BURBUJA: ")
                  << layer.bubbleText().replace("\n", " | ").toStdString() << "\n";
        save(*rack, file);
        rack->setHelpMode(false);
    }

    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChainView* chain = nullptr;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws194-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    int failures = 0;

    // Longitud (caracteres) de la burbuja por punto de cada tipo de nodo y de los cables, con un nombre normal.
    {
        ChainState state;
        state.valid = true;
        const std::pair<ChainNodeKind, const char*> kinds[] = {{ChainNodeKind::Input, "Entrada"},
                                                               {ChainNodeKind::External, "Otro canal"},
                                                               {ChainNodeKind::Plugin, "Compresor voz"},
                                                               {ChainNodeKind::Sum, "Suma 1"},
                                                               {ChainNodeKind::Send, "-> Bus de prueba"},
                                                               {ChainNodeKind::Pre, "Pre"},
                                                               {ChainNodeKind::Trim, "Trim"},
                                                               {ChainNodeKind::Output, "Salida"}};
        for (const auto& [kind, label] : kinds)
        {
            ChainNodeView n;
            n.kind = kind;
            n.label = label;
            std::cout << "longitud nodo " << label << ": " << utf8Length(nodeHoverText(n, false)) << std::endl;
            state.nodes.push_back(n);
        }
        ChainEdgeView e;
        e.from = state.nodes[0].id;
        e.to = state.nodes[2].id;
        std::cout << "longitud cable: " << utf8Length(edgeHoverText(state, e)) << std::endl;
        e.port = InputPort::Sidechain;
        std::cout << "longitud cable sidechain: " << utf8Length(edgeHoverText(state, e)) << std::endl;
    }

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const juce::String tag = density == Density::Touch ? "tactil" : "normal";
        const auto file = [&](const char* name) { return out.getChildFile(juce::String(name) + "-" + tag + ".png"); };
        juce::Point<int> p;
        {
            Rig rig(density);
            if (rig.pointOnNode(ChainNodeKind::Plugin, p))
                rig.pointAndSave(p, file("10-ayuda-sobre-plugin"));
            else
                ++failures;
        }
        {
            Rig rig(density);
            if (rig.pointOnNode(ChainNodeKind::Sum, p))
                rig.pointAndSave(p, file("11-ayuda-sobre-suma"));
            else
                ++failures;
        }
        {
            Rig rig(density);
            if (rig.pointOnNode(ChainNodeKind::Send, p))
                rig.pointAndSave(p, file("12-ayuda-sobre-envio"));
            else
                ++failures;
        }
        {
            Rig rig(density);
            if (rig.pointOnCanvas([](const Hit& h) { return h.kind == HitKind::Edge && h.edge >= 0; }, p))
                rig.pointAndSave(p, file("13-ayuda-sobre-cable"));
            else
                ++failures;
        }
        {
            Rig rig(density);
            if (rig.pointOnCanvas([](const Hit& h) { return h.kind == HitKind::None; }, p))
                rig.pointAndSave(p, file("14-ayuda-sobre-fondo"));
            else
                ++failures;
        }
        {
            // Fuera del modo «?»: el puntero sobre un nodo no enseña nada, ni tras esperar más que el antiguo retardo.
            Rig rig(density);
            if (rig.pointOnNode(ChainNodeKind::Plugin, p))
            {
                auto& canvas = rig.chain->canvas();
                const auto local = canvas.getLocalPoint(rig.rack.get(), p);
                canvas.mouseMove(mouseAt(canvas, local));
                juce::MessageManager::getInstance()->runDispatchLoopUntil(700);
                std::cout << "fuera del modo: burbuja=" << rig.rack->helpLayer().bubbleVisible() << "\n";
                if (rig.rack->helpLayer().bubbleVisible())
                    ++failures;
                save(*rig.rack, file("15-fuera-del-modo-sin-burbuja"));
            }
            else
                ++failures;
        }
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
