// WS-214: la ganancia de entrada como fader en el borde izquierdo de la pantalla de plugin y fuera la ganancia de
// salida de la interfaz. Lógica pura, sin JUCE: anchos de las columnas con y sin la franja de entrada y cifras del
// hueco del editor con todo desplegado, plano de la franja y de la columna derecha sin su medidor de entrada, la regla
// de plegado con la franja, y la geometría de la Cadena (el fin de canal con su selector de salida y el ancho de
// siempre; la Entrada con la zona de la línea de ganancia sin cambiar ningún ancho). Nombres de TEST_CASE sólo ASCII;
// etiqueta [ws214].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace chain_test;

namespace
{
bool disjointRect(const PanelRect& a, const PanelRect& b)
{
    return a.empty() || b.empty() || a.right() <= b.x || b.right() <= a.x || a.bottom() <= b.y || b.bottom() <= a.y;
}

bool disjoint(const IRect& a, const IRect& b)
{
    return a.empty() || b.empty() || a.right() <= b.x || b.right() <= a.x || a.bottom() <= b.y || b.bottom() <= a.y;
}

bool inside(const IRect& inner, const IRect& outer)
{
    return inner.x >= outer.x && inner.y >= outer.y && inner.right() <= outer.right() &&
           inner.bottom() <= outer.bottom();
}

SideFoldInput noEditor(int bodyWidth, const PanelSideWidths& widths)
{
    SideFoldInput in;
    in.bodyWidth = bodyWidth;
    in.bodyHeight = 700;
    in.widths = widths;
    return in;
}
} // namespace

// ---- Anchos y hueco del editor --------------------------------------------------------------------------------------

TEST_CASE("ws214 logic: without the gains the widths are the old ones and with them the strip and the column are equal",
          "[ws214][logic]")
{
    // Sin las claves del motor: idénticos a los de WS-209
    const auto normal = panelSideWidths(44, 8);
    CHECK(normal.expanded == 220);
    CHECK(normal.rail == 52);
    CHECK(normal.right == 96);
    CHECK(normal.strip == 0);
    const auto touch = panelSideWidths(56, 12);
    CHECK(touch.right == 124);
    CHECK(touch.strip == 0);
    // Con ellas: margen 4 + medidor (meterWidth / 2) + hueco 4 + un fader de `ctl` + margen 4
    const auto n = panelSideWidths(44, 8, true, 24);
    CHECK(n.strip == 4 + 12 + 4 + 44 + 4);
    CHECK(n.strip == 68);
    CHECK(n.right == n.strip); // la columna derecha pierde el medidor de entrada y queda del mismo ancho
    CHECK(n.expanded == 220);
    CHECK(n.rail == 52);
    const auto t = panelSideWidths(56, 12, true, 28);
    CHECK(t.strip == 4 + 14 + 4 + 56 + 4);
    CHECK(t.strip == 82);
    CHECK(t.right == 82);
}

TEST_CASE("ws214 logic: the editor hole at 1366 with everything unfolded, with and without the strip, and folded",
          "[ws214][logic]")
{
    // Normal: cuerpo 1342 (1366 - 2 x 12); Táctil: 1334 (1366 - 2 x 16). Sin editor en el hueco nunca se pliega solo.
    const int bodyNormal = 1366 - 2 * 12, bodyTouch = 1366 - 2 * 16;
    // Sin franja (motor sin las claves): los números de WS-209 c
    CHECK(decideSideFold(noEditor(bodyNormal, panelSideWidths(44, 8))).holeWidth == 1010);
    CHECK(decideSideFold(noEditor(bodyTouch, panelSideWidths(56, 12))).holeWidth == 906);
    // Con franja: se resta la franja y su hueco hacia la cadena, y la columna derecha se estrecha. 962 / 854 están por
    // debajo del presupuesto del refinamiento (990 / 880) y se aceptaron el 2026-11-16 (faders de 44 / 56 px).
    const auto dn = decideSideFold(noEditor(bodyNormal, panelSideWidths(44, 8, true, 24)));
    CHECK(dn.stripWidth == 68);
    CHECK(dn.leftWidth == 220);
    CHECK(dn.rightWidth == 68);
    CHECK(dn.holeWidth == 1342 - 220 - (68 + 8) - 68 - 2 * 8);
    CHECK(dn.holeWidth == 962);
    const auto dt = decideSideFold(noEditor(bodyTouch, panelSideWidths(56, 12, true, 28)));
    CHECK(dt.stripWidth == 82);
    CHECK(dt.holeWidth == 1334 - 280 - (82 + 12) - 82 - 2 * 12);
    CHECK(dt.holeWidth == 854);
    // La franja se pliega con la cadena: con las dos columnas plegadas el hueco no cambia (1222 / 1182)
    for (const auto& c : {std::pair<int, PanelSideWidths>{bodyNormal, panelSideWidths(44, 8, true, 24)},
                          std::pair<int, PanelSideWidths>{bodyNormal, panelSideWidths(44, 8)}})
    {
        auto in = noEditor(c.first, c.second);
        in.userCollapsedLeft = true;
        in.userCollapsedRight = true;
        const auto d = decideSideFold(in);
        CHECK(d.stripWidth == 0);
        CHECK(d.holeWidth == 1222);
    }
    for (const auto& w : {panelSideWidths(56, 12, true, 28), panelSideWidths(56, 12)})
    {
        auto in = noEditor(bodyTouch, w);
        in.userCollapsedLeft = true;
        in.userCollapsedRight = true;
        const auto d = decideSideFold(in);
        CHECK(d.stripWidth == 0);
        CHECK(d.holeWidth == 1182);
    }
    // Sólo la cadena plegada: la franja desaparece con ella y la derecha sigue estrecha
    auto in = noEditor(bodyNormal, panelSideWidths(44, 8, true, 24));
    in.userCollapsedLeft = true;
    const auto d = decideSideFold(in);
    CHECK(d.stripWidth == 0);
    CHECK(d.holeWidth == 1342 - 52 - 68 - 16);
}

TEST_CASE("ws214 logic: the fold rule counts the strip when it decides whether the editor fits", "[ws214][logic]")
{
    // Un editor de 1000 px de ancho natural cabe en 1010 (sin franja) pero no en 962 (con ella): se pliega la cadena (y
    // la franja con ella) y el hueco pasa a 1206 (derecha desplegada) sin pedir más
    SideFoldInput in = noEditor(1342, panelSideWidths(44, 8));
    in.editorInHole = true;
    in.need = {true, 1000, 600};
    in.bodyHeight = 700;
    CHECK(decideSideFold(in).left == SideFold::Expanded);
    in.widths = panelSideWidths(44, 8, true, 24);
    const auto d = decideSideFold(in);
    CHECK(d.left == SideFold::Collapsed);
    CHECK(d.leftReason == SideFoldReason::Auto);
    CHECK(d.stripWidth == 0);
    CHECK(d.right == SideFold::Expanded);
    CHECK(d.holeWidth == 1342 - 52 - 68 - 16);
}

// ---- Planos ---------------------------------------------------------------------------------------------------------

TEST_CASE("ws214 logic: the strip plan has the value, the label, a meter beside a fader of one touch target, and 0 dB",
          "[ws214][logic][touch]")
{
    struct Case
    {
        int ctl, gap, meter, faderMin, valueLine, labelH;
    };
    for (const auto& c : {Case{44, 8, 24, 104, 24, 20}, Case{56, 12, 28, 128, 28, 22}})
        for (const int h : {560, 640, 700, 900, 1000})
        {
            const int w = panelSideWidths(c.ctl, c.gap, true, c.meter).strip;
            const auto p = planPanelInputStrip(w, h, c.ctl, c.gap, c.meter, c.faderMin, c.valueLine, c.labelH);
            INFO("ctl " << c.ctl << " alto " << h);
            CHECK(p.value.h == c.ctl); // la cifra es un botón de un objetivo táctil (toque = teclear)
            CHECK(p.label.h == c.labelH);
            CHECK(p.meter.w == c.meter / 2);
            CHECK(p.fader.w == c.ctl); // un objetivo táctil de ancho
            CHECK(p.meter.h == p.fader.h);
            CHECK(p.meter.y == p.fader.y);
            CHECK(p.meter.right() + kPanelColumnMeterGap == p.fader.x);
            CHECK(p.fader.right() + kPanelColumnInset == w);
            CHECK(p.label.bottom() == p.value.y); // «ENTRADA» encima de la cifra
            CHECK(p.value.bottom() + c.gap == p.zone.y);
            CHECK(p.zone.bottom() + c.gap + c.ctl + kPanelColumnInset <= h); // queda libre el hueco de la «M»
            CHECK(disjointRect(p.value, p.label));
            CHECK(disjointRect(p.label, p.zone));
            CHECK(disjointRect(p.meter, p.fader));
            CHECK(p.fits);
        }
    // Demasiado bajo: lo dice y nunca sale negativo
    const auto tiny = planPanelInputStrip(68, 100, 44, 8, 24, 104, 24, 20);
    CHECK_FALSE(tiny.fits);
    CHECK(tiny.fader.h >= 0);
}

TEST_CASE("ws214 logic: the strip and the right column have the same zone so the two faders and the labels line up",
          "[ws214][logic]")
{
    for (const int h : {600, 700, 900})
    {
        const int w = panelSideWidths(44, 8, true, 24).strip;
        const auto strip = planPanelInputStrip(w, h, 44, 8, 24, 104, 24, 20);
        const auto col = planPanelChannelColumn(w, h, 44, 8, 24, 104, 24, true, false, 20);
        CHECK(strip.label.y < col.label.y); // «ENTRADA» arriba, encima de su cifra; «SALIDA» bajo el botón de plegar
        CHECK(strip.label.h == col.label.h);
        CHECK(strip.zone.y == col.zone.y);
        CHECK(strip.zone.h == col.zone.h);
        CHECK(strip.fader.w == col.fader.w);
        CHECK(strip.fader.y == col.fader.y);
        CHECK(strip.fader.h == col.fader.h);
        CHECK(strip.meter.w == col.meterOut.w);
        CHECK(col.meterIn.empty());
        CHECK(col.fader.x == kPanelColumnInset);
        CHECK(strip.zone.bottom() ==
              col.zone.bottom()); // los dos faders acaban a la par; bajo el de entrada no hay nada
        // Sin el rótulo (motor sin franja) la columna es la de siempre
        const auto plain = planPanelChannelColumn(96, h, 44, 8, 24, 104, 24, true, true, 0);
        CHECK(plain.label.empty());
        CHECK(plain.zone.y == 4 + 44 + 8);
    }
}

// ---- Geometría de la Cadena -----------------------------------------------------------------------------------------

TEST_CASE(
    "ws214 geometry: the route selector sits in the end of channel and the widths are the ones of before WS-211 c",
    "[ws214][logic][touch]")
{
    auto engine = makeEngine();
    for (const auto density : {Density::Normal, Density::Touch})
        for (const double zoom : {0.5, 1.0, 1.25, 1.5})
            for (const bool tall : {false, true})
                for (const std::uint32_t channel : {1u, 3u}) // un canal y un bus
                {
                    const auto st = consoleCanvas(engine->chainState(ch(channel)));
                    const auto off = computeChainGeometry(st, density, zoom, tall, false);
                    const auto on = computeChainGeometry(st, density, zoom, tall, true);
                    INFO("densidad " << static_cast<int>(density) << " zoom " << zoom << " alto " << tall << " canal "
                                     << channel);
                    const int ctl = controlHeight(density);
                    // La línea de ganancia de la Entrada no cambia ningún ancho, alto ni posición
                    CHECK(on.width == off.width);
                    CHECK(on.height == off.height);
                    REQUIRE(on.boxes.size() == off.boxes.size());
                    for (std::size_t i = 0; i < on.boxes.size(); ++i)
                    {
                        CHECK(on.boxes[i].rect == off.boxes[i].rect);
                        if (on.boxes[i].kind == ChainNodeKind::Input)
                        {
                            // con la línea bajo el selector, éste cede el alto de la línea (nunca baja de un objetivo
                            // táctil)
                            CHECK(on.boxes[i].patchCell.x == off.boxes[i].patchCell.x);
                            CHECK(on.boxes[i].patchCell.y == off.boxes[i].patchCell.y);
                            CHECK(on.boxes[i].patchCell.w == off.boxes[i].patchCell.w);
                            CHECK(on.boxes[i].patchCell.h <= off.boxes[i].patchCell.h);
                            if (!on.boxes[i].patchCell.empty())
                                CHECK(on.boxes[i].patchCell.h >= ctl);
                        }
                        else
                            CHECK(on.boxes[i].patchCell == off.boxes[i].patchCell);
                        CHECK(on.boxes[i].routeCell == off.boxes[i].routeCell);
                        CHECK(on.boxes[i].menuButton == off.boxes[i].menuButton);
                        CHECK(on.boxes[i].outZone == off.boxes[i].outZone);
                        if (on.boxes[i].kind != ChainNodeKind::Input)
                            CHECK(on.boxes[i].gainCell.empty());
                        CHECK(off.boxes[i].gainCell.empty());
                        if (zoom < 1.0)
                        {
                            CHECK(on.boxes[i].gainCell.empty());
                            CHECK(on.boxes[i].routeCell.empty()); // en la vista general no hay celdas
                        }
                    }
                    if (zoom < 1.0)
                        continue;
                    // El fin de canal mide lo que medía (5 x ctl a 100 %) y lleva el selector, sin celda de ganancia
                    const auto* pre = on.find(preNode(channel));
                    REQUIRE(pre != nullptr);
                    CHECK(pre->rect.w == static_cast<int>(std::lround(5.0 * ctl * zoom)));
                    REQUIRE_FALSE(pre->routeCell.empty());
                    CHECK(pre->gainCell.empty());
                    CHECK(inside(pre->routeCell, pre->rect));
                    CHECK(pre->routeCell.h >= ctl);
                    CHECK(pre->routeCell.w >= 4 * ctl - 1);
                    CHECK(disjoint(pre->routeCell, pre->inMainZone));
                    CHECK(nodeParts(*pre, false).header.bottom() <= pre->routeCell.y); // bajo la banda del tipo
                    const IPoint c{pre->routeCell.x + pre->routeCell.w / 2, pre->routeCell.y + pre->routeCell.h / 2};
                    CHECK(hitTest(st, on, c, 6).kind == HitKind::RouteCell);
                    CHECK(hitTest(st, on, c, 6).node == preNode(channel));
                    // La Entrada de un canal conserva su selector y la de un bus no tiene
                    const auto* in = on.find(inNode(channel));
                    REQUIRE(in != nullptr);
                    CHECK(in->rect.w == static_cast<int>(std::lround(6.0 * ctl * zoom)));
                    if (channel == 1u)
                        CHECK_FALSE(in->patchCell.empty());
                    else
                        CHECK(in->patchCell.empty());
                    // La zona de la línea de ganancia, dentro del nodo y sin pisar nada
                    REQUIRE_FALSE(in->gainCell.empty());
                    CHECK(inside(in->gainCell, in->rect));
                    CHECK(disjoint(in->gainCell, in->patchCell));
                    CHECK(disjoint(in->gainCell, in->outZone));
                    // WS-226 (antes: «DEBAJO del selector», gainCell.y == patchCell.bottom() y h >= 12): el nodo no
                    // crece y el selector deja sus dos márgenes, así que ya no cabe debajo; la línea va a la derecha de
                    // la banda del tipo, como la de un bus
                    {
                        CHECK(in->gainCell.y == in->rect.y);
                        CHECK(nodeParts(*in, false).header.bottom() == in->gainCell.bottom());
                        CHECK(in->gainCell.x >= in->rect.x + 2 * ctl);
                    }
                    const IPoint g{in->gainCell.x + in->gainCell.w / 2, in->gainCell.y + in->gainCell.h / 2};
                    CHECK(hitTest(st, on, g, 6).kind == HitKind::GainCell);
                    CHECK(hitTest(st, on, g, 6).node == inNode(channel));
                    // Ningún módulo de plugin se pisa con ellas
                    for (const auto& box : on.boxes)
                        if (box.kind == ChainNodeKind::Plugin)
                        {
                            CHECK(disjoint(box.rect, in->gainCell));
                            CHECK(disjoint(box.rect, pre->routeCell));
                        }
                }
}

TEST_CASE("ws214 geometry: with two branches the route selector leaves a line below it for the join caption",
          "[ws214][logic]")
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    MockEngine engine(s, EditionLimits::unlimited());
    for (const auto density : {Density::Normal, Density::Touch})
        for (const double zoom : {1.0, 1.5})
        {
            const auto st = consoleCanvas(engine.chainState(ch(2)));
            const auto g = computeChainGeometry(st, density, zoom, true, false);
            const auto* pre = g.find(preNode(2));
            REQUIRE(pre != nullptr);
            REQUIRE_FALSE(pre->routeCell.empty());
            CHECK(pre->routeCell.bottom() < pre->rect.bottom()); // queda sitio para «2 ramas · PDC ...»
            CHECK(pre->routeCell.h >= controlHeight(density));   // y el selector sigue siendo un objetivo táctil
            for (const auto& box : g.boxes)
                if (box.id != pre->id)
                    CHECK(disjoint(box.rect, pre->routeCell));
        }
}

TEST_CASE("ws214 geometry: the input gain line also fits in a branched channel without touching its modules",
          "[ws214][logic]")
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    MockEngine engine(s, EditionLimits::unlimited());
    for (const auto density : {Density::Normal, Density::Touch})
        for (const double zoom : {1.0, 1.25, 1.5})
            for (const bool tall : {false, true})
            {
                const auto st = consoleCanvas(engine.chainState(ch(2)));
                const auto off = computeChainGeometry(st, density, zoom, tall, false);
                const auto on = computeChainGeometry(st, density, zoom, tall, true);
                INFO("densidad " << static_cast<int>(density) << " zoom " << zoom << " alto " << tall);
                CHECK(on.width == off.width);
                CHECK(on.height == off.height);
                const auto* in = on.find(inNode(2));
                REQUIRE(in != nullptr);
                REQUIRE_FALSE(in->gainCell.empty());
                CHECK(inside(in->gainCell, in->rect));
                CHECK(disjoint(in->gainCell, in->patchCell));
                CHECK(in->patchCell.h >= controlHeight(density));
                for (const auto& box : on.boxes)
                    if (box.id != in->id)
                    {
                        CHECK(disjoint(box.rect, in->gainCell));
                        CHECK(box.rect == off.find(box.id)->rect);
                    }
                const IPoint g{in->gainCell.x + in->gainCell.w / 2, in->gainCell.y + in->gainCell.h / 2};
                CHECK(hitTest(st, on, g, 6).kind == HitKind::GainCell);
            }
}
