// WS-225 (b): vista general de medidores. Lógica pura, sin JUCE: las fichas (entradas primero, buses y grupos tras un
// salto), la retención de picos por canal y su borrado, los textos (cabecera y nombres accesibles), a qué banco salta
// una ficha (decisión A) y la geometría de la rejilla en Normal y Táctil a 1366 y 1920 (fichas por fila, tamaño mínimo
// de objetivo, desplazamiento vertical, sin solapes). Nombres de TEST_CASE sólo ASCII; etiqueta [ws225b].

#include "backlinedsp/ui/rack/OverviewLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
LayoutMetrics normal()
{
    return layoutFor(Density::Normal, TextScale::Normal);
}
LayoutMetrics touch()
{
    return layoutFor(Density::Touch, TextScale::Normal);
}

std::uint32_t nextId = 1;

ChannelView input(const std::string& name)
{
    ChannelView c;
    c.id = ChannelId{nextId++};
    c.name = name;
    return c;
}

ChannelView bus(const std::string& name, BusRole role)
{
    ChannelView c;
    c.id = ChannelId{nextId++};
    c.name = name;
    c.bus = true;
    c.busRole = role;
    return c;
}

/// `n` entradas, un bus de efecto y un grupo con dos canales.
std::vector<ChannelView> crowd(int n)
{
    nextId = 1;
    std::vector<ChannelView> list;
    for (int i = 0; i < n; ++i)
        list.push_back(input("Canal " + std::to_string(i + 1)));
    auto group = bus("Bater\xC3\xAD"
                     "a",
                     BusRole::Group);
    list[0].outBus = group.id;
    list[1].outBus = group.id;
    list.push_back(bus("Reverb", BusRole::Fx));
    list.push_back(group);
    return list;
}

ChannelMeters levels(float inPeak, float outPeak)
{
    ChannelMeters m;
    m.in.peakDb = inPeak;
    m.out.peakDb = outPeak;
    return m;
}

bool overlap(const GridRect& a, const GridRect& b)
{
    return a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}
} // namespace

TEST_CASE("ws225b tiles: inputs first in order, buses and groups after a break", "[ws225b][logic]")
{
    auto list = crowd(5);
    // Un bus intercalado en la lista: la ficha sigue su orden de lista pero va tras las entradas.
    std::swap(list[2], list[5]);
    const auto tiles = computeOverviewTiles(list);
    REQUIRE(tiles.size() == list.size());
    std::vector<int> numbers;
    for (const auto& t : tiles)
        numbers.push_back(t.number);
    // Entradas: posiciones 1, 2, 4, 5, 6 (la 3 y la 7 son buses); luego buses: 3 y 7.
    CHECK(numbers == std::vector<int>{1, 2, 4, 5, 6, 3, 7});
    int breaks = 0;
    for (std::size_t i = 0; i < tiles.size(); ++i)
        if (tiles[i].breakBefore)
        {
            ++breaks;
            CHECK(i == 5); // la primera ficha de buses y grupos
        }
    CHECK(breaks == 1);
    CHECK(tiles[4].kind == TileKind::Input);
    CHECK(tiles[5].kind == TileKind::Bus);
    CHECK(tiles[6].kind == TileKind::Group);
    // Sin buses no hay salto; sin entradas tampoco.
    nextId = 1;
    std::vector<ChannelView> only = {input("A"), input("B")};
    for (const auto& t : computeOverviewTiles(only))
        CHECK_FALSE(t.breakBefore);
    std::vector<ChannelView> buses = {bus("FX", BusRole::Fx)};
    CHECK_FALSE(computeOverviewTiles(buses).front().breakBefore);
    CHECK(computeOverviewTiles({}).empty());
}

TEST_CASE("ws225b peaks: a saturation stays held until cleared and counts only existing channels", "[ws225b][logic]")
{
    const auto list = crowd(8);
    PeakHolds holds;
    CHECK(holds.empty());
    CHECK_FALSE(holds.update(ChannelId{3}, levels(-20.0f, -10.0f))); // sin saturar
    CHECK(holds.update(ChannelId{7}, levels(-20.0f, 0.0f)));         // la salida toca 0 dBFS
    CHECK_FALSE(holds.update(ChannelId{7}, levels(-20.0f, 0.0f)));   // ya estaba
    CHECK(holds.update(ChannelId{2}, levels(1.5f, -30.0f)));         // la entrada también cuenta
    CHECK(holds.held(ChannelId{7}));
    CHECK(holds.held(ChannelId{2}));
    CHECK_FALSE(holds.held(ChannelId{3}));
    CHECK(holds.count(list) == 2);
    // Una vez retenido, un nivel bajo no lo apaga.
    CHECK_FALSE(holds.update(ChannelId{7}, levels(-60.0f, -60.0f)));
    CHECK(holds.held(ChannelId{7}));
    // Un canal que ya no existe no cuenta y se olvida.
    CHECK(holds.update(ChannelId{99}, levels(3.0f, 3.0f)));
    CHECK(holds.count(list) == 2);
    holds.prune(list);
    CHECK_FALSE(holds.held(ChannelId{99}));
    CHECK(holds.clear());
    CHECK(holds.empty());
    CHECK(holds.count(list) == 0);
    CHECK_FALSE(holds.clear());
    CHECK(tileSaturated(levels(0.0f, -60.0f)));
    CHECK_FALSE(tileSaturated(levels(-0.1f, -0.1f)));
}

TEST_CASE("ws225b text: heading, accessible names and the button name", "[ws225b][logic]")
{
    CHECK(overviewHeading(22, 0) == "22 canales \xC2\xB7 ninguno satur\xC3\xB3");
    CHECK(overviewHeading(22, 1) == "22 canales \xC2\xB7 1 satur\xC3\xB3");
    CHECK(overviewHeading(22, 3) == "22 canales \xC2\xB7 3 saturaron");
    CHECK(overviewHeading(1, 0) == "1 canal \xC2\xB7 ninguno satur\xC3\xB3");

    OverviewTile t;
    t.number = 7;
    t.name = "Guitarra L";
    CHECK(tileAccessibleName(t, true, false, false) == "Canal 7, Guitarra L, satur\xC3\xB3");
    CHECK(tileAccessibleName(t, false, false, false) == "Canal 7, Guitarra L");
    CHECK(tileAccessibleName(t, false, true, false) == "Canal 7, Guitarra L, en mute");
    CHECK(tileAccessibleName(t, true, false, true) == "Canal 7, Guitarra L, satur\xC3\xB3, en solo");
    t.kind = TileKind::Bus;
    CHECK(tileAccessibleName(t, false, false, false) == "Bus 7, Guitarra L");
    t.kind = TileKind::Group;
    CHECK(tileAccessibleName(t, false, false, false) == "Grupo 7, Guitarra L");

    CHECK(tileMark(false, false).empty());
    CHECK(tileMark(true, false) == "M");
    CHECK(tileMark(true, true) == "S"); // el solo manda sobre el mute
    CHECK(overviewButtonName(0, false) == "Todos los canales, vista general");
    CHECK(overviewButtonName(2, true) == "Todos los canales, vista general, 2 saturaron, seleccionado");
}

TEST_CASE("ws225b jump: a tile goes to the numbered bank, a group to its own bank, a bus to Buses", "[ws225b][logic]")
{
    const auto list = crowd(8); // ids 1..8 entradas, 9 = Bateria (grupo con los canales 1 y 2), 10 = Reverb (bus)
    const auto banks = computeBanks(list);
    CHECK(bankIdForJump(banks, ChannelId{1}) == "num:1"); // un miembro de grupo va a su banco numerado
    CHECK(bankIdForJump(banks, ChannelId{7}) == "num:2");
    CHECK(bankIdForJump(banks, ChannelId{9}) == "grp:9:1");  // el grupo, a su banco
    CHECK(bankIdForJump(banks, ChannelId{10}) == "buses:1"); // el bus de efecto
    CHECK(bankIdForJump(banks, ChannelId{99}).empty());
    // Un grupo sin canales no tiene banco propio: va a «Buses».
    nextId = 1;
    std::vector<ChannelView> few = {input("A"), bus("Sala", BusRole::Group)};
    CHECK(bankIdForJump(computeBanks(few), ChannelId{2}) == "buses:1");
}

namespace
{
struct Area
{
    const char* name;
    LayoutMetrics m;
    int width;  ///< ancho del área de fichas, tal como lo deja RackView (ventana - barra - salida - márgenes)
    int height; ///< alto del área (cabecera incluida)
};

std::vector<Area> areas()
{
    return {{"Normal 1366", normal(), 1090, 632},
            {"Normal 1920", normal(), 1644, 944},
            {"Tactil 1366", touch(), 1026, 732},
            {"Tactil 1920", touch(), 1580, 912}};
}
} // namespace

TEST_CASE("ws225b geometry: tiles grow to fill the space within the limits, all equal, none cut", "[ws225b][geometry]")
{
    for (const auto& a : areas())
        for (const int inputs : {2, 4, 20, 38, 58, 150})
        {
            const int channels = inputs + 2;
            INFO(a.name << " canales " << channels);
            const auto tiles = computeOverviewTiles(crowd(inputs));
            const auto l = layoutOverview(a.m, a.width, a.height, tiles);
            REQUIRE(l.tiles.size() == tiles.size());
            // Nunca por debajo del mínimo de hoy ni por encima del máximo.
            CHECK(l.tileW >= tileWidth(a.m));
            CHECK(l.tileH >= tileHeight(a.m));
            CHECK(l.tileW <= kTileMaxWidth);
            CHECK(l.tileW >= a.m.ctl); // objetivo táctil: 44 / 56 px
            if (!tiles.empty() && !l.scrolls)
            {
                // Con sitio, la proporción es 2,5 a 3 veces (o el mínimo) y todo cabe en el alto sin desplazar.
                CHECK(static_cast<float>(l.tileH) <= static_cast<float>(l.tileW) * kTileAspectMax + 1.0f);
                CHECK(static_cast<float>(l.tileH) >=
                      std::min(static_cast<float>(l.tileW) * kTileAspectMin - 1.0f, static_cast<float>(l.tileH)));
                CHECK(l.contentHeight <= l.listHeight);
            }
            if (l.scrolls)
            {
                CHECK(l.tileW == tileWidth(a.m)); // sin sitio: el mínimo, con desplazamiento
                CHECK(l.tileH == tileHeight(a.m));
                CHECK(l.listWidth == a.width - kOverviewScrollBar);
                CHECK(l.contentHeight > l.listHeight);
            }
            for (std::size_t i = 0; i < l.tiles.size(); ++i)
            {
                CHECK(l.tiles[i].w == l.tileW); // todas iguales
                CHECK(l.tiles[i].h == l.tileH);
                CHECK(l.tiles[i].x >= 0);
                CHECK(l.tiles[i].right() <= l.listWidth); // nada cortado por el ancho
                CHECK(l.tiles[i].bottom() <= l.contentHeight);
                for (std::size_t j = i + 1; j < l.tiles.size(); ++j)
                    CHECK_FALSE(overlap(l.tiles[i], l.tiles[j]));
            }
            // Las entradas arriba y los buses y grupos debajo, tras su salto.
            if (inputs > 0)
            {
                const auto& lastInput = l.tiles[static_cast<std::size_t>(inputs) - 1];
                const auto& firstBus = l.tiles[static_cast<std::size_t>(inputs)];
                CHECK(firstBus.x == 0);
                CHECK(firstBus.y >= lastInput.bottom() + kTileGap + a.m.gap);
            }
        }
}

TEST_CASE("ws225b geometry: table of sizes for 2, 6, 22, 40, 60 and 152 channels", "[ws225b][geometry]")
{
    struct Size
    {
        int w;
        int h;
        bool scrolls;
    };
    struct Row
    {
        int channels;
        Size size[4]; ///< Normal 1366, Normal 1920, Tactil 1366, Tactil 1920
    };
    // Valores reales (areas() de arriba). Con el tamaño mínimo y sin caber, el mínimo con desplazamiento vertical.
    const Row rows[] = {
        {2, {{120, 360, false}, {120, 360, false}, {120, 360, false}, {120, 360, false}}},
        {6, {{105, 284, false}, {120, 360, false}, {120, 324, false}, {120, 360, false}}},
        {22, {{74, 188, false}, {113, 292, false}, {81, 214, false}, {109, 274, false}}},
        {40, {{56, 140, false}, {87, 218, false}, {64, 160, false}, {79, 237, false}}},
        {60, {{50, 140, false}, {78, 218, false}, {58, 140, true}, {75, 205, false}}},
        {152, {{46, 118, true}, {50, 144, false}, {58, 140, true}, {58, 140, true}}},
    };
    for (const auto& row : rows)
    {
        const auto tiles = row.channels == 2 ? computeOverviewTiles(std::vector<ChannelView>{input("A"), input("B")})
                                             : computeOverviewTiles(crowd(row.channels - 2));
        REQUIRE(static_cast<int>(tiles.size()) == row.channels);
        const auto all = areas();
        for (std::size_t k = 0; k < all.size(); ++k)
        {
            INFO(row.channels << " canales, " << all[k].name);
            const auto l = layoutOverview(all[k].m, all[k].width, all[k].height, tiles);
            CHECK(l.tileW == row.size[k].w);
            CHECK(l.tileH == row.size[k].h);
            CHECK(l.scrolls == row.size[k].scrolls);
        }
    }
    // 22 canales a 1366: las cifras que se reportan (la maqueta v6 estimaba 95 x 270).
    const auto tiles22 = computeOverviewTiles(crowd(20));
    const auto n = layoutOverview(normal(), 1090, 632, tiles22);
    CHECK(n.perRow == 14);
    CHECK(n.rows == 3);
    const auto t = layoutOverview(touch(), 1026, 732, tiles22);
    CHECK(t.perRow == 12);
}

TEST_CASE("ws225b text: sizes start at today's and reach 13 px at 80 px of tile width", "[ws225b][geometry]")
{
    for (const auto& m : {normal(), touch()})
    {
        const auto min = tileTextSizes(m, tileWidth(m));
        CHECK(min.name == (m.ctl >= 56 ? 11.0f : 10.0f)); // los de hoy
        CHECK(min.number == (m.ctl >= 56 ? 13.0f : 11.0f));
        CHECK(min.mark == (m.ctl >= 56 ? 12.0f : 11.0f));
        const auto at80 = tileTextSizes(m, kTileFullTextWidth);
        CHECK(at80.name >= 13.0f);
        CHECK(at80.number >= 13.0f);
        CHECK(tileTextSizes(m, kTileFullTextWidth - 1).name < 13.0f);
        // Nunca por debajo del actual y creciente.
        float previous = 0.0f;
        for (int w = tileWidth(m); w <= kTileMaxWidth; ++w)
        {
            const auto t = tileTextSizes(m, w);
            CHECK(t.name >= min.name);
            CHECK(t.number >= min.number);
            CHECK(t.name >= previous);
            CHECK(t.name <= 18.0f);
            previous = t.name;
        }
    }
}

TEST_CASE("ws225b geometry: the buses start on a new row after a gap", "[ws225b][geometry]")
{
    const auto m = normal();
    const auto tiles = computeOverviewTiles(crowd(10)); // 10 entradas y 2 buses
    const auto layout = layoutOverview(m, 1090, 632, tiles);
    REQUIRE(layout.tiles.size() == 12);
    CHECK(layout.tiles[10].x == 0); // primer bus: al principio de una fila nueva
    CHECK(layout.tiles[10].y >= layout.tiles[9].y + layout.tileH + kTileGap + m.gap);
    CHECK(layout.tiles[11].y == layout.tiles[10].y);
    CHECK(layout.tiles[11].x == layout.tileW + kTileGap);
}
