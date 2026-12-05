// WS-163 (a): el lienzo de la Cadena como una consola. Lógica pura y motor simulado (MockEngine), sin JUCE: la
// proyección `consoleCanvas` (lo de dentro del canal: Entrada -> plugins y ramas -> fin de canal), los puntos ⊕ (unión
// y toda entrada con dos o más cables, con «N ramas» y el retardo del PDC), la geometría por tipo de nodo (la unión es
// un punto, el fin de canal es estrecho) y su impacto, y la Entrada editable (opciones de patch, aviso al cambiar el
// ancho). Nombres de TEST_CASE sólo ASCII; etiqueta [ws163a].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ChainNodeHelp.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>
#include <string>

using namespace chain_test;

namespace
{
using K = ChainNodeKind;

int countKind(const ChainState& st, K kind)
{
    return static_cast<int>(
        std::count_if(st.nodes.begin(), st.nodes.end(), [kind](const ChainNodeView& n) { return n.kind == kind; }));
}

const ChainNodeView* firstOf(const ChainState& st, K kind)
{
    for (const auto& n : st.nodes)
        if (n.kind == kind)
            return &n;
    return nullptr;
}

/// Un canal de ChainTestSupport con un envío al bus «Bus FX» (el estado completo lleva Fader, Salida y un envío).
std::unique_ptr<MockEngine> engineWithSend()
{
    auto engine = makeEngine();
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    return engine;
}

/// El canal 2 en dos ramas (pl3 y pl4 en paralelo, a `pre`).
std::unique_ptr<MockEngine> branchedEngine()
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    return std::make_unique<MockEngine>(s, EditionLimits::unlimited());
}

/// Entrada, dos ramas, una unión del motor y el fin de canal, a mano: In -> pl3 / pl4 -> Sum -> Pre.
ChainState sumState()
{
    ChainState st;
    st.valid = true;
    st.channel = ch(2);
    st.position = 2;
    st.name = "Bajo";
    st.freeForm = true;
    const auto node = [](NodeId id, K kind, const char* label, int col, int row)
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
    auto s = node(sum, K::Sum, "x", 2, 0);
    s.inputs = 2;
    st.nodes = {node(inNode(2), K::Input, "Entrada", 0, 0), node(plNode(3), K::Plugin, "Comp bajo", 1, 0),
                node(plNode(4), K::Plugin, "EQ bajo", 1, 1), s, node(preNode(2), K::Pre, "Fader", 3, 0)};
    st.nodes[1].plugin = pl(3);
    st.nodes[2].plugin = pl(4);
    st.edges = {{inNode(2), plNode(3), InputPort::Main, false, 0.0f, 0.0f},
                {inNode(2), plNode(4), InputPort::Main, false, 0.0f, 0.0f},
                {plNode(3), sum, InputPort::Main, false, 0.0f, 1.4f},
                {plNode(4), sum, InputPort::Main, false, 0.0f, 0.0f},
                {sum, preNode(2), InputPort::Main, false, 0.0f, 0.0f}};
    st.columnCount = 4;
    st.rowCount = 2;
    return st;
}
} // namespace

TEST_CASE("ws163a consoleCanvas: a linear channel is one row Input, plugins and end of channel, with no Fader, "
          "Output or send",
          "[ws163a][logic]")
{
    auto engine = engineWithSend();
    const auto full = engine->chainState(ch(1));
    // Precondición: el estado completo SÍ lleva los bloques que el lienzo ya no dibuja.
    REQUIRE(countKind(full, K::Trim) == 1);
    REQUIRE(countKind(full, K::Output) == 1);
    REQUIRE(countKind(full, K::Send) == 1);
    REQUIRE(countKind(full, K::Pre) == 1);
    REQUIRE(full.sends.size() == 1);
    const auto fullEdges = full.edges.size();

    const auto canvas = consoleCanvas(full);
    CHECK(countKind(canvas, K::Trim) == 0);
    CHECK(countKind(canvas, K::Output) == 0);
    CHECK(countKind(canvas, K::Send) == 0);
    CHECK(countKind(canvas, K::Sum) == 0);
    CHECK(countKind(canvas, K::Input) == 1);
    CHECK(countKind(canvas, K::Plugin) == 2);
    CHECK(countKind(canvas, K::Pre) == 1);
    CHECK(canvas.nodes.size() == 4);
    // Un canal lineal se lee como una fila: todo en la fila 0 y una columna por nodo.
    for (const auto& n : canvas.nodes)
        CHECK(n.row == 0);
    CHECK(canvas.rowCount == 1);
    CHECK(canvas.columnCount == 4);
    // Cables: Entrada -> EQ voz -> Comp voz -> fin de canal; ninguno fijo (los fijos eran pre->fader->salida y las
    // tomas).
    CHECK(canvas.edges.size() == 3);
    CHECK(fullEdges > canvas.edges.size());
    for (const auto& e : canvas.edges)
        CHECK_FALSE(e.fixed);
    // Lo que ya no es un nodo sigue ahí para el panel y la latencia.
    CHECK(canvas.sends == full.sends);
    CHECK(canvas.totalLatencyMs == full.totalLatencyMs);
    CHECK(canvas.compensationMs == full.compensationMs);
    CHECK(canvas.channel == full.channel);
    CHECK(canvas.valid);
    // No muta el estado completo: la latencia, el informe y los envíos siguen leyéndolo.
    CHECK(engine->chainState(ch(1)).nodes.size() == full.nodes.size());
}

TEST_CASE("ws163a consoleCanvas: the end of channel is the Pre node renamed Fader with the output port as badge",
          "[ws163a][logic]")
{
    auto engine = makeEngine();
    auto full = engine->chainState(ch(1));
    for (auto& n : full.nodes)
        if (n.kind == K::Output)
            n.badge = "Sal 1-2"; // lo que pone `enrichChainNodes`
    const auto canvas = consoleCanvas(full);
    const auto* end = firstOf(canvas, K::Pre);
    REQUIRE(end != nullptr);
    CHECK(end->id == preNode(1));
    CHECK(end->label == "Fader \xE2\x96\xB8"); // «Fader ▸»
    CHECK(end->label == endOfChannelLabel());
    CHECK(end->badge == "Sal 1-2");
    CHECK(nodeMetaText(canvas, *end) == "SALIDA \xC2\xB7 Sal 1-2");
    CHECK(kindText(K::Pre) == "SALIDA"); // WS-214: antes «FIN»
    // En el lienzo el fin de canal es la última columna.
    for (const auto& n : canvas.nodes)
        CHECK(n.column <= end->column);
}

TEST_CASE("ws163a consoleCanvas: a channel with two branches gets one join dot at the end of channel with 2 ramas",
          "[ws163a][logic]")
{
    auto engine = branchedEngine();
    const auto canvas = consoleCanvas(engine->chainState(ch(2)));
    const auto* end = firstOf(canvas, K::Pre);
    REQUIRE(end != nullptr);
    CHECK(end->inputs == 2);
    CHECK(hasJoin(*end));
    // Las ramas de Comp bajo (1,3 ms) y EQ bajo (2,7 ms): el PDC retrasa 1,4 ms la primera.
    CHECK(joinCaption(canvas, *end) == "2 ramas \xC2\xB7 PDC +1,4 ms");
    int joins = 0;
    for (const auto& n : canvas.nodes)
    {
        if (hasJoin(n))
            ++joins;
        if (n.kind == K::Plugin)
        {
            CHECK(n.inputs == 1);
            CHECK_FALSE(hasJoin(n));
            CHECK(joinCaption(canvas, n).empty());
        }
    }
    CHECK(joins == 1); // un solo ⊕ en el canal
    CHECK(canvas.rowCount == 2);
    // Un canal lineal no lleva ⊕.
    auto linear = makeEngine();
    const auto lin = consoleCanvas(linear->chainState(ch(1)));
    for (const auto& n : lin.nodes)
        CHECK_FALSE(hasJoin(n));
}

TEST_CASE("ws163a consoleCanvas: a plugin that receives two cables on its main input also carries the join and its "
          "label sits above it",
          "[ws163a][logic]")
{
    // Routing libre sin unión: In -> pl3, In -> pl4, pl4 -> pl3 y pl3 -> fin de canal. «Comp bajo» (pl3) recibe dos
    // cables por su puerto principal y los suma (toda entrada con dos o más cables es un ⊕).
    auto session = makeSession();
    session.channels[1].routing = {link(epIn(), epPlugin(3)), link(epIn(), epPlugin(4)), link(epPlugin(4), epPlugin(3)),
                                   link(epPlugin(3), epPre())};
    MockEngine engine(session, EditionLimits::unlimited());
    const auto st = consoleCanvas(engine.chainState(ch(2)));
    const auto* comp = st.findNode(plNode(3));
    const auto* eq = st.findNode(plNode(4));
    REQUIRE((comp != nullptr && eq != nullptr));
    CHECK(comp->inputs == 2);
    CHECK(hasJoin(*comp));
    CHECK(joinCaption(st, *comp).rfind("2 ramas", 0) == 0);
    CHECK(eq->inputs == 1);
    CHECK_FALSE(hasJoin(*eq));
    CHECK(firstOf(st, K::Pre)->inputs == 1);
    CHECK_FALSE(hasJoin(*firstOf(st, K::Pre)));
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const int ctl = controlHeight(density);
        const auto g = computeChainGeometry(st, density, 1.0);
        const auto* box = g.find(plNode(3));
        REQUIRE(box != nullptr);
        const int labelH = ctl / 2 - 2;
        const IRect r = joinLabelRect(st, *box, labelH, false);
        REQUIRE_FALSE(r.empty());
        CHECK(r.x == box->rect.x); // alineado con la caja del plugin
        CHECK(r.w == box->rect.w);
        CHECK(r.bottom() <= box->rect.y);
        for (const auto& other : g.boxes)
        {
            const bool overlap = r.x < other.rect.right() && other.rect.x < r.right() && r.y < other.rect.bottom() &&
                                 other.rect.y < r.bottom();
            CHECK_FALSE(overlap);
        }
        CHECK(joinLabelRect(st, *g.find(plNode(4)), labelH, false).empty());
    }
}

TEST_CASE("ws163a consoleCanvas: an engine join (Sum) stays a node and is a join dot; a cable that went to the Fader "
          "now reaches the end of channel",
          "[ws163a][logic]")
{
    auto full = sumState();
    // Se añaden los bloques de dentro de la mesa que el lienzo quita, y un cable directo al Fader.
    ChainNodeView trim;
    trim.id = trimNode(2);
    trim.kind = K::Trim;
    trim.column = 4;
    ChainNodeView out;
    out.id = outNode(2);
    out.kind = K::Output;
    out.column = 5;
    full.nodes.push_back(trim);
    full.nodes.push_back(out);
    full.edges.push_back({preNode(2), trimNode(2), InputPort::Main, true, 0.0f, 0.0f});
    full.edges.push_back({trimNode(2), outNode(2), InputPort::Main, true, 0.0f, 0.0f});
    full.edges.push_back({plNode(4), trimNode(2), InputPort::Main, false, 0.0f, 0.0f});
    full.columnCount = 6;

    const auto canvas = consoleCanvas(full);
    const auto* sum = firstOf(canvas, K::Sum);
    REQUIRE(sum != nullptr);
    CHECK(hasJoin(*sum));
    CHECK(sum->inputs == 2);
    CHECK(sum->label == "\xE2\x8A\x95 2 ramas");
    CHECK(joinCaption(canvas, *sum) == "2 ramas \xC2\xB7 PDC +1,4 ms");
    // El cable pl4 -> Fader llega al fin de canal (no se pierde ni cuelga) y no es fijo.
    bool toEnd = false;
    for (const auto& e : canvas.edges)
        if (e.from == plNode(4) && e.to == preNode(2))
        {
            toEnd = true;
            CHECK_FALSE(e.fixed);
        }
    CHECK(toEnd);
    CHECK(firstOf(canvas, K::Pre)->inputs == 2); // la unión y pl4
    CHECK(countKind(canvas, K::Trim) == 0);
    CHECK(countKind(canvas, K::Output) == 0);
    CHECK(canvas.columnCount == 4);
    // Ningún cable cuelga de un nodo que ya no existe.
    for (const auto& e : canvas.edges)
    {
        CHECK(canvas.findNode(e.from) != nullptr);
        CHECK(canvas.findNode(e.to) != nullptr);
    }
}

TEST_CASE("ws163a consoleCanvas: the sends that reach a bus are no longer blocks or cables of the canvas (part c)",
          "[ws163a][logic]")
{
    auto engine = makeEngine();
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    REQUIRE(engine->addSend(ch(4), SendTarget::toBus(ch(3)), true) == CommandResult::Ok);
    const auto full = engine->chainState(ch(3));
    REQUIRE(countKind(full, K::External) == 2);
    const auto canvas = consoleCanvas(full);
    CHECK(canvas.isBus);
    // WS-163 (c): antes 2 bloques «Envío de 1 Voz (post)» y «Envío de 4 Guitarra (pre)» y 2 cables fijos a la Entrada;
    // ahora los dos envíos se leen en «RECIBE DE» de la Entrada (panel «Recibe de»).
    CHECK(countKind(canvas, K::External) == 0);
    CHECK(countKind(canvas, K::Input) == 1);
    CHECK(countKind(canvas, K::Pre) == 1);
    int fixed = 0;
    for (const auto& e : canvas.edges)
        fixed += e.fixed ? 1 : 0;
    CHECK(fixed == 0);
}

TEST_CASE("ws163a consoleCanvas: an invalid state and an empty channel project without failing", "[ws163a][logic]")
{
    ChainState none;
    const auto a = consoleCanvas(none);
    CHECK_FALSE(a.valid);
    CHECK(a.nodes.empty());

    auto session = makeSession();
    session.channels[3].chain.clear(); // «Guitarra» sin plugins
    MockEngine engine(session, EditionLimits::unlimited());
    const auto empty = consoleCanvas(engine.chainState(ch(4)));
    CHECK(countKind(empty, K::Plugin) == 0);
    CHECK(countKind(empty, K::Input) == 1);
    CHECK(countKind(empty, K::Pre) == 1);
    CHECK(empty.edges.size() == 1); // Entrada -> fin de canal
}

TEST_CASE("ws163a geometry: box size by kind and columns as wide as their widest node", "[ws163a][logic]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const int ctl = controlHeight(density);
        CHECK(nodeBoxWidth(K::Plugin, ctl) == 6 * ctl);
        CHECK(nodeBoxWidth(K::Input, ctl) == 6 * ctl);
        CHECK(nodeBoxWidth(K::Sum, ctl) == 2 * ctl);
        CHECK(nodeBoxWidth(K::Pre, ctl) == 5 * ctl);
        CHECK(nodeBoxHeight(K::Sum, ctl) == ctl);
        CHECK(nodeBoxHeight(K::Plugin, ctl) == 2 * ctl);
        CHECK(nodeBoxHeight(K::Pre, ctl) == 2 * ctl);

        const auto st = sumState();
        const auto g = computeChainGeometry(st, density, 1.0);
        const auto* in = g.find(inNode(2));
        const auto* comp = g.find(plNode(3));
        const auto* eq = g.find(plNode(4));
        const auto* sum = g.find(makeNodeId(NodeSpace::Host, 1));
        const auto* end = g.find(preNode(2));
        REQUIRE((in && comp && eq && sum && end));
        CHECK(sum->rect.w == 2 * ctl);
        CHECK(sum->rect.h == ctl);
        CHECK(end->rect.w == 5 * ctl);
        // La unión es un punto centrado en la fila (la fila mide 2 x ctl): su centro vertical es el de los plugins de
        // la fila.
        CHECK(sum->rect.y + sum->rect.h / 2 == comp->rect.y + comp->rect.h / 2);
        // Columnas contiguas sin solaparse y en orden.
        CHECK(in->rect.right() < comp->rect.x);
        CHECK(comp->rect.right() < sum->rect.x);
        CHECK(sum->rect.right() < end->rect.x);
        // El hueco entre columnas es el mismo (1,5 x ctl) aunque cambie el ancho de las cajas.
        CHECK(comp->rect.x - in->rect.right() == ctl * 3 / 2);
        CHECK(sum->rect.x - comp->rect.right() == ctl * 3 / 2);
        CHECK(end->rect.x - sum->rect.right() == ctl * 3 / 2);
        // Lo que se gana: la unión y el fin de canal ocupan menos que dos módulos de 6 x ctl.
        const int uniform = 2 * ctl + 4 * 6 * ctl + 3 * (ctl * 3 / 2);
        CHECK(g.width == 2 * ctl + 6 * ctl + 6 * ctl + 2 * ctl + 5 * ctl + 3 * (ctl * 3 / 2));
        CHECK(g.width < uniform);
        CHECK(g.width == end->rect.right() + ctl);
    }
}

TEST_CASE("ws163a geometry: the join dot has a touch zone in the middle and the ports on its sides, all at least 44 or "
          "56 px",
          "[ws163a][logic][touch]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const double zoom : {1.0, 1.25, 1.5})
        {
            const int ctl = controlHeight(density);
            const auto g = computeChainGeometry(sumState(), density, zoom);
            const auto* sum = g.find(makeNodeId(NodeSpace::Host, 1));
            REQUIRE(sum != nullptr);
            INFO("densidad " << static_cast<int>(density) << " zoom " << zoom);
            CHECK(sum->menuButton.empty()); // un punto no lleva «...»
            CHECK(sum->rect.w >= 2 * ctl);
            CHECK(sum->rect.h >= ctl);
            // La zona de toque propia del punto (entre las dos zonas de puerto) mide al menos un objetivo táctil.
            const int middle = sum->outZone.x - sum->inMainZone.right();
            CHECK(middle >= ctl * 9 / 10); // la caja mide 2 x ctl y cada puerto se come media zona de cada lado
            CHECK(sum->inMainZone.w >= ctl);
            CHECK(sum->outZone.w >= ctl);
            CHECK(sum->inMainZone.h >= ctl);
            CHECK(sum->outZone.h >= ctl);
            // Impacto: el centro del punto es el punto (Node); sus lados, los puertos.
            const IPoint centre{sum->rect.x + sum->rect.w / 2, sum->rect.y + sum->rect.h / 2};
            const auto st = sumState();
            CHECK(hitTest(st, g, centre, 6).kind == HitKind::Node);
            CHECK(hitTest(st, g, centre, 6).node == sum->id);
            CHECK(hitTest(st, g, {sum->rect.x + 2, centre.y}, 6).kind == HitKind::InPortMain);
            CHECK(hitTest(st, g, {sum->rect.right() - 2, centre.y}, 6).kind == HitKind::OutPort);
        }
}

TEST_CASE("ws163a geometry: the end of channel has a node box of 2 x ctl tall and no menu or output zone",
          "[ws163a][logic][touch]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const int ctl = controlHeight(density);
        const auto g = computeChainGeometry(sumState(), density, 1.0);
        const auto* end = g.find(preNode(2));
        REQUIRE(end != nullptr);
        CHECK(end->rect.h >= 2 * ctl);
        CHECK(end->menuButton.empty()); // antes «Nuevo envío pre-fader…»; los envíos salen del lienzo
        CHECK(end->outZone.empty());
        CHECK(end->inMainZone.w >= ctl);
        CHECK(end->inMainZone.h >= ctl);
        CHECK_FALSE(hasNodeMenu(K::Pre));
        CHECK_FALSE(hasNodeMenu(K::Trim));
        CHECK(hasNodeMenu(K::Sum));
        CHECK(hasNodeMenu(K::Plugin));
    }
}

TEST_CASE("ws163a geometry: the join label sits above its node without touching any other box", "[ws163a][logic]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const double zoom : {1.0, 1.25, 1.5})
        {
            const int ctl = controlHeight(density);
            auto base = sumState();
            // Dos cables en el fin de canal (la unión y pl4): también lleva ⊕.
            base.edges.push_back({plNode(4), preNode(2), InputPort::Main, false, 0.0f, 0.0f});
            const auto st = consoleCanvas(base);
            const auto g = computeChainGeometry(st, density, zoom);
            const int labelH = std::max(static_cast<int>(std::lround(ctl / 2.0 * zoom)) - 2, 12);
            int labelled = 0;
            for (const auto& box : g.boxes)
            {
                const auto* node = st.findNode(box.id);
                REQUIRE(node != nullptr);
                const IRect r = joinLabelRect(st, box, labelH, false);
                if (!hasJoin(*node) || node->kind == K::Pre)
                {
                    CHECK(r.empty());
                    if (node->kind == K::Pre)
                    {
                        // El fin de canal lo dice dentro de su caja, en la línea de estado.
                        CHECK(nodeStatus(st, *node).text == joinCaption(st, *node));
                        CHECK(nodeStatus(st, *node).text == "2 ramas");
                    }
                    continue;
                }
                ++labelled;
                INFO("densidad " << static_cast<int>(density) << " zoom " << zoom << " nodo " << box.id.value);
                REQUIRE_FALSE(r.empty());
                CHECK(r.h == labelH);
                CHECK(r.bottom() <= box.rect.y); // encima de su caja
                CHECK(r.y >= 0);
                for (const auto& other : g.boxes)
                {
                    const bool overlap = r.x < other.rect.right() && other.rect.x < r.right() &&
                                         r.y < other.rect.bottom() && other.rect.y < r.bottom();
                    CHECK_FALSE(overlap);
                }
                CHECK(joinLabelRect(st, box, labelH, true).empty()); // en la vista general no hay rótulos
            }
            CHECK(labelled == 1); // la unión (el fin de canal, que también suma, lo dice dentro de su caja)
        }
}

TEST_CASE("ws163a geometry: the Input of a channel has a selector cell of at least one touch target, a bus does not",
          "[ws163a][logic][touch]")
{
    auto engine = makeEngine();
    for (const auto density : {Density::Normal, Density::Touch})
        for (const double zoom : {1.0, 1.25, 1.5})
        {
            const int ctl = controlHeight(density);
            const auto st = consoleCanvas(engine->chainState(ch(1)));
            const auto g = computeChainGeometry(st, density, zoom);
            const auto* in = g.find(inNode(1));
            REQUIRE(in != nullptr);
            INFO("densidad " << static_cast<int>(density) << " zoom " << zoom);
            REQUIRE_FALSE(in->patchCell.empty());
            CHECK(in->patchCell.h >= ctl);
            CHECK(in->patchCell.w >= 2 * ctl);
            // Dentro del nodo y sin pisar el puerto de salida ni la banda del tipo.
            CHECK(in->patchCell.x >= in->rect.x);
            CHECK(in->patchCell.right() <= in->outZone.x);
            CHECK(in->patchCell.bottom() <= in->rect.bottom());
            CHECK(nodeParts(*in, false).header.bottom() <= in->patchCell.y);
            // Impacto: el centro del selector es el selector.
            const IPoint centre{in->patchCell.x + in->patchCell.w / 2, in->patchCell.y + in->patchCell.h / 2};
            CHECK(hitTest(st, g, centre, 6).kind == HitKind::PatchCell);
            CHECK(hitTest(st, g, centre, 6).node == inNode(1));
            // La banda del tipo sigue siendo el nodo.
            CHECK(hitTest(st, g, {in->rect.x + in->rect.w / 2, in->rect.y + 3}, 6).kind == HitKind::Node);
        }
    // Un bus no tiene Entrada física: sin selector. Tampoco en la vista general (zoom < 100 %).
    const auto bus = consoleCanvas(engine->chainState(ch(3)));
    const auto gb = computeChainGeometry(bus, Density::Normal, 1.0);
    REQUIRE(gb.find(inNode(3)) != nullptr);
    CHECK(gb.find(inNode(3))->patchCell.empty());
    const auto overview = computeChainGeometry(consoleCanvas(engine->chainState(ch(1))), Density::Normal, 0.5);
    CHECK(overview.find(inNode(1))->patchCell.empty());
}

TEST_CASE("ws163a fit: the Consola canvas is narrower than the old canvas and a linear channel is one row tall",
          "[ws163a][logic]")
{
    auto engine = engineWithSend(); // el estado completo lleva un envío debajo de la cadena: otra fila
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const auto full = engine->chainState(ch(1));
        const auto canvas = consoleCanvas(full);
        const auto gFull = computeChainGeometry(full, density, 1.0);
        const auto gCanvas = computeChainGeometry(canvas, density, 1.0);
        const int ctl = controlHeight(density);
        INFO("densidad " << static_cast<int>(density));
        CHECK(gCanvas.width < gFull.width);
        CHECK(gCanvas.height < gFull.height);
        CHECK(gCanvas.height == 2 * ctl + 2 * ctl); // una fila de 2 x ctl más los dos márgenes
        // La fila entera cabe en 1366 px de ancho a 100 % en Normal (4 nodos: Entrada, 2 plugins y el fin de canal).
        if (density == Density::Normal)
            CHECK(gCanvas.width <= 1366);
    }
}

TEST_CASE("ws163a input: the selector options are those of Canales, with ids patch:N, current marked and bus empty",
          "[ws163a][logic]")
{
    auto engine = makeEngine();
    const auto& rack = engine->state();
    const auto* view = viewOf(rack, ch(1));
    REQUIRE(view != nullptr);
    REQUIRE(view->in == std::vector<int>{1});
    const auto options = patchOptions(rack, *view, true);
    REQUIRE(options.size() > 2);
    const auto choices = inputPatchChoices(rack, ch(1), false);
    REQUIRE(choices.size() == options.size());
    int current = 0;
    for (std::size_t i = 0; i < choices.size(); ++i)
    {
        CHECK(choices[i].id == "patch:" + std::to_string(i));
        // El texto del menú de Canales y, en la vigente, la marca « · actual» (como en «Key desde…»).
        CHECK(choices[i].text ==
              (options[i].current ? options[i].menuText + "  \xC2\xB7 actual" : options[i].menuText));
        CHECK(choices[i].enabled);
        CHECK_FALSE(choices[i].dimmed);
        CHECK(choices[i].reason.empty());
        CHECK(choices[i].current == options[i].current);
        current += choices[i].current ? 1 : 0;
        const auto ports = inputPatchPorts(rack, ch(1), choices[i].id);
        REQUIRE(ports.has_value());
        CHECK(*ports == options[i].ports);
    }
    CHECK(current == 1); // exactamente una es la vigente: «Ent 1»
    // «Sin entrada» es la primera y no tiene canales físicos.
    CHECK(inputPatchPorts(rack, ch(1), "patch:0")->empty());
    // Ids que no son del canal: nada.
    CHECK_FALSE(inputPatchPorts(rack, ch(1), "patch:999").has_value());
    CHECK_FALSE(inputPatchPorts(rack, ch(1), "patch:").has_value());
    CHECK_FALSE(inputPatchPorts(rack, ch(1), "patch:-1").has_value());
    CHECK_FALSE(inputPatchPorts(rack, ch(1), "key:3").has_value());
    CHECK_FALSE(inputPatchPorts(rack, ch(99), "patch:1").has_value());
    // Un bus no tiene Entrada física.
    CHECK(inputPatchChoices(rack, ch(3), false).empty());
    CHECK_FALSE(inputPatchPorts(rack, ch(3), "patch:1").has_value());
    CHECK(inputPatchChoices(rack, ch(99), false).empty());
}

TEST_CASE("ws163a input: with SHOW every option is dimmed with the routing reason", "[ws163a][logic][show]")
{
    auto engine = makeEngine();
    const auto choices = inputPatchChoices(engine->state(), ch(1), true);
    REQUIRE_FALSE(choices.empty());
    CHECK(routingShowReason() == "Bloqueado por el modo SHOW: el routing no cambia durante el show");
    for (const auto& c : choices)
    {
        CHECK(c.dimmed);
        CHECK(c.reason == routingShowReason());
    }
}

TEST_CASE("ws163a input: changing from mono to stereo or back warns which plugins restart; same width does not",
          "[ws163a][logic]")
{
    auto engine = makeEngine();
    const auto& rack = engine->state();
    // «Voz» (canal 1): in [1] (mono) con 2 plugins.
    const auto toStereo = inputWidthChange(rack, ch(1), {1, 2});
    CHECK(toStereo.widthChanges);
    CHECK(toStereo.fromWidth == 1);
    CHECK(toStereo.toWidth == 2);
    CHECK(toStereo.plugins == 2);
    CHECK(toStereo.notice == "Los 2 plugins de Voz se reiniciar\xC3\xA1n");

    const auto otherMono = inputWidthChange(rack, ch(1), {2});
    CHECK_FALSE(otherMono.widthChanges);
    CHECK(otherMono.notice.empty());
    CHECK(otherMono.plugins == 2);

    const auto same = inputWidthChange(rack, ch(1), {1});
    CHECK_FALSE(same.widthChanges);
    CHECK(same.notice.empty());

    // Sin entrada cuenta como estéreo (como `channelWidth` del motor): de mono a «Sin entrada» sí cambia.
    const auto none = inputWidthChange(rack, ch(1), {});
    CHECK(none.widthChanges);
    CHECK(none.toWidth == 2);
    CHECK(none.notice == "Los 2 plugins de Voz se reiniciar\xC3\xA1n");

    // Un canal sin plugins cambia de ancho sin nada que reiniciar: sin aviso.
    const auto empty = inputWidthChange(rack, ch(4), {3, 4});
    CHECK(empty.widthChanges);
    CHECK(empty.plugins == 0);
    CHECK(empty.notice.empty());

    // Un bus y un canal que no existe: nada.
    CHECK_FALSE(inputWidthChange(rack, ch(3), {1, 2}).widthChanges);
    CHECK_FALSE(inputWidthChange(rack, ch(99), {1, 2}).widthChanges);
    CHECK(inputWidthChange(rack, ch(99), {1, 2}).notice.empty());

    // Los puertos repetidos o inválidos no cuentan como ancho.
    CHECK_FALSE(inputWidthChange(rack, ch(1), {1, 1, 0}).widthChanges);
}

TEST_CASE("ws163a input: the restart notice names the channel and counts one or many plugins", "[ws163a][logic]")
{
    CHECK(pluginsRestartNotice(1, "Voz") == "El plugin de Voz se reiniciar\xC3\xA1");
    CHECK(pluginsRestartNotice(2, "Voz") == "Los 2 plugins de Voz se reiniciar\xC3\xA1n");
    CHECK(pluginsRestartNotice(5, "Bajo DI") == "Los 5 plugins de Bajo DI se reiniciar\xC3\xA1n");
    CHECK(pluginsRestartNotice(3, "") == "Los 3 plugins de este canal se reiniciar\xC3\xA1n");
}

TEST_CASE("ws163a input: the selector text is the port as the Rack and Canales say it", "[ws163a][logic]")
{
    ChainNodeView in;
    in.kind = K::Input;
    CHECK(inputSelectorText(in) == "Entrada"); // sin dato
    in.badge = "Ent 2";
    CHECK(inputSelectorText(in) == "Ent 2");
    in.badge = "Ent 3 \xC2\xB7 no disponible";
    CHECK(inputSelectorText(in) == "Ent 3 \xC2\xB7 no disponible");

    // enrichChainNodes lo rellena con el texto del Rack y de Canales (`sourceCaption`).
    auto engine = makeEngine();
    auto st = engine->chainState(ch(1));
    const auto* view = viewOf(engine->state(), ch(1));
    enrichChainNodes(st, {}, view, 4, 4);
    const auto* input = firstOf(st, K::Input);
    REQUIRE(input != nullptr);
    CHECK(inputSelectorText(*input) == "Ent 1");
    enrichChainNodes(st, {}, view, 0, 4); // el dispositivo no tiene entradas
    CHECK(inputSelectorText(*firstOf(st, K::Input)) == "Ent 1 \xC2\xB7 no disponible");
}

TEST_CASE("ws163a help: the new node texts fit the bubble limits and say what the canvas shows",
          "[ws163a][logic][help]")
{
    for (const auto topic : {HelpTopic::Input, HelpTopic::Sum, HelpTopic::Pre})
    {
        const auto& h = helpFor(topic);
        INFO(h.title);
        CHECK(utf8Length(h.shortText) <= kHelpShortMaxChars);
        // El mismo tope de 320 caracteres que la burbuja del modo «?» (WS-194), con el nombre más largo habitual.
        ChainNodeView n;
        n.kind = topic == HelpTopic::Input ? K::Input : (topic == HelpTopic::Sum ? K::Sum : K::Pre);
        n.label = "Compresor voz";
        CHECK(utf8Length(nodeHoverText(n, false)) <= 320);
    }
    CHECK(helpFor(HelpTopic::Pre).title == "Salida");
    // Dicen lo que el lienzo muestra ahora.
    const auto has = [](const std::string& text, const char* part) { return text.find(part) != std::string::npos; };
    CHECK(has(helpFor(HelpTopic::Input).shortText, "Ent 2"));
    CHECK(has(helpFor(HelpTopic::Input).longText, "mono a est\xC3\xA9reo")); // el aviso de ancho
    CHECK(has(helpFor(HelpTopic::Sum).longText, "\xE2\x8A\x95"));
    CHECK(has(helpFor(HelpTopic::Sum).longText, "N ramas"));
    CHECK(has(helpFor(HelpTopic::Pre).shortText, "fader"));
    CHECK(has(helpFor(HelpTopic::Pre).longText, "fader"));
    CHECK(has(helpFor(HelpTopic::Pre).longText, "\xE2\x8A\x95"));
}
