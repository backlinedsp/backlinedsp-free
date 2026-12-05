// WS-210: botón «Miniaturas» de la Cadena. Lógica pura sin JUCE: la geometría con módulos altos (plugin 4 x ctl, filas
// 4 x ctl), las partes del módulo alto (miniatura, estado, medidor y celda «KEY» sin solapes), el rótulo del ⊕, el ojo
// y el impacto a 100, 125 y 150 % en Normal y Táctil, «Ajustar» con el botón y la preferencia guardada en
// `ui-prefs.json`. Nombres de TEST_CASE sólo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

using namespace chain_test;
using K = backlinedsp::ui::ChainNodeKind;

namespace
{
constexpr double kZooms[] = {1.0, 1.25, 1.5};
constexpr Density kDensities[] = {Density::Normal, Density::Touch};

int px(int value, double zoom)
{
    return static_cast<int>(std::lround(static_cast<double>(value) * zoom));
}

bool overlaps(const IRect& a, const IRect& b)
{
    return !a.empty() && !b.empty() && a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}

bool inside(const IRect& inner, const IRect& outer)
{
    return inner.x >= outer.x && inner.y >= outer.y && inner.right() <= outer.right() &&
           inner.bottom() <= outer.bottom();
}

IPoint centre(const IRect& r)
{
    return {r.x + r.w / 2, r.y + r.h / 2};
}

struct TempDir
{
    std::filesystem::path path;
    TempDir()
    {
        std::random_device rd;
        path = std::filesystem::temp_directory_path() / ("ws210-" + std::to_string(rd()));
        std::filesystem::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

/// Entrada, dos ramas (pl3 «Comp bajo» con celda KEY y pl4 «EQ bajo» sin ella), una unión del motor y el fin de canal.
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
    st.nodes[1].sidechainable = true;
    st.nodes[1].keyKnown = true;
    st.nodes[2].plugin = pl(4);
    st.nodes[2].sidechainable = false; // «EQ bajo»: sin bus de key (ni celda ni puerto key)
    st.edges = {{inNode(2), plNode(3), InputPort::Main, false, 0.0f, 0.0f},
                {inNode(2), plNode(4), InputPort::Main, false, 0.0f, 0.0f},
                {plNode(3), sum, InputPort::Main, false, 0.0f, 0.0f},
                {plNode(4), sum, InputPort::Main, false, 0.0f, 0.0f},
                {sum, preNode(2), InputPort::Main, false, 0.0f, 0.0f}};
    st.columnCount = 4;
    st.rowCount = 2;
    return st;
}

/// Lo mismo, pero «EQ bajo» recibe dos cables (entrada y «Comp bajo»): lleva un ⊕ propio.
ChainState joinedPluginState()
{
    auto st = sumState();
    st.edges = {{inNode(2), plNode(3), InputPort::Main, false, 0.0f, 0.0f},
                {inNode(2), plNode(4), InputPort::Main, false, 0.0f, 0.0f},
                {plNode(3), plNode(4), InputPort::Main, false, 0.0f, 0.0f},
                {plNode(4), preNode(2), InputPort::Main, false, 0.0f, 0.0f}};
    st.nodes.erase(st.nodes.begin() + 3); // sin unión del motor
    st.nodes[1].column = 1;
    st.nodes[1].row = 1;
    st.nodes[2].column = 2;
    st.nodes[2].row = 0;
    st.nodes[2].inputs = 2;
    st.nodes[3].column = 3;
    st.columnCount = 4;
    st.rowCount = 2;
    return st;
}

/// Un canal con `branches` ramas en paralelo (entrada -> plugin n -> fin de canal), cada plugin en su fila.
ChainState branchesState(int branches)
{
    ChainState st;
    st.valid = true;
    st.channel = ch(2);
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
    st.nodes.push_back(node(inNode(2), K::Input, "Entrada", 0, 0));
    for (int i = 0; i < branches; ++i)
    {
        const auto id = static_cast<std::uint32_t>(10 + i);
        auto n = node(plNode(id), K::Plugin, "Plugin", 1, i);
        n.plugin = pl(id);
        st.nodes.push_back(n);
        st.edges.push_back({inNode(2), plNode(id), InputPort::Main, false, 0.0f, 0.0f});
        st.edges.push_back({plNode(id), preNode(2), InputPort::Main, false, 0.0f, 0.0f});
    }
    auto pre = node(preNode(2), K::Pre, "Fader", 2, 0);
    pre.inputs = branches;
    st.nodes.push_back(pre);
    st.columnCount = 3;
    st.rowCount = branches;
    return st;
}
} // namespace

// ---- CA2: apagado, la geometría es la de antes
// ----------------------------------------------------------------------------------

TEST_CASE("ws210 geometry: with the button off nothing changes (rows 2*ctl, KEY cell is the lower half)",
          "[ws210][logic][chain]")
{
    const auto st = sumState();
    for (const auto density : kDensities)
        for (const double zoom : kZooms)
        {
            INFO("density " << static_cast<int>(density) << " zoom " << zoom);
            const int ctl = controlHeight(density);
            const auto off = computeChainGeometry(st, density, zoom);
            const auto explicitOff = computeChainGeometry(st, density, zoom, false);
            REQUIRE(off.boxes.size() == explicitOff.boxes.size());
            CHECK(off.width == explicitOff.width);
            CHECK(off.height == explicitOff.height);
            // Alto del lienzo de antes: dos márgenes, 2 filas de 2*ctl y el hueco entre ellas.
            CHECK(off.height == 2 * ctl + 2 * px(2 * ctl, zoom) + px(ctl / 2, zoom));
            for (std::size_t i = 0; i < off.boxes.size(); ++i)
            {
                const auto& a = off.boxes[i];
                const auto& b = explicitOff.boxes[i];
                CHECK(a.rect == b.rect);
                CHECK(a.keyCell == b.keyCell);
                CHECK(a.menuButton == b.menuButton);
                CHECK(a.inKeyZone == b.inKeyZone);
                CHECK_FALSE(a.tall);
                if (a.kind == K::Plugin)
                    CHECK(a.rect.h == px(2 * ctl, zoom));
            }
            // Con el botón apagado el puerto key sigue en 3h/4 (WS-210 sólo lo centra en el módulo alto).
            CHECK(off.find(plNode(3))->inKeyPoint.y ==
                  off.find(plNode(3))->rect.y + off.find(plNode(3))->rect.h * 3 / 4);
            // La celda «KEY» de siempre: la mitad de abajo del módulo.
            const auto* comp = off.find(plNode(3));
            REQUIRE(comp != nullptr);
            CHECK(comp->keyCell.y == comp->rect.y + comp->rect.h - comp->rect.h / 2);
            CHECK(comp->keyCell.h == comp->rect.h / 2);
            // El ojo de siempre: todo lo que queda bajo «...».
            const auto eye = nodeEyeRect(*comp, false);
            CHECK(eye.bottom() == comp->rect.bottom());
        }
}

// ---- CA2: encendido, plugin 4*ctl, demás 2*ctl, filas 4*ctl
// ---------------------------------------------------------------------------------

TEST_CASE(
    "ws210 geometry: tall modules are 4*ctl, the other nodes keep 2*ctl, every row is 4*ctl and cables stay level",
    "[ws210][logic][chain]")
{
    const auto st = sumState();
    for (const auto density : kDensities)
    {
        const int ctl = controlHeight(density);
        CHECK(nodeBoxHeight(K::Plugin, ctl, true) == 4 * ctl);
        CHECK(nodeBoxHeight(K::Plugin, ctl, false) == 2 * ctl);
        CHECK(nodeBoxHeight(K::Sum, ctl, true) == ctl);
        CHECK(nodeBoxHeight(K::Pre, ctl, true) == 2 * ctl);
        CHECK(nodeBoxHeight(K::Input, ctl, true) == 2 * ctl);
        for (const double zoom : kZooms)
        {
            INFO("density " << static_cast<int>(density) << " zoom " << zoom);
            const auto g = computeChainGeometry(st, density, zoom, true);
            const int rowH = px(4 * ctl, zoom);
            const int rowGap = px(ctl / 2, zoom);
            CHECK(g.height == 2 * ctl + 2 * rowH + rowGap);
            for (const auto& box : g.boxes)
            {
                const auto* node = st.findNode(box.id);
                REQUIRE(node != nullptr);
                const int rowCentre = ctl + node->row * (rowH + rowGap) + rowH / 2;
                CHECK(std::abs(box.rect.y + box.rect.h / 2 - rowCentre) <= 1); // los cables siguen rectos entre centros
                if (box.kind == K::Plugin)
                {
                    CHECK(box.tall);
                    CHECK(box.rect.h == px(4 * ctl, zoom));
                    CHECK(box.unit == px(2 * ctl, zoom) / 2);
                    CHECK(box.unit >= ctl);
                }
                else
                {
                    CHECK_FALSE(box.tall);
                    CHECK(box.rect.h == (box.kind == K::Sum ? px(ctl, zoom) : px(2 * ctl, zoom)));
                }
            }
            // Los puertos siguen sus fórmulas: la mitad del alto y, con celda KEY, un cuarto y tres cuartos.
            const auto* pl4 = g.find(plNode(4));
            REQUIRE(pl4 != nullptr);
            CHECK(pl4->inMainPoint.y == pl4->rect.y + pl4->rect.h / 2);
            const auto* pl3 = g.find(plNode(3));
            REQUIRE(pl3 != nullptr);
            CHECK(pl3->inMainPoint.y == pl3->rect.y + pl3->rect.h / 4);
            CHECK(pl3->inKeyPoint.y == pl3->keyCell.y + pl3->keyCell.h / 2); // centrado en la celda KEY (antes 3h/4)
            CHECK(pl3->inKeyZone.contains({pl3->inKeyPoint.x, pl3->inKeyPoint.y}));
        }
    }
}

TEST_CASE("ws210 geometry: the overview ignores tall modules", "[ws210][logic][chain]")
{
    const auto st = sumState();
    for (const auto density : kDensities)
    {
        const int ctl = controlHeight(density);
        const auto tall = computeChainGeometry(st, density, 0.5, true);
        const auto flat = computeChainGeometry(st, density, 0.5, false);
        CHECK(tall.height == flat.height);
        CHECK(tall.width == flat.width);
        for (const auto& box : tall.boxes)
        {
            CHECK_FALSE(box.tall);
            CHECK(box.keyCell.empty());
            if (box.kind == K::Plugin)
                CHECK(box.rect.h == px(2 * ctl, 0.5));
        }
    }
}

// ---- CA2: partes del módulo alto sin solapes y con objetivos táctiles
// -----------------------------------------------------------------------

TEST_CASE("ws210 parts: title, meta, picture, state, KEY, meter, bypass, eye and menu never overlap at any zoom",
          "[ws210][logic][chain]")
{
    const auto st = sumState();
    for (const auto density : kDensities)
        for (const double zoom : kZooms)
        {
            INFO("density " << static_cast<int>(density) << " zoom " << zoom);
            const int ctl = controlHeight(density);
            const auto g = computeChainGeometry(st, density, zoom, true);
            for (const auto id : {plNode(3), plNode(4)})
            {
                const auto* box = g.find(id);
                REQUIRE(box != nullptr);
                const bool withKey = id == plNode(3);
                const auto p = nodeParts(*box, false);
                INFO((withKey ? "con KEY" : "sin KEY"));
                CHECK(withKey == !p.key.empty());
                CHECK(withKey == p.status.empty()); // la línea de estado sólo existe sin celda KEY
                REQUIRE_FALSE(p.identity.empty());
                REQUIRE_FALSE(p.title.empty());
                REQUIRE_FALSE(p.meta.empty());
                REQUIRE_FALSE(p.meter.empty());

                const std::vector<IRect> parts = {p.title, p.meta,   p.identity, p.status,       p.meter,
                                                  p.key,   p.bypass, p.eye,      box->menuButton};
                for (const auto& r : parts)
                    CHECK((r.empty() || inside(r, box->rect)));
                for (std::size_t i = 0; i < parts.size(); ++i)
                    for (std::size_t j = i + 1; j < parts.size(); ++j)
                        CHECK_FALSE(overlaps(parts[i], parts[j]));
                // Ninguna parte pisa las zonas táctiles de los puertos (quedan en los carriles del módulo).
                for (const auto& r : parts)
                    for (const auto& zone : {box->inMainZone, box->inKeyZone, box->outZone})
                        CHECK_FALSE(overlaps(r, zone));

                // Orden vertical dentro de la celda del nombre.
                CHECK(p.title.bottom() <= p.meta.y);
                CHECK(p.meta.bottom() <= p.identity.y);
                CHECK(p.identity.bottom() <= (withKey ? p.meter.y : p.status.y));
                CHECK(p.meter.bottom() <= (withKey ? p.key.y : box->rect.bottom()));
                if (withKey)
                {
                    CHECK(p.key.bottom() <= box->rect.bottom());
                    CHECK(p.key.h >= ctl);
                    CHECK(p.key.w >= ctl);
                    CHECK(p.key == nodeKeyRect(*box, false));
                }
                // La miniatura es una imagen de verdad, no una tira: al menos 2*ctl de ancho y ctl de alto.
                CHECK(p.identity.w >= 2 * ctl);
                CHECK(p.identity.h >= ctl);
                // Objetivos táctiles: celda del bypass, ojo, «...» y las zonas de los puertos.
                for (const auto& r : {p.bypass, p.eye, box->menuButton, box->inMainZone, box->outZone})
                {
                    CHECK(r.w >= ctl);
                    CHECK(r.h >= ctl);
                }
                if (withKey)
                {
                    CHECK(box->inKeyZone.w >= ctl);
                    CHECK(box->inKeyZone.h >= ctl);
                }
            }
        }
}

// ---- CA3: nodeParts, rótulo del ⊕, ojo y hitTest a 125 y 150 %
// -----------------------------------------------------------------------

TEST_CASE(
    "ws210 label: the caption of a sum and of a joined plugin sits right above a tall layout at 125 and 150 percent",
    "[ws210][logic][chain]")
{
    for (const auto density : kDensities)
        for (const double zoom : {1.25, 1.5})
        {
            INFO("density " << static_cast<int>(density) << " zoom " << zoom);
            const int ctl = controlHeight(density);
            const int height = std::max(px(ctl / 2, zoom) - 2, 12);

            // La unión del motor: centrada sobre el punto, con el hueco entre columnas a cada lado.
            const auto st = sumState();
            const auto g = computeChainGeometry(st, density, zoom, true);
            const NodeId sumId = makeNodeId(NodeSpace::Host, 1);
            const auto* sum = g.find(sumId);
            REQUIRE(sum != nullptr);
            const auto label = joinLabelRect(st, *sum, height, false);
            REQUIRE_FALSE(label.empty());
            const int gap = px(ctl * 3 / 2, zoom);
            CHECK(label.w == sum->rect.w + 2 * gap - 8); // el zoom bien deducido: con 4*ctl de alto daría el doble
            CHECK(label.y == sum->rect.y - height - 1);
            CHECK(label.x + label.w / 2 == sum->rect.x + sum->rect.w / 2);
            for (const auto& box : g.boxes)
                CHECK_FALSE(overlaps(label, box.rect));

            // Un plugin con dos entradas: el rótulo, encima de su módulo alto y sin entrar en la fila de arriba.
            const auto joined = joinedPluginState();
            const auto gj = computeChainGeometry(joined, density, zoom, true);
            const auto* plug = gj.find(plNode(4));
            REQUIRE(plug != nullptr);
            REQUIRE(hasJoin(*joined.findNode(plNode(4))));
            const auto plabel = joinLabelRect(joined, *plug, height, false);
            REQUIRE_FALSE(plabel.empty());
            CHECK(plabel == IRect{plug->rect.x, plug->rect.y - height - 1, plug->rect.w, height});
            for (const auto& box : gj.boxes)
                CHECK_FALSE(overlaps(plabel, box.rect));
        }
}

TEST_CASE("ws210 hit: the KEY cell, the picture and the eye are where they are painted at 125 and 150 percent",
          "[ws210][logic][chain]")
{
    const auto st = sumState();
    for (const auto density : kDensities)
        for (const double zoom : kZooms)
        {
            INFO("density " << static_cast<int>(density) << " zoom " << zoom);
            const int ctl = controlHeight(density);
            const auto g = computeChainGeometry(st, density, zoom, true);
            const auto* box = g.find(plNode(3));
            REQUIRE(box != nullptr);
            const auto p = nodeParts(*box, false);
            const int tol = 4;

            // La celda KEY: el último objetivo táctil del módulo; arriba de ella ya no es KEY.
            CHECK(hitTest(st, g, centre(box->keyCell), tol).kind == HitKind::KeyCell);
            CHECK(hitTest(st, g, centre(box->keyCell), tol).node == plNode(3));
            CHECK(box->keyCell.h == box->unit);
            CHECK(box->keyCell.bottom() == box->rect.bottom());
            // Donde antes estaba la celda (la mitad de abajo del módulo bajo) ahora está la miniatura: es el cuerpo.
            const IPoint oldCellTop{p.name.x + p.name.w / 2, box->rect.y + box->rect.h / 2 + 2};
            CHECK(hitTest(st, g, oldCellTop, tol).kind == HitKind::Node);
            CHECK(hitTest(st, g, centre(p.identity), tol).kind == HitKind::Node);
            // El puerto key sigue siendo el puerto.
            CHECK(hitTest(st, g, {box->inKeyPoint.x, box->inKeyPoint.y}, tol).kind == HitKind::InPortKey);
            CHECK(hitTest(st, g, centre(box->menuButton), tol).kind == HitKind::MenuButton);

            // WS-226 (antes: el ojo medía `unit` = 44 px bajo «...»; ahora «...» y el ojo se reparten el alto del
            // módulo a partes iguales y el ojo llega al borde de abajo): en su columna, sin pisar la celda KEY ni la
            // miniatura.
            const auto eye = nodeEyeRect(*box, false);
            CHECK(eye == p.eye);
            CHECK(eye.x == box->menuButton.x);
            CHECK(eye.w == box->menuButton.w);
            CHECK(eye.y == box->menuButton.bottom());
            CHECK(eye.h == box->rect.h - box->menuButton.h); // antes: box->unit
            CHECK(std::abs(eye.h - box->menuButton.h) <= 1);
            CHECK(eye.h >= ctl);
            CHECK(eye.bottom() <= box->rect.bottom());
            CHECK_FALSE(overlaps(eye, box->keyCell));
            CHECK_FALSE(overlaps(eye, p.identity));
            // Sin celda KEY (EQ bajo), la parte de abajo del módulo es el cuerpo del nodo.
            const auto* eq = g.find(plNode(4));
            REQUIRE(eq != nullptr);
            CHECK(eq->keyCell.empty());
            CHECK(hitTest(st, g, {eq->rect.x + eq->rect.w / 2, eq->rect.bottom() - 3}, tol).kind == HitKind::Node);
        }
}

// ---- CA7: «Ajustar» con el botón
// ----------------------------------------------------------------------------------------------

TEST_CASE(
    "ws210 fit: a linear channel fits the same with and without thumbnails; with branches the canvas grows by rows",
    "[ws210][logic][chain]")
{
    // Canal lineal (entrada -> dos plugins en serie -> fin de canal): una sola fila.
    auto linear = makeEngine();
    const auto lin = consoleCanvas(linear->chainState(ch(1)));
    REQUIRE(lin.rowCount == 1);
    for (const auto& view : {std::pair{1058, 600}, std::pair{1366, 768}, std::pair{3000, 3000}})
    {
        INFO(view.first << "x" << view.second);
        const auto off = fitZoom(lin, Density::Normal, view.first, view.second, false);
        const auto on = fitZoom(lin, Density::Normal, view.first, view.second, true);
        // Una sola fila: el alto no manda en estos tamaños, así que el zoom es el mismo.
        CHECK(on.zoom == off.zoom);
        CHECK(on.level == off.level);
        CHECK(on.overview == off.overview);
        CHECK(on.fits == off.fits);
    }
    // Con muy poco alto el módulo alto puede obligar a reducir, nunca a ampliar.
    CHECK(fitZoom(lin, Density::Normal, 400, 300, true).zoom <= fitZoom(lin, Density::Normal, 400, 300, false).zoom);
    // Sin el argumento nuevo, igual que `false`.
    CHECK(fitZoom(lin, Density::Normal, 1058, 600).zoom == fitZoom(lin, Density::Normal, 1058, 600, false).zoom);

    // Con ramas: cada fila mide 4*ctl en vez de 2*ctl.
    for (const auto density : kDensities)
    {
        const int ctl = controlHeight(density);
        for (const int rows : {2, 3, 5})
        {
            INFO("rows " << rows);
            const auto st = branchesState(rows);
            const auto flat = computeChainGeometry(st, density, 1.0, false);
            const auto tall = computeChainGeometry(st, density, 1.0, true);
            CHECK(tall.width == flat.width);
            CHECK(flat.height == 2 * ctl + rows * 2 * ctl + (rows - 1) * (ctl / 2));
            CHECK(tall.height == 2 * ctl + rows * 4 * ctl + (rows - 1) * (ctl / 2));
            CHECK(tall.height - flat.height == rows * 2 * ctl);
        }
    }
    // Un lienzo que cabe a 150 % sin miniaturas y no con ellas baja de nivel (o a la vista general).
    const auto two = branchesState(2);
    const auto big = computeChainGeometry(two, Density::Normal, 1.5, false);
    const auto roomy = fitZoom(two, Density::Normal, big.width + 10, big.height, false);
    const auto tight = fitZoom(two, Density::Normal, big.width + 10, big.height, true);
    CHECK(roomy.zoom == 1.5);
    CHECK(tight.zoom < roomy.zoom);
    CHECK(tight.fits);
}

// ---- CA1: preferencia guardada
// ------------------------------------------------------------------------------------------------

TEST_CASE("ws210 prefs: chainThumbnails is absent by default, round-trips and keeps the other keys", "[ws210][prefs]")
{
    TempDir dir;
    {
        UiPrefs prefs(dir.path);
        CHECK_FALSE(prefs.load()); // sin archivo
        CHECK_FALSE(prefs.chainThumbnails.has_value());
        prefs.density = Density::Touch;
        prefs.showThumbnails = false;
        REQUIRE(prefs.save());
    }
    {
        UiPrefs prefs(dir.path);
        REQUIRE(prefs.load());
        CHECK_FALSE(prefs.chainThumbnails.has_value()); // ausente = apagado
        prefs.chainThumbnails = true;
        REQUIRE(prefs.save());
    }
    {
        std::ifstream in(UiPrefs(dir.path).file(), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(text.find("\"chainThumbnails\": true") != std::string::npos);
    }
    {
        UiPrefs prefs(dir.path);
        REQUIRE(prefs.load());
        REQUIRE(prefs.chainThumbnails.has_value());
        CHECK(*prefs.chainThumbnails);
        REQUIRE(prefs.density.has_value());
        CHECK(*prefs.density == Density::Touch); // lo demás no se pierde
        REQUIRE(prefs.showThumbnails.has_value());
        CHECK_FALSE(*prefs.showThumbnails);
        prefs.chainThumbnails = false;
        REQUIRE(prefs.save());
    }
    {
        UiPrefs prefs(dir.path);
        REQUIRE(prefs.load());
        REQUIRE(prefs.chainThumbnails.has_value());
        CHECK_FALSE(*prefs.chainThumbnails);
    }
}

TEST_CASE("ws210 prefs: a value of the wrong type is ignored and means off", "[ws210][prefs]")
{
    TempDir dir;
    {
        std::ofstream out(UiPrefs(dir.path).file(), std::ios::binary);
        out << R"({"version":1,"chainThumbnails":"si","density":"normal"})";
    }
    UiPrefs prefs(dir.path);
    REQUIRE(prefs.load());
    CHECK_FALSE(prefs.chainThumbnails.has_value());
    CHECK(prefs.density.has_value());
}
