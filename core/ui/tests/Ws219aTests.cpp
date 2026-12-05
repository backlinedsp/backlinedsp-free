// WS-219 (a): columnas de fader de ancho ajustable en la pantalla de plugin. Lógica pura, sin JUCE: los tres tamaños
// exactos (68 / 96 / 128 px en Normal y 82 / 110 / 140 px en Táctil con la franja), el tamaño más cercano al soltar, el
// hueco del editor a 1366 y 1920 con cada tamaño, la regla de plegado con cada tamaño (tabla de casos), el plano de la
// franja y de la columna del canal con más ancho (crecen medidor y fader, el alto no cambia, nada se solapa) y la
// preferencia `pluginFaderSize` por densidad. Nombres de TEST_CASE sólo ASCII; etiqueta [ws219a].

#include "backlinedsp/ui/rack/PanelSideLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace backlinedsp::ui;

namespace
{
bool disjointRect(const PanelRect& a, const PanelRect& b)
{
    return a.empty() || b.empty() || a.right() <= b.x || b.right() <= a.x || a.bottom() <= b.y || b.bottom() <= a.y;
}

bool insideRect(const PanelRect& inner, const PanelRect& outer)
{
    return inner.x >= outer.x && inner.y >= outer.y && inner.right() <= outer.right() &&
           inner.bottom() <= outer.bottom();
}

SideFoldInput hole(int bodyWidth, const PanelSideWidths& widths)
{
    SideFoldInput in;
    in.bodyWidth = bodyWidth;
    in.bodyHeight = 700;
    in.widths = widths;
    return in;
}

struct TempDir
{
    TempDir()
    {
        path = std::filesystem::temp_directory_path() / "ws219a-prefs";
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    std::filesystem::path path;
};
} // namespace

TEST_CASE("ws219a logic: the three sizes are exact in Normal and Touch", "[ws219a][logic]")
{
    // Normal 68 / 96 / 128 y Táctil 82 / 110 / 140 con la franja; la columna derecha mide lo mismo
    const int normal[3] = {68, 96, 128}, touch[3] = {82, 110, 140};
    for (int size = 0; size < kPanelFaderSizes; ++size)
    {
        INFO("tamano " << size);
        const auto n = panelSideWidths(44, 8, true, 24, panelFaderExtra(false, size));
        CHECK(n.strip == normal[size]);
        CHECK(n.right == normal[size]);
        CHECK(n.expanded == 220);
        CHECK(n.rail == 52);
        const auto t = panelSideWidths(56, 12, true, 28, panelFaderExtra(true, size));
        CHECK(t.strip == touch[size]);
        CHECK(t.right == touch[size]);
        CHECK(t.expanded == 280);
    }
    // el tamano de serie no cambia ningun ancho de antes
    CHECK(panelSideWidths(44, 8, true, 24, 0).strip == panelSideWidths(44, 8, true, 24).strip);
    CHECK(panelSideWidths(44, 8).right == 96);
    CHECK(panelSideWidths(56, 12).right == 124);
    // sin las claves del motor (sin franja) la columna derecha crece lo mismo
    CHECK(panelSideWidths(44, 8, false, 0, panelFaderExtra(false, 2)).right == 96 + 60);
    CHECK(panelSideWidths(44, 8, false, 0, panelFaderExtra(false, 2)).strip == 0);
    // un tamano raro vale el de serie
    CHECK(panelFaderSizeClamp(-1) == 0);
    CHECK(panelFaderSizeClamp(3) == 0);
    CHECK(panelFaderSizeClamp(7) == 0);
    CHECK(panelFaderSizeClamp(2) == 2);
    CHECK(panelFaderExtra(false, 9) == 0);
}

TEST_CASE("ws219a logic: letting go snaps to the nearest of the three sizes", "[ws219a][logic]")
{
    for (const bool touch : {false, true})
    {
        const int e0 = panelFaderExtra(touch, 0), e1 = panelFaderExtra(touch, 1), e2 = panelFaderExtra(touch, 2);
        CHECK(panelFaderSizeNearest(touch, e0) == 0);
        CHECK(panelFaderSizeNearest(touch, e1) == 1);
        CHECK(panelFaderSizeNearest(touch, e2) == 2);
        const int mid01 = (e0 + e1) / 2, mid12 = (e1 + e2) / 2; // 14 y 44 (Normal), 14 y 43 (Táctil)
        CHECK(panelFaderSizeNearest(touch, mid01 - 1) == 0);
        CHECK(panelFaderSizeNearest(touch, mid01) == 0); // empate: el menor
        CHECK(panelFaderSizeNearest(touch, mid01 + 1) == 1);
        CHECK(panelFaderSizeNearest(touch, mid12 - 1) == 1);
        CHECK(panelFaderSizeNearest(touch, mid12) == 1); // empate: el menor
        CHECK(panelFaderSizeNearest(touch, mid12 + 1) == 2);
        CHECK(panelFaderSizeNearest(touch, 500) == 2);
        CHECK(panelFaderSizeNearest(touch, -30) == 0);
    }
}

TEST_CASE("ws219a logic: the editor hole at 1366 and 1920 with each size", "[ws219a][logic]")
{
    // Cuerpo: 1366 - 2 x 12 = 1342 y 1920 - 24 = 1896 (Normal); 1366 - 32 = 1334 y 1888 (Táctil).
    // hueco = cuerpo - cadena - (franja + gap) - columna derecha - 2 x gap
    struct Case
    {
        bool touch;
        int body, size, hole, strip;
    };
    const Case cases[] = {
        {false, 1342, 0, 962, 68},  {false, 1342, 1, 906, 96},   {false, 1342, 2, 842, 128}, {false, 1896, 0, 1516, 68},
        {false, 1896, 1, 1460, 96}, {false, 1896, 2, 1396, 128}, {true, 1334, 0, 830, 82},   {true, 1334, 1, 774, 110},
        {true, 1334, 2, 714, 140},  {true, 1888, 0, 1384, 82},   {true, 1888, 1, 1328, 110}, {true, 1888, 2, 1268, 140},
    };
    for (const auto& c : cases)
    {
        INFO((c.touch ? "Tactil " : "Normal ") << c.body << " tamano " << c.size);
        const int ctl = c.touch ? 56 : 44, gap = c.touch ? 12 : 8, meter = c.touch ? 28 : 24;
        const auto w =
            panelSideWidths(ctl, gap, true, meter, panelFaderExtra(c.touch, c.size), panelEdgeGap(c.touch, gap));
        const auto d = decideSideFold(hole(c.body, w));
        CHECK(d.stripWidth == c.strip);
        CHECK(d.rightWidth == c.strip);
        CHECK(d.holeWidth == c.body - w.expanded - (c.strip + w.edge) - c.strip - gap - w.edge);
        CHECK(d.holeWidth == c.hole);
        // con las dos columnas plegadas la franja no estorba y el hueco no depende del tamano
        auto in = hole(c.body, w);
        in.userCollapsedLeft = true;
        in.userCollapsedRight = true;
        CHECK(decideSideFold(in).holeWidth == c.body - 2 * w.rail - 2 * gap);
    }
}

TEST_CASE("ws219a logic: the fold rule counts the chosen size and folds the chain first", "[ws219a][logic]")
{
    struct Row
    {
        int size, needW;
        SideFold left, right;
        int hole;
    };
    // Normal 1366, editor de 800 x 500 hasta 1150 de ancho natural. Plegar la cadena oculta la franja (y su hueco):
    // hueco con la cadena plegada = 1342 - 52 - (columna derecha) - 2 x 8
    const Row rows[] = {
        {0, 900, SideFold::Expanded, SideFold::Expanded, 962},   // cabe (962)
        {1, 900, SideFold::Expanded, SideFold::Expanded, 906},   // cabe (906)
        {2, 900, SideFold::Collapsed, SideFold::Expanded, 1146}, // 842 < 900: se pliega la cadena, no los faders
        {0, 1000, SideFold::Collapsed, SideFold::Expanded, 1206},
        {1, 1000, SideFold::Collapsed, SideFold::Expanded, 1178},
        {2, 1000, SideFold::Collapsed, SideFold::Expanded, 1146},
        {0, 1180, SideFold::Collapsed, SideFold::Expanded, 1206},  // 1206 >= 1180
        {1, 1180, SideFold::Collapsed, SideFold::Collapsed, 1222}, // 1178 < 1180: tambien la derecha
        {2, 1180, SideFold::Collapsed, SideFold::Collapsed, 1222},
    };
    for (const auto& r : rows)
    {
        INFO("tamano " << r.size << " editor " << r.needW);
        auto in = hole(1342, panelSideWidths(44, 8, true, 24, panelFaderExtra(false, r.size)));
        in.editorInHole = true;
        in.need = {true, r.needW, 500};
        const auto d = decideSideFold(in);
        CHECK(d.left == r.left);
        CHECK(d.right == r.right);
        CHECK(d.holeWidth == r.hole);
        CHECK(d.leftReason == (r.left == SideFold::Collapsed ? SideFoldReason::Auto : SideFoldReason::None));
        CHECK(d.rightReason == (r.right == SideFold::Collapsed ? SideFoldReason::Auto : SideFoldReason::None));
    }
    // El tamano elegido no cambia con el plegado automatico: la regla es pura y no toca la preferencia; la misma
    // entrada con otro tamano da otra decision y volver al tamano anterior vuelve a la decision anterior (sin oscilar).
    auto in = hole(1342, panelSideWidths(44, 8, true, 24, panelFaderExtra(false, 2)));
    in.editorInHole = true;
    in.need = {true, 900, 500};
    const auto big = decideSideFold(in);
    in.widths = panelSideWidths(44, 8, true, 24, panelFaderExtra(false, 0));
    CHECK(decideSideFold(in).left == SideFold::Expanded);
    in.widths = panelSideWidths(44, 8, true, 24, panelFaderExtra(false, 2));
    const auto again = decideSideFold(in);
    CHECK(again.left == big.left);
    CHECK(again.holeWidth == big.holeWidth);
    // Una columna plegada a mano manda sobre la regla: con la cadena plegada el tamano grande sigue en la derecha
    in.userCollapsedLeft = true;
    const auto manual = decideSideFold(in);
    CHECK(manual.leftReason == SideFoldReason::User);
    CHECK(manual.rightWidth == 128);
    CHECK(manual.right == SideFold::Expanded);
}

TEST_CASE("ws219a logic: with more width the meter and the fader grow, the height does not and nothing overlaps",
          "[ws219a][logic]")
{
    struct Dens
    {
        bool touch;
        int ctl, gap, meter, faderMin, valueLine, labelH;
    };
    for (const auto& c : {Dens{false, 44, 8, 24, 104, 24, 20}, Dens{true, 56, 12, 28, 136, 28, 22}})
        for (const int h : {400, 560, 700})
        {
            int prevMeter = 0, prevFader = 0, prevZone = -1;
            for (int size = 0; size < kPanelFaderSizes; ++size)
            {
                const int extra = panelFaderExtra(c.touch, size);
                const int w = panelSideWidths(c.ctl, c.gap, true, c.meter, extra).strip;
                INFO((c.touch ? "Tactil" : "Normal") << " alto " << h << " tamano " << size);
                const auto s =
                    planPanelInputStrip(w, h, c.ctl, c.gap, c.meter, c.faderMin, c.valueLine, c.labelH, extra);
                const PanelRect whole{0, 0, w, h};
                CHECK(insideRect(s.meter, whole));
                CHECK(insideRect(s.fader, whole));
                CHECK(insideRect(s.value, whole));
                CHECK(disjointRect(s.meter, s.fader));
                CHECK(disjointRect(s.value, s.fader));
                CHECK(s.fader.w >= c.ctl);
                CHECK(s.meter.w > prevMeter);
                CHECK(s.fader.w > prevFader);
                CHECK(s.fader.h == s.meter.h);
                if (prevZone >= 0)
                    CHECK(s.zone.h == prevZone); // el alto no cambia
                prevZone = s.zone.h;
                prevMeter = s.meter.w;
                prevFader = s.fader.w;
                // la zona de nivel va centrada: el margen izquierdo y el derecho difieren como mucho en 1 px
                const int left = s.meter.x, right = w - s.fader.right();
                CHECK(std::abs(left - right) <= 1);

                const auto col = planPanelChannelColumn(w, h, c.ctl, c.gap, c.meter, c.faderMin, c.valueLine, true,
                                                        false, c.labelH, extra);
                CHECK(insideRect(col.fader, whole));
                CHECK(insideRect(col.meterOut, whole));
                CHECK(disjointRect(col.fader, col.meterOut));
                CHECK(disjointRect(col.fader, col.mute));
                CHECK(col.fader.w == s.fader.w);
                CHECK(col.meterOut.w == s.meter.w);
                CHECK(col.fader.y == s.fader.y);
                CHECK(col.fader.h == s.fader.h);

                // con el medidor de entrada (motor sin claves) tambien caben los tres
                const int wFull = panelSideWidths(c.ctl, c.gap, false, 0, extra).right;
                const auto full = planPanelChannelColumn(wFull, h, c.ctl, c.gap, c.meter, c.faderMin, c.valueLine,
                                                         false, true, 0, extra);
                const PanelRect wholeFull{0, 0, wFull, h};
                CHECK(insideRect(full.meterIn, wholeFull));
                CHECK(insideRect(full.fader, wholeFull));
                CHECK(insideRect(full.meterOut, wholeFull));
                CHECK(disjointRect(full.meterIn, full.fader));
                CHECK(disjointRect(full.fader, full.meterOut));
            }
        }
    // de serie: identico al plano de antes (sin `extra`)
    const auto a = planPanelInputStrip(68, 600, 44, 8, 24, 104, 24, 20);
    const auto b = planPanelInputStrip(68, 600, 44, 8, 24, 104, 24, 20, 0);
    CHECK(a.fader == b.fader);
    CHECK(a.meter == b.meter);
    CHECK(a.meter.x == 4);
    CHECK(a.fader.w == 44);
}

TEST_CASE("ws219a logic: the size is saved per density and an old file means the default size",
          "[ws219a][logic][prefs]")
{
    TempDir dir;
    {
        UiPrefs prefs(dir.path);
        CHECK_FALSE(prefs.load()); // sin archivo
        CHECK_FALSE(prefs.pluginFaderSizeNormal.has_value());
        CHECK_FALSE(prefs.pluginFaderSizeTouch.has_value());
        prefs.pluginFaderSizeNormal = 2;
        prefs.pluginFaderSizeTouch = 1;
        REQUIRE(prefs.save());
    }
    {
        UiPrefs prefs(dir.path);
        REQUIRE(prefs.load());
        REQUIRE(prefs.pluginFaderSizeNormal.has_value());
        REQUIRE(prefs.pluginFaderSizeTouch.has_value());
        CHECK(*prefs.pluginFaderSizeNormal == 2);
        CHECK(*prefs.pluginFaderSizeTouch == 1);
        // se guarda una sola densidad sin tocar la otra
        prefs.pluginFaderSizeTouch = 0;
        REQUIRE(prefs.save());
        UiPrefs again(dir.path);
        REQUIRE(again.load());
        CHECK(*again.pluginFaderSizeNormal == 2);
        CHECK(*again.pluginFaderSizeTouch == 0);
    }
    // un ui-prefs.json antiguo (sin la clave) o con valores raros: sin fijar (de serie)
    const auto write = [&](const std::string& text)
    {
        std::ofstream out(dir.path / UiPrefs::kFileName, std::ios::binary | std::ios::trunc);
        out << text;
    };
    write(R"({"version":1,"theme":"dark","pluginSideCollapsed":true})");
    {
        UiPrefs prefs(dir.path);
        REQUIRE(prefs.load());
        CHECK_FALSE(prefs.pluginFaderSizeNormal.has_value());
        CHECK_FALSE(prefs.pluginFaderSizeTouch.has_value());
        CHECK(prefs.pluginFaderSizeNormal.value_or(kPanelFaderSizeDefault) == 0);
        CHECK(*prefs.pluginSideCollapsed); // lo demas se conserva
    }
    write(R"({"version":1,"pluginFaderSize":{"normal":-1,"touch":3}})");
    {
        UiPrefs prefs(dir.path);
        REQUIRE(prefs.load());
        CHECK_FALSE(prefs.pluginFaderSizeNormal.has_value());
        CHECK_FALSE(prefs.pluginFaderSizeTouch.has_value());
    }
    write(R"({"version":1,"pluginFaderSize":{"normal":7,"touch":"grande"}})");
    {
        UiPrefs prefs(dir.path);
        REQUIRE(prefs.load());
        CHECK_FALSE(prefs.pluginFaderSizeNormal.has_value());
        CHECK_FALSE(prefs.pluginFaderSizeTouch.has_value());
    }
    write(R"({"version":1,"pluginFaderSize":{"touch":2}})");
    {
        UiPrefs prefs(dir.path);
        REQUIRE(prefs.load());
        CHECK_FALSE(prefs.pluginFaderSizeNormal.has_value());
        REQUIRE(prefs.pluginFaderSizeTouch.has_value());
        CHECK(*prefs.pluginFaderSizeTouch == 2);
    }
    write("{ esto no es json");
    {
        UiPrefs prefs(dir.path);
        CHECK_FALSE(prefs.load());
        CHECK_FALSE(prefs.pluginFaderSizeNormal.has_value());
    }
}
