// WS-209 (c): lógica pura de la columna izquierda (la cadena en tarjetas) y de la regla de plegado de las dos columnas:
// `editorNeed`, `decideSideFold` (tabla de casos), `buildSideCards` y el reparto de la fila sin pestañas de plugin
// (`planPanelBar` con título). Sin JUCE. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/BarsLogic.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
/// 1366 x 768 Normal: cuerpo = 1366 − 2·12 = 1342 de ancho y ≈ 640 de alto.
SideFoldInput normal1366(int needW, int needH, bool known = true)
{
    SideFoldInput in;
    in.bodyWidth = 1342;
    in.bodyHeight = 640;
    in.widths = panelSideWidths(44, 8);
    in.need.known = known;
    in.need.width = needW;
    in.need.height = needH;
    in.editorInHole = true;
    return in;
}

EditorSizeInfo size(int w, int h, bool resizable = false, int minW = 0, int minH = 0)
{
    EditorSizeInfo s;
    s.known = true;
    s.width = w;
    s.height = h;
    s.resizable = resizable;
    s.minWidth = minW;
    s.minHeight = minH;
    return s;
}
} // namespace

TEST_CASE("ws209c logic: the editor need is the minimum if resizable, the natural size if not",
          "[ws209][ws209c][logic]")
{
    const auto fixed = editorNeed(size(800, 536));
    CHECK(fixed.known);
    CHECK(fixed.width == 800);
    CHECK(fixed.height == 536);
    const auto flexible = editorNeed(size(1200, 800, true, 600, 400));
    CHECK(flexible.width == 600);
    CHECK(flexible.height == 400);
    CHECK_FALSE(editorNeed(EditorSizeInfo{}).known);
    CHECK_FALSE(editorNeed(size(0, 0)).known);
}

TEST_CASE("ws209c logic: both columns stay open when the editor fits (the examples of the Refinamiento at 1366 x 768)",
          "[ws209][ws209c][logic]")
{
    // TDR Nova 800 x 536: hueco con las dos desplegadas = 1342 − 220 − 96 − 16 = 1010
    auto d = decideSideFold(normal1366(800, 536));
    CHECK(d.left == SideFold::Expanded);
    CHECK(d.right == SideFold::Expanded);
    CHECK(d.holeWidth == 1010);
    CHECK(d.leftReason == SideFoldReason::None);
    // un editor redimensionable con mínimo 600 x 400 también cabe
    d = decideSideFold(normal1366(600, 400));
    CHECK(d.left == SideFold::Expanded);
    CHECK(d.right == SideFold::Expanded);
}

TEST_CASE("ws209c logic: an editor that does not fit folds the left column first and only then the right one",
          "[ws209][ws209c][logic]")
{
    // 1100 x 680: s = 640/680 = 0,94 y w = 1035 > 1010 -> izquierda plegada (hueco 1342 − 52 − 96 − 16 = 1178 >= 1035)
    auto d = decideSideFold(normal1366(1100, 680));
    CHECK(d.left == SideFold::Collapsed);
    CHECK(d.leftReason == SideFoldReason::Auto);
    CHECK(d.right == SideFold::Expanded);
    CHECK(d.holeWidth == 1178);

    // 1300 x 600: no cabe ni con la izquierda plegada (1178) -> también la derecha; hueco máximo 1342 − 52 − 52 − 16
    d = decideSideFold(normal1366(1300, 600));
    CHECK(d.left == SideFold::Collapsed);
    CHECK(d.right == SideFold::Collapsed);
    CHECK(d.leftReason == SideFoldReason::Auto);
    CHECK(d.rightReason == SideFoldReason::Auto);
    CHECK(d.leftWidth == 52);
    CHECK(d.rightWidth == 52);
    CHECK(d.holeWidth == 1222);
}

TEST_CASE("ws209c logic: when the height decides the scale, folding does not help and nothing folds",
          "[ws209][ws209c][logic]")
{
    // 2000 x 1600: s = 0,4 -> w = 800 <= 1010: cabe a la escala que ya impone el alto
    const auto d = decideSideFold(normal1366(2000, 1600));
    CHECK(d.left == SideFold::Expanded);
    CHECK(d.right == SideFold::Expanded);
}

TEST_CASE("ws209c logic: at 1280 the same rule applies with the narrower body", "[ws209][ws209c][logic]")
{
    SideFoldInput in = normal1366(900, 536);
    in.bodyWidth = 1256; // 1280 − 24
    in.bodyHeight = 600;
    // hueco desplegado = 1256 − 220 − 96 − 16 = 924 >= 900: cabe
    auto d = decideSideFold(in);
    CHECK(d.left == SideFold::Expanded);
    CHECK(d.holeWidth == 924);
    in.need.width = 950;
    d = decideSideFold(in);
    CHECK(d.left == SideFold::Collapsed); // 924 < 950; plegada: 1092 >= 950
    CHECK(d.right == SideFold::Expanded);
    in.need.width = 1150;
    d = decideSideFold(in);
    CHECK(d.left == SideFold::Collapsed);
    CHECK(d.right == SideFold::Collapsed);
}

TEST_CASE("ws209c logic: the hysteresis keeps a folded column folded until the editor fits with 24 px to spare",
          "[ws209][ws209c][logic]")
{
    auto in = normal1366(1005, 536); // cabe justo en 1010
    CHECK(decideSideFold(in).left == SideFold::Expanded);
    in.autoBeforeLeft = true; // antes se plegó sola: ahora exige 1010 − 24 = 986 libres
    CHECK(decideSideFold(in).left == SideFold::Collapsed);
    in.need.width = 985;
    CHECK(decideSideFold(in).left == SideFold::Expanded);
    // y la misma histéresis en la derecha
    in = normal1366(1170, 500); // con la izquierda plegada: hueco 1178 con la derecha desplegada
    CHECK(decideSideFold(in).right == SideFold::Expanded);
    in.autoBeforeRight = true;
    CHECK(decideSideFold(in).right == SideFold::Collapsed);
}

TEST_CASE("ws209c logic: without an editor in the hole nothing folds by itself", "[ws209][ws209c][logic]")
{
    auto in = normal1366(5000, 400);
    in.editorInHole = false;
    auto d = decideSideFold(in);
    CHECK(d.left == SideFold::Expanded);
    CHECK(d.right == SideFold::Expanded);
    in.reducedWhileExpanded = true;
    in.need.known = false;
    d = decideSideFold(in);
    CHECK(d.left == SideFold::Expanded);
    // las preferencias del usuario sí valen (lista genérica, hoja, flotante)
    in.userCollapsedLeft = true;
    in.userCollapsedRight = true;
    d = decideSideFold(in);
    CHECK(d.left == SideFold::Collapsed);
    CHECK(d.right == SideFold::Collapsed);
    CHECK(d.leftReason == SideFoldReason::User);
    CHECK(d.rightReason == SideFoldReason::User);
    CHECK(d.holeWidth == 1342 - 52 - 52 - 16);
}

TEST_CASE("ws209c logic: a user preference or touch beats the automatic rule", "[ws209][ws209c][logic]")
{
    auto in = normal1366(800, 536); // cabría desplegada
    in.userCollapsedLeft = true;
    auto d = decideSideFold(in);
    CHECK(d.left == SideFold::Collapsed);
    CHECK(d.leftReason == SideFoldReason::User);
    CHECK(d.right == SideFold::Expanded); // la derecha sólo se pliega sola si con la izquierda plegada sigue sin caber
    // un editor ancho con la izquierda plegada a mano: la derecha decide por su cuenta
    in = normal1366(1300, 600);
    in.userCollapsedLeft = true;
    d = decideSideFold(in);
    CHECK(d.left == SideFold::Collapsed);
    CHECK(d.leftReason == SideFoldReason::User);
    CHECK(d.right == SideFold::Collapsed);
    CHECK(d.rightReason == SideFoldReason::Auto);
    // «›» sobre una columna plegada sola: se despliega sólo para este plugin (override) y el resto sigue
    in = normal1366(1300, 600);
    in.overrideLeft = SideFold::Expanded;
    d = decideSideFold(in);
    CHECK(d.left == SideFold::Expanded);
    CHECK(d.leftReason == SideFoldReason::User);
    CHECK(d.right == SideFold::Expanded); // sólo se mira la derecha con la izquierda plegada
    in.overrideRight = SideFold::Collapsed;
    d = decideSideFold(in);
    CHECK(d.right == SideFold::Collapsed);
    // el override a «desplegada» de la derecha gana a la regla automática
    in = normal1366(1300, 600);
    in.overrideRight = SideFold::Expanded;
    d = decideSideFold(in);
    CHECK(d.left == SideFold::Collapsed);
    CHECK(d.right == SideFold::Expanded);
    CHECK(d.rightReason == SideFoldReason::User);
}

TEST_CASE("ws209c logic: without editorSize the fallback folds the left column once", "[ws209][ws209c][logic]")
{
    auto in = normal1366(0, 0, false);
    CHECK(decideSideFold(in).left == SideFold::Expanded);
    in.reducedWhileExpanded = true;
    auto d = decideSideFold(in);
    CHECK(d.left == SideFold::Collapsed);
    CHECK(d.leftReason == SideFoldReason::AutoFallback);
    CHECK(d.right == SideFold::Expanded);
}

TEST_CASE("ws209c logic: the decision never oscillates for the same geometry", "[ws209][ws209c][logic]")
{
    for (int needW = 600; needW <= 1500; needW += 25)
    {
        auto in = normal1366(needW, 500);
        const auto first = decideSideFold(in);
        // alimentar la decisión como «antes» y repetir: con la misma geometría no cambia
        in.autoBeforeLeft = first.leftReason == SideFoldReason::Auto;
        in.autoBeforeRight = first.rightReason == SideFoldReason::Auto;
        const auto again = decideSideFold(in);
        INFO("necesita " << needW);
        CHECK(again.left == first.left);
        CHECK(again.right == first.right);
        CHECK(again.holeWidth >= first.holeWidth - 0);
    }
}

TEST_CASE("ws209c logic: the cards follow the chain order and carry the state of each plugin", "[ws209][ws209c][logic]")
{
    RackState rack;
    ChannelView a;
    a.id = ChannelId{1};
    for (std::uint32_t n = 1; n <= 3; ++n)
    {
        SlotView s;
        s.id = PluginId{n};
        s.label = n == 1 ? "Pro-Q 4" : (n == 2 ? "Comp voz" : "Gate");
        s.format = "VST3";
        s.latencyMs = n == 2 ? 1.5f : 0.0f;
        s.bypass = n == 3;
        s.missing = n == 2;
        s.thumbnail.revision = n == 1 ? 7 : 0;
        s.thumbnail.width = n == 1 ? 256 : 0;
        s.thumbnail.height = n == 1 ? 160 : 0;
        a.slots.push_back(s);
    }
    ChannelView b;
    b.id = ChannelId{2};
    SlotView other;
    other.id = PluginId{9};
    other.label = "Otro";
    b.slots.push_back(other);
    rack.channels = {a, b};
    const auto cards = buildSideCards(rack, PluginId{2}, {PluginId{3}});
    REQUIRE(cards.size() == 3);
    CHECK(cards[0].plugin == PluginId{1});
    CHECK(cards[1].plugin == PluginId{2});
    CHECK(cards[2].plugin == PluginId{3});
    CHECK(cards[1].current);
    CHECK_FALSE(cards[0].current);
    CHECK(cards[0].glyph == "PQ");
    CHECK(cards[0].thumbnail.present());
    CHECK_FALSE(cards[1].thumbnail.present());
    CHECK(cards[1].missing);
    CHECK(cards[1].latencyMs == 1.5);
    CHECK(cards[0].latencyMs < 0.0);
    CHECK(cards[2].bypass);
    CHECK(cards[2].floating);
    CHECK_FALSE(cards[0].floating);
    CHECK(buildSideCards(rack, PluginId{99}, {}).empty());
}

TEST_CASE(
    "ws209c logic: the row without plugin tabs reserves no plus button and shortens the title before the selector",
    "[ws209][ws209c][logic]")
{
    PanelBarMeasure m;
    m.width = 1342;
    m.gap = 8;
    m.ctl = 44;
    m.nChannels = 4;
    m.nPlugins = 0;
    m.backLabelled = 110;
    m.paramsLabelled = 150;
    m.floatLabelled = 110;
    m.listenLabelled = 200;
    m.titleW = 160;
    const auto roomy = planPanelBar(m);
    CHECK(roomy.fits);
    CHECK(roomy.channelsShown == 4);
    CHECK_FALSE(roomy.scrolls);
    // Una fila estrecha: el selector conserva un botón como mínimo y el reparto sigue cabiendo
    m.width = 700;
    const auto tight = planPanelBar(m);
    CHECK(tight.channelsShown >= 1);
    CHECK(tight.tabs.x + tight.tabs.width <= m.width);
}

TEST_CASE("ws209c logic: an editor exactly as wide as the hole fits; one pixel more folds", "[ws209][ws209c][logic]")
{
    // hueco con todo desplegado a 1366 Normal = 1010: el límite es `>` (cabe justo)
    CHECK(decideSideFold(normal1366(1010, 400)).left == SideFold::Expanded);
    CHECK(decideSideFold(normal1366(1011, 400)).left == SideFold::Collapsed);
    // con la cadena plegada el hueco es 1178: 1178 cabe, 1179 recoge también la derecha
    auto d = decideSideFold(normal1366(1178, 400));
    CHECK(d.left == SideFold::Collapsed);
    CHECK(d.right == SideFold::Expanded);
    d = decideSideFold(normal1366(1179, 400));
    CHECK(d.right == SideFold::Collapsed);
}

TEST_CASE("ws209c logic: sweeping the editor width up and down with the hysteresis never flips twice for one width",
          "[ws209][ws209c][logic]")
{
    // sube hasta 1300 y baja: cada ancho da una decisión estable (la que dé con el estado «antes» propio)
    SideFoldDecision prev;
    bool wasAuto = false, wasAutoRight = false;
    int flips = 0;
    for (int step = 0; step < 2 * 30; ++step)
    {
        const int w = step < 30 ? 800 + step * 20 : 800 + (59 - step) * 20;
        auto in = normal1366(w, 500);
        in.autoBeforeLeft = wasAuto;
        in.autoBeforeRight = wasAutoRight;
        const auto d = decideSideFold(in);
        // repetir con la misma entrada y el «antes» nuevo no cambia nada
        in.autoBeforeLeft = d.leftReason == SideFoldReason::Auto;
        in.autoBeforeRight = d.rightReason == SideFoldReason::Auto;
        const auto again = decideSideFold(in);
        INFO("ancho " << w);
        CHECK(again.left == d.left);
        CHECK(again.right == d.right);
        if (step > 0 && (d.left != prev.left || d.right != prev.right))
            ++flips;
        prev = d;
        wasAuto = in.autoBeforeLeft;
        wasAutoRight = in.autoBeforeRight;
    }
    // de 800 a 1300 hay dos cambios (izquierda, derecha) y al bajar, con la histéresis, otros dos: nunca más
    CHECK(flips == 4);
}
