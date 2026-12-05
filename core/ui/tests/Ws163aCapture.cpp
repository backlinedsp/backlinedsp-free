// WS-163 (a): capturas SIN ventana del lienzo de la Consola: un canal lineal como una fila (Entrada, plugins, «Fader
// ▸»), un canal con dos ramas (⊕ con «2 ramas · PDC» sobre el fin de canal), la unión del motor como punto, la Entrada
// editable («Ent 1 ▾», la lista, el aviso al cambiar el ancho), SHOW, un bus (sin selector, con los envíos que le
// llegan), el panel interino del fin de canal y los estados del plugin en el lienzo nuevo. La vista se pinta en una
// imagen: no se crea ninguna ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna entrada.
// Uso: backlinedsp-ws163a-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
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

/// «Voz» (1, lineal), «Bajo» (2, dos ramas en paralelo), «Bus FX» (3) y «Guitarra» (4, sin plugins).
SessionModel liveSession()
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    return s;
}

struct Rig
{
    Rig(Density d, int width, int height, ChannelId channel)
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
        chain->setChannel(channel);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChainView* chain = nullptr;
};

std::string optionId(Rig& rig, ChannelId channel, const std::vector<int>& ports)
{
    const auto* view = viewOf(rig.engine->state(), channel);
    if (view == nullptr)
        return {};
    const auto options = patchOptions(rig.engine->state(), *view, true);
    for (std::size_t i = 0; i < options.size(); ++i)
        if (options[i].ports == ports)
            return "patch:" + std::to_string(i);
    return {};
}

void describe(Rig& rig, const char* title)
{
    const auto& st = rig.chain->state();
    std::cout << title << ": nodos = ";
    for (const auto& n : st.nodes)
        std::cout << "[" << n.label << "] ";
    std::cout << "| ancho del lienzo " << rig.chain->geometry().width << " x " << rig.chain->geometry().height << " px";
    if (auto* cell = rig.chain->canvas().patchCellFor(inNode(st.channel.value)))
        std::cout << " | selector \"" << cell->displayText().toStdString() << "\" " << cell->getWidth() << "x"
                  << cell->getHeight() << " px";
    for (const auto& n : st.nodes)
        if (hasJoin(n))
            std::cout << " | \xE2\x8A\x95 \"" << joinCaption(st, n) << "\" en [" << n.label << "]";
    std::cout << "\n";
}

/// Unión del motor (un Sum) entre dos ramas y el fin de canal, a mano: In -> pl3 / pl4 -> Sum -> Pre, con el PDC.
ChainState sumState()
{
    ChainState st;
    st.valid = true;
    st.channel = ch(2);
    st.position = 2;
    st.name = "Bajo";
    st.freeForm = true;
    const auto node = [](NodeId id, ChainNodeKind kind, const char* label, int col, int row)
    {
        ChainNodeView n;
        n.id = id;
        n.kind = kind;
        n.label = label;
        n.column = col;
        n.row = row;
        return n;
    };
    const NodeId sum = makeNodeId(NodeSpace::Host, 1);
    auto s = node(sum, ChainNodeKind::Sum, "x", 2, 0);
    st.nodes = {node(inNode(2), ChainNodeKind::Input, "Entrada", 0, 0),
                node(plNode(3), ChainNodeKind::Plugin, "Comp bajo", 1, 0),
                node(plNode(4), ChainNodeKind::Plugin, "EQ bajo", 1, 1), s,
                node(preNode(2), ChainNodeKind::Pre, "Fader", 3, 0)};
    st.nodes[0].badge = "Ent 2";
    st.nodes[1].plugin = pl(3);
    st.nodes[1].format = "VST3";
    st.nodes[1].latencyMs = 1.3f;
    st.nodes[2].plugin = pl(4);
    st.nodes[2].format = "VST3";
    st.nodes[2].latencyMs = 2.7f;
    st.nodes[4].badge = "Sal 1-2";
    st.edges = {{inNode(2), plNode(3), InputPort::Main, false, 0.0f, 0.0f},
                {inNode(2), plNode(4), InputPort::Main, false, 0.0f, 0.0f},
                {plNode(3), sum, InputPort::Main, false, 1.3f, 1.4f},
                {plNode(4), sum, InputPort::Main, false, 2.7f, 0.0f},
                {sum, preNode(2), InputPort::Main, false, 2.7f, 0.0f}};
    st.columnCount = 4;
    st.rowCount = 2;
    return st;
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws163a-capture <directorio>\n";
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
            // 01: un canal lineal, una fila; tiene un envío (ya no es un bloque del lienzo)
            {
                Rig rig(density, size.first, size.second, ch(1));
                rig.engine->addSend(ch(1), SendTarget::toBus(ch(3)), false);
                rig.chain->refresh();
                describe(rig, "01 lineal");
                save(*rig.rack, file("01-lineal"));
            }
            // 02: dos ramas: ⊕ sobre el fin de canal
            {
                Rig rig(density, size.first, size.second, ch(2));
                describe(rig, "02 dos ramas");
                save(*rig.rack, file("02-dos-ramas"));
            }
        }
        const auto file = [&](const char* name) { return out.getChildFile(juce::String(name) + "-" + tag + ".png"); };

        // 03: la unión del motor como punto ⊕ con su rótulo y el PDC (a mano: la fuente simulada no crea uniones
        // sueltas con cables) y el fin de canal sin envíos ni fader ni salida
        {
            ChainCanvas canvas;
            canvas.setStyle(Theme(ThemeMode::Dark), density);
            const auto state = consoleCanvas(sumState());
            canvas.setState(state);
            canvas.setSize(canvas.contentWidth(), canvas.contentHeight());
            std::cout << "03 union: lienzo " << canvas.contentWidth() << "x" << canvas.contentHeight() << " px\n";
            save(canvas, file("03-union-punto"));
        }

        Rig rig(density, 1366, 768, ch(1));
        // 04: la lista de entradas abierta desde «Ent 1 ▾»
        auto* cell = rig.chain->canvas().patchCellFor(inNode(1));
        if (cell == nullptr)
        {
            ++failures;
            continue;
        }
        cell->onClick();
        save(*rig.rack, file("04-entrada-lista"));
        // 05: mono -> estéreo: el aviso antes
        if (!rig.chain->chooseEntry(optionId(rig, ch(1), {1, 2})) || !rig.chain->overlayOpen())
            ++failures;
        std::cout << "05 aviso: \"" << rig.chain->choicePanel().message().toStdString() << "\"\n";
        save(*rig.rack, file("05-aviso-ancho"));
        // 06: confirmado: «Ent 1-2 ▾»
        if (!rig.chain->chooseEntry("apply"))
            ++failures;
        describe(rig, "06 estereo");
        save(*rig.rack, file("06-entrada-estereo"));

        // 07: SHOW: el selector atenuado y la lista con el motivo
        rig.engine->setShowMode(true);
        rig.chain->refresh();
        rig.chain->canvas().patchCellFor(inNode(1))->onClick();
        save(*rig.rack, file("07-show-lista"));
        rig.chain->closeOverlay();
        rig.engine->setShowMode(false);
        rig.chain->refresh();

        // 08: un bus (sin selector de Entrada, con los envíos que le llegan: como hasta la parte c)
        rig.engine->addSend(ch(1), SendTarget::toBus(ch(3)), false);
        rig.engine->addSend(ch(4), SendTarget::toBus(ch(3)), true);
        rig.chain->setChannel(ch(3));
        describe(rig, "08 bus");
        save(*rig.rack, file("08-bus"));

        // 09: el fin de canal seleccionado: fader, salida y envíos (panel interino hasta la columna de la parte b)
        rig.chain->setChannel(ch(1));
        rig.engine->setTrimDb(ch(1), -3.0f);
        rig.chain->refresh();
        rig.chain->selectNode(preNode(1));
        save(*rig.rack, file("09-fin-de-canal-panel"));
        // 10: y un envío elegido desde ahí
        if (!rig.chain->state().sends.empty())
            rig.chain->selectNode(rig.chain->state().sends.front().id);
        save(*rig.rack, file("10-envio-panel"));
    }

    // 11: los estados del plugin en el lienzo nuevo (Entrada con selector, módulos y fin de canal), sin motor
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const juce::String tag = density == Density::Touch ? "tactil" : "normal";
        ChainState st;
        st.valid = true;
        st.channel = ch(1);
        st.freeForm = true;
        st.columnCount = 4;
        st.rowCount = 2;
        const auto plug = [](std::uint32_t n, const char* label, int col, int row)
        {
            ChainNodeView v;
            v.id = plNode(n);
            v.kind = ChainNodeKind::Plugin;
            v.plugin = pl(n);
            v.label = label;
            v.column = col;
            v.row = row;
            v.format = "VST3";
            return v;
        };
        ChainNodeView input;
        input.id = inNode(1);
        input.kind = ChainNodeKind::Input;
        input.label = "Entrada";
        input.badge = "Ent 3 \xC2\xB7 no disponible";
        input.column = 0;
        input.row = 0;
        auto bypass = plug(1, "En bypass", 1, 0);
        bypass.bypass = true;
        auto loading = plug(2, "Cargando", 2, 0);
        auto failed = plug(3, "Fallido", 1, 1);
        auto missing = plug(4, "Ausente", 2, 1);
        missing.missing = true;
        auto limit = plug(5, "Limite de Free", 3, 0);
        ChainNodeView end;
        end.id = preNode(1);
        end.kind = ChainNodeKind::Pre;
        end.label = "Fader \xE2\x96\xB8";
        end.badge = "Sal 3 \xC2\xB7 no disponible";
        end.column = 3;
        end.row = 1;
        st.nodes = {input, bypass, loading, failed, missing, limit, end};
        ChainCanvas canvas;
        canvas.setStyle(Theme(ThemeMode::Dark), density);
        canvas.stateLookup = [](const ChainNodeView& n) -> CardState
        {
            if (n.plugin == pl(2))
                return CardState::Loading;
            if (n.plugin == pl(3) || n.plugin == pl(4))
                return CardState::Failed;
            if (n.plugin == pl(5))
                return CardState::Inactive;
            return CardState::Active;
        };
        canvas.setState(st);
        canvas.setSize(canvas.contentWidth(), canvas.contentHeight());
        save(canvas, out.getChildFile("11-estados-plugin-" + tag + ".png"));
    }

    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
