// WS-180 (d): vista Cadena «Consola». Lógica pura (sin JUCE ni ventanas): celdas del nodo de plugin (bypass | nombre |
// «...» sobre el ojo) con su tamaño táctil y sin solapes, banda de los demás nodos, geometría de puertos y cables (un
// cable empieza y acaba en el centro de sus puertos), clase de cable y trazo (seleccionado más grueso; key y bypass a
// trazos distintos). Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ModuleLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
bool overlap(const IRect& a, const IRect& b)
{
    return !a.empty() && !b.empty() && a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}

bool within(const IRect& inner, const IRect& outer)
{
    return inner.x >= outer.x && inner.y >= outer.y && inner.right() <= outer.right() &&
           inner.bottom() <= outer.bottom();
}

IPoint centre(const IRect& r)
{
    return {r.x + r.w / 2, r.y + r.h / 2};
}

ChainNodeView node(ChainNodeKind kind, std::uint32_t n, int column, int row, const char* label)
{
    ChainNodeView v;
    v.kind = kind;
    v.label = label;
    v.column = column;
    v.row = row;
    switch (kind)
    {
    case ChainNodeKind::Plugin:
        v.id = makeNodeId(NodeSpace::Plugin, n);
        v.plugin = PluginId{n};
        break;
    case ChainNodeKind::Input:
        v.id = makeNodeId(NodeSpace::ChannelInput, n);
        break;
    case ChainNodeKind::Output:
        v.id = makeNodeId(NodeSpace::ChannelOutput, n);
        break;
    case ChainNodeKind::Pre:
        v.id = makeNodeId(NodeSpace::ChannelPre, n);
        break;
    case ChainNodeKind::Trim:
        v.id = makeNodeId(NodeSpace::ChannelTrim, n);
        break;
    default:
        v.id = makeNodeId(NodeSpace::Host, n);
        break;
    }
    return v;
}

/// Entrada -> dos plugins en paralelo (el segundo en bypass) -> suma -> envio -> salida, con un cable key y uno fijo.
ChainState sampleState()
{
    ChainState st;
    st.valid = true;
    st.channel = ChannelId{1};
    st.position = 1;
    st.name = "Voz";
    st.freeForm = true;
    auto in = node(ChainNodeKind::Input, 1, 0, 0, "Entrada");
    auto a = node(ChainNodeKind::Plugin, 1, 1, 0, "Compresor");
    a.sidechainable = true;
    auto b = node(ChainNodeKind::Plugin, 2, 1, 1, "EQ");
    b.bypass = true;
    b.sidechainable = false;
    auto sum = node(ChainNodeKind::Sum, 1, 2, 0, "Suma 1");
    auto send = node(ChainNodeKind::Send, 2, 3, 1, "Envio 1");
    auto pre = node(ChainNodeKind::Pre, 1, 3, 0, "Pre");
    auto trim = node(ChainNodeKind::Trim, 1, 4, 0, "Trim");
    auto out = node(ChainNodeKind::Output, 1, 5, 0, "Salida");
    st.nodes = {in, a, b, sum, send, pre, trim, out};
    st.columnCount = 6;
    st.rowCount = 2;
    const auto edge = [](NodeId from, NodeId to, InputPort port = InputPort::Main, bool fixed = false)
    {
        ChainEdgeView e;
        e.from = from;
        e.to = to;
        e.port = port;
        e.fixed = fixed;
        return e;
    };
    st.edges = {edge(in.id, a.id),
                edge(in.id, b.id),
                edge(a.id, sum.id),
                edge(b.id, sum.id),
                edge(sum.id, pre.id),
                edge(in.id, a.id, InputPort::Sidechain),
                edge(pre.id, trim.id, InputPort::Main, true),
                edge(trim.id, out.id, InputPort::Main, true)};
    return st;
}

const std::vector<Density> kDensities = {Density::Normal, Density::Touch};
const std::vector<double> kZooms = {1.0, 1.25, 1.5};
} // namespace

TEST_CASE("ws180d chain: the cells of a plugin node tile the module with no overlap and one touch target each",
          "[ws180][ws180d][chain]")
{
    const auto st = sampleState();
    for (const auto d : kDensities)
        for (const auto zoom : kZooms)
        {
            const int ctl = controlHeight(d);
            const auto geometry = computeChainGeometry(st, d, zoom);
            for (const auto& box : geometry.boxes)
            {
                if (box.kind != ChainNodeKind::Plugin)
                    continue;
                INFO("densidad " << static_cast<int>(d) << " zoom " << zoom << " nodo " << box.id.value);
                const auto parts = nodeParts(box, false);
                const auto bypass = nodeBypassRect(box, false);
                const auto eye = nodeEyeRect(box, false);
                CHECK(parts.bypass == bypass);
                CHECK(parts.eye == eye);
                // Objetivos táctiles: bypass, ojo y «...» miden al menos el de la densidad
                for (const auto& cell : {bypass, eye, box.menuButton})
                {
                    CHECK(cell.w >= ctl);
                    CHECK(cell.h >= ctl);
                    CHECK(within(cell, box.rect));
                }
                // Sin solapes entre celdas, ni con los puertos, ni con la celda del nombre
                const std::vector<IRect> cells = {bypass, parts.name, eye, box.menuButton};
                for (std::size_t i = 0; i < cells.size(); ++i)
                    for (std::size_t j = i + 1; j < cells.size(); ++j)
                        CHECK_FALSE(overlap(cells[i], cells[j]));
                for (const auto& cell : cells)
                    for (const auto& zone : {box.outZone, box.inMainZone, box.inKeyZone})
                        CHECK_FALSE(overlap(cell, zone));
                // Tres celdas en una fila: bypass | nombre | columna derecha («...» sobre el ojo)
                CHECK(bypass.x == parts.module.x);
                CHECK(parts.name.x == bypass.right());
                CHECK(parts.name.right() == box.menuButton.x);
                CHECK(eye.x == box.menuButton.x);
                CHECK(eye.y == box.menuButton.bottom());
                CHECK(eye.bottom() == box.rect.bottom());
                CHECK(parts.module.right() == box.menuButton.right());
                CHECK(within(parts.module, box.rect));
                // El nombre conserva sitio: título y meta dentro de su celda, sin tocar la miniatura ni el medidor
                // WS-204: con la celda «KEY» no hay miniatura ni línea de estado (quedan vacías) y el medidor pasa
                // al borde superior de la celda.
                for (const auto& part : {parts.title, parts.meta, parts.status, parts.identity, parts.meter})
                {
                    if (part.empty())
                    {
                        CHECK_FALSE(parts.key.empty());
                        continue;
                    }
                    CHECK(within(part, parts.name));
                }
                CHECK_FALSE(overlap(parts.title, parts.meta));
                CHECK_FALSE(overlap(parts.meta, parts.identity));
                CHECK_FALSE(overlap(parts.status, parts.identity));
                CHECK_FALSE(overlap(parts.identity, parts.meter));
                CHECK(parts.title.w >= 2 * ctl); // el nombre cabe: al menos dos objetivos de ancho
                // La vista general no ofrece controles
                CHECK(nodeBypassRect(box, true).empty());
                CHECK(nodeEyeRect(box, true).empty());
            }
        }
}

TEST_CASE("ws180d chain: only plugin nodes carry the bypass and eye cells", "[ws180][ws180d][chain]")
{
    const auto st = sampleState();
    const auto geometry = computeChainGeometry(st, Density::Normal, 1.0);
    for (const auto& box : geometry.boxes)
    {
        const bool plugin = box.kind == ChainNodeKind::Plugin;
        CHECK(nodeBypassRect(box, false).empty() == !plugin);
        CHECK(nodeEyeRect(box, false).empty() == !plugin);
        const auto parts = nodeParts(box, false);
        if (box.kind == ChainNodeKind::Sum)
        {
            // WS-163 (a): la unión ⊕ es un punto: sin banda ni módulo (antes `header` no estaba vacía).
            CHECK(parts.header.empty());
            CHECK(parts.module.empty());
            continue;
        }
        CHECK(parts.header.empty() == plugin);
        CHECK(parts.module.empty() == !plugin);
    }
}

TEST_CASE("ws180d chain: the other nodes have a header band with symbol and kind that avoids ports and menu",
          "[ws180][ws180d][chain]")
{
    const auto st = sampleState();
    for (const auto d : kDensities)
        for (const auto zoom : kZooms)
        {
            const auto geometry = computeChainGeometry(st, d, zoom);
            for (const auto& box : geometry.boxes)
            {
                if (box.kind == ChainNodeKind::Plugin)
                    continue;
                if (box.kind == ChainNodeKind::Sum)
                    continue; // WS-163 (a): la unión ⊕ es un punto sin banda ni texto (lo cubre `[ws163a]`)
                INFO("densidad " << static_cast<int>(d) << " zoom " << zoom << " nodo " << box.id.value);
                const auto parts = nodeParts(box, false);
                REQUIRE_FALSE(parts.header.empty());
                CHECK(within(parts.header, box.rect));
                CHECK(within(parts.identity, parts.header)); // el símbolo del tipo va en la banda
                CHECK(within(parts.kind, parts.header));     // y el rótulo del tipo
                CHECK(parts.identity.w == parts.identity.h);
                CHECK_FALSE(overlap(parts.identity, parts.kind));
                if (!box.menuButton.empty())
                {
                    CHECK(parts.header.right() <= box.menuButton.x); // «...» queda a la derecha de la banda
                    CHECK_FALSE(overlap(parts.title, box.menuButton));
                    CHECK_FALSE(overlap(parts.meta, box.menuButton));
                }
                for (const auto& part : {parts.identity, parts.kind, parts.title, parts.meta, parts.status})
                    for (const auto& zone : {box.outZone, box.inMainZone, box.inKeyZone})
                        CHECK_FALSE(overlap(part, zone));
                // Nombre y detalle bajo la banda y dentro del nodo, uno sobre otro
                for (const auto& part : {parts.title, parts.meta, parts.status})
                {
                    CHECK(within(part, box.rect));
                    CHECK(part.y >= parts.header.bottom());
                }
                CHECK_FALSE(overlap(parts.title, parts.meta));
                CHECK_FALSE(overlap(parts.meta, parts.status));
            }
        }
}

TEST_CASE("ws180d chain: every cable starts and ends at the centre of its ports", "[ws180][ws180d][chain]")
{
    const auto st = sampleState();
    for (const auto d : kDensities)
        for (const auto zoom : kZooms)
        {
            const auto geometry = computeChainGeometry(st, d, zoom);
            for (const auto& box : geometry.boxes)
            {
                // El punto del puerto es el centro de su zona táctil (en x y en y)
                if (!box.outZone.empty())
                {
                    CHECK(centre(box.outZone).x == box.outPoint.x);
                    CHECK(centre(box.outZone).y == box.outPoint.y);
                }
                if (!box.inMainZone.empty())
                {
                    CHECK(centre(box.inMainZone).x == box.inMainPoint.x);
                    CHECK(std::abs(centre(box.inMainZone).y - box.inMainPoint.y) <= 1);
                }
                if (!box.inKeyZone.empty())
                {
                    CHECK(centre(box.inKeyZone).x == box.inKeyPoint.x);
                    CHECK(std::abs(centre(box.inKeyZone).y - box.inKeyPoint.y) <= 1);
                }
                // El puerto está en el borde del nodo: la mitad dentro y la mitad fuera
                if (box.kind != ChainNodeKind::Output)
                    CHECK(box.outPoint.x == box.rect.right());
                CHECK(box.inMainPoint.x == box.rect.x);
            }
            for (const auto& edge : st.edges)
            {
                const auto* from = geometry.find(edge.from);
                const auto* to = geometry.find(edge.to);
                REQUIRE(from != nullptr);
                REQUIRE(to != nullptr);
                const IPoint s = edgeStart(geometry, edge);
                const IPoint e = edgeEnd(geometry, edge);
                const auto curve = edgeCurve(s, e);
                CHECK(curve.p0 == from->outPoint); // empieza en el centro del puerto de salida
                const bool key = edge.port == InputPort::Sidechain && !to->inKeyZone.empty();
                CHECK(curve.p3 == (key ? to->inKeyPoint : to->inMainPoint)); // y acaba en el centro del de entrada
                // La curva sale y llega en horizontal (los puntos de control están a la misma altura)
                CHECK(curve.c1.y == curve.p0.y);
                CHECK(curve.c2.y == curve.p3.y);
                CHECK(curve.c1.x > curve.p0.x);
                CHECK(curve.c2.x < curve.p3.x);
                // La curva pasa por sus dos extremos
                CHECK(bezierAt(curve, 0.0) == curve.p0);
                CHECK(bezierAt(curve, 1.0) == curve.p3);
            }
        }
}

TEST_CASE("ws180d chain: the port drawing fits its touch zone with the highlight ring", "[ws180][ws180d][chain]")
{
    for (const auto d : kDensities)
    {
        const int ctl = controlHeight(d);
        const int r = portRadius(d);
        CHECK(2 * r >= 14);            // la maqueta: 14 px
        CHECK(2 * (r + 5) + 3 <= ctl); // con el aro de destino válido (5 px y trazo de 3) cabe en la zona táctil
    }
    CHECK(portRadius(Density::Touch) > portRadius(Density::Normal));
}

TEST_CASE("ws180d chain: the kind of a cable follows what it touches", "[ws180][ws180d][chain]")
{
    const auto st = sampleState();
    std::set<CableKind> seen;
    for (const auto& e : st.edges)
    {
        const auto kind = cableKindFor(st, e);
        seen.insert(kind);
        if (e.port == InputPort::Sidechain)
            CHECK(kind == CableKind::Key);
        else if (e.from == makeNodeId(NodeSpace::Plugin, 2) || e.to == makeNodeId(NodeSpace::Plugin, 2))
            CHECK(kind == CableKind::Bypassed); // toca el EQ en bypass
        else if (e.fixed)
            CHECK(kind == CableKind::Fixed);
        else
            CHECK(kind == CableKind::Main);
    }
    CHECK(seen.size() == 4); // las cuatro clases salen en el ejemplo

    // Un cable que toca un plugin en bypass deja de serlo al quitar el bypass
    auto active = st;
    for (auto& n : active.nodes)
        n.bypass = false;
    for (const auto& e : active.edges)
        CHECK(cableKindFor(active, e) != CableKind::Bypassed);
}

TEST_CASE("ws180d chain: strokes tell cable kinds and selection apart by width and pattern, not only by colour",
          "[ws180][ws180d][chain]")
{
    const CableKind kinds[] = {CableKind::Main, CableKind::Fixed, CableKind::Key, CableKind::Bypassed};
    for (const auto kind : kinds)
    {
        const auto plain = cableStrokeFor(kind, false);
        const auto selected = cableStrokeFor(kind, true);
        CHECK(selected.width > plain.width); // seleccionado: más grueso
        if (kind == CableKind::Bypassed)
        {
            // Seleccionado en bypass: continuo, no se confunde con el cable en bypass (ambar a trazos cortos)
            CHECK(plain.dashed);
            CHECK_FALSE(selected.dashed);
        }
        else
        {
            CHECK(selected.dashed == plain.dashed);
            CHECK(selected.dash == plain.dash);
            CHECK(selected.gap == plain.gap);
        }
        CHECK(plain.width >= 2.0f);
        if (plain.dashed)
        {
            CHECK(plain.dash > 0.0f);
            CHECK(plain.gap > 0.0f);
        }
    }
    CHECK_FALSE(cableStrokeFor(CableKind::Main, false).dashed);
    CHECK_FALSE(cableStrokeFor(CableKind::Fixed, false).dashed);
    CHECK(cableStrokeFor(CableKind::Key, false).dashed);
    CHECK(cableStrokeFor(CableKind::Bypassed, false).dashed);
    // Key y bypass se distinguen por el patrón (trazos largos frente a cortos) y el cable fijo es más fino
    const auto key = cableStrokeFor(CableKind::Key, false);
    const auto byp = cableStrokeFor(CableKind::Bypassed, false);
    CHECK(key.dash > byp.dash);
    CHECK(cableStrokeFor(CableKind::Fixed, false).width < cableStrokeFor(CableKind::Main, false).width);
    // Un cable normal seleccionado es más grueso que cualquier cable sin seleccionar
    const float selMain = cableStrokeFor(CableKind::Main, true).width;
    for (const auto kind : kinds)
        CHECK(selMain > cableStrokeFor(kind, false).width);
}

TEST_CASE("ws180d chain: the module look of a node is the same one the Rack uses", "[ws180][ws180d][chain]")
{
    const auto active = moduleLookFor(CardState::Active, false);
    CHECK(std::string(active.label) == "ON");
    CHECK(active.ledFilled);
    CHECK_FALSE(active.stripes);
    const auto bypass = moduleLookFor(CardState::Bypass, false);
    CHECK(std::string(bypass.label) == "BYP");
    CHECK_FALSE(bypass.ledFilled); // LED hueco
    CHECK(bypass.stripes);         // rayado
    CHECK(bypass.strike);          // nombre tachado
    const auto loading = moduleLookFor(CardState::Loading, false);
    CHECK(std::string(loading.label) == "CARGA");
    CHECK_FALSE(loading.bypassEnabled);
    const auto failed = moduleLookFor(CardState::Failed, false);
    CHECK(std::string(failed.label) == "FALLO");
    const auto missing = moduleLookFor(CardState::Failed, true);
    CHECK(std::string(missing.label) == "FALTA");
    const auto limit = moduleLookFor(CardState::Inactive, false);
    CHECK(std::string(limit.label) == "L\xC3\x8DM.");
    // Cada estado distinguible por su texto y su forma, sin depender del color
    std::set<std::string> labels;
    for (const auto& look : {active, bypass, loading, failed, missing, limit})
        labels.insert(look.label);
    CHECK(labels.size() == 6);
}

TEST_CASE("ws180d chain: a cell tap with a connection armed is the old body tap, without one the cell acts",
          "[ws180][ws180d][chain]")
{
    const auto st = sampleState();
    const auto comp = makeNodeId(NodeSpace::Plugin, 1);
    const auto eq = makeNodeId(NodeSpace::Plugin, 2);
    const auto send = makeNodeId(NodeSpace::Host, 2);
    CHECK(cellTapFor(st, false, NodeId{}, comp) == CellTap::Act);
    CHECK(cellTapFor(st, false, eq, comp) == CellTap::Act); // sin borrador no importa el origen
    CHECK(cellTapFor(st, true, comp, eq) == CellTap::Connect);
    CHECK(cellTapFor(st, true, comp, comp) == CellTap::SelectNode); // el propio origen: cancela y selecciona
    CHECK(cellTapFor(st, true, comp, NodeId{}) == CellTap::SelectNode);
    // La misma regla que el cuerpo de la vista: conecta si el nodo admite entrada principal
    for (const auto& n : st.nodes)
        if (n.kind == ChainNodeKind::Plugin)
            CHECK((cellTapFor(st, true, send, n.id) == CellTap::Connect) == acceptsConnection(n, InputPort::Main));
}

TEST_CASE("ws180d chain: the node menu offers Bypass only where the ON/BYP cell can act", "[ws180][ws180d][chain]")
{
    ChainNodeView plugin;
    plugin.kind = ChainNodeKind::Plugin;
    const auto has = [](const std::vector<ChoiceEntry>& e)
    {
        for (const auto& x : e)
            if (x.id == "bypass")
                return true;
        return false;
    };
    CHECK(has(nodeMenuEntries(plugin, false)));
    CHECK(has(nodeMenuEntries(plugin, false, true)));
    CHECK_FALSE(has(nodeMenuEntries(plugin, false, false))); // CARGA, FALLO, FALTA, LIM.: sin bypass, como la celda
    CHECK_FALSE(has(nodeMenuEntries(plugin, true, false)));
}
