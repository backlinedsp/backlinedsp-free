#include "backlinedsp/ui/rack/OverviewLogic.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
std::vector<OverviewTile> computeOverviewTiles(const std::vector<ChannelView>& channels)
{
    std::vector<OverviewTile> tiles;
    for (int pass = 0; pass < 2; ++pass)
        for (std::size_t i = 0; i < channels.size(); ++i)
        {
            const auto& c = channels[i];
            if ((pass == 0) == c.bus)
                continue; // primero las entradas, después los buses
            OverviewTile t;
            t.id = c.id;
            t.number = static_cast<int>(i) + 1;
            t.name = c.name;
            t.kind = !c.bus ? TileKind::Input : (c.busRole == BusRole::Group ? TileKind::Group : TileKind::Bus);
            t.breakBefore = pass == 1 &&
                            std::none_of(tiles.begin(), tiles.end(), [](const auto& x) { return x.breakBefore; }) &&
                            !tiles.empty();
            tiles.push_back(std::move(t));
        }
    return tiles;
}

bool tileSaturated(const ChannelMeters& meters) noexcept
{
    return meters.in.peakDb >= kRedFromDb || meters.out.peakDb >= kRedFromDb;
}

bool PeakHolds::update(ChannelId id, const ChannelMeters& meters)
{
    if (!tileSaturated(meters))
        return false;
    return held_.insert(id.value).second;
}

bool PeakHolds::held(ChannelId id) const
{
    return held_.count(id.value) != 0;
}

int PeakHolds::count(const std::vector<ChannelView>& channels) const
{
    int n = 0;
    for (const auto& c : channels)
        if (held(c.id))
            ++n;
    return n;
}

bool PeakHolds::clear()
{
    const bool had = !held_.empty();
    held_.clear();
    return had;
}

void PeakHolds::prune(const std::vector<ChannelView>& channels)
{
    for (auto it = held_.begin(); it != held_.end();)
    {
        const bool alive =
            std::any_of(channels.begin(), channels.end(), [&](const auto& c) { return c.id.value == *it; });
        it = alive ? std::next(it) : held_.erase(it);
    }
}

std::string overviewHeading(int channels, int saturated)
{
    std::string text = std::to_string(channels) + (channels == 1 ? " canal" : " canales");
    text += " \xC2\xB7 ";
    if (saturated <= 0)
        text += "ninguno satur\xC3\xB3";
    else if (saturated == 1)
        text += "1 satur\xC3\xB3";
    else
        text += std::to_string(saturated) + " saturaron";
    return text;
}

std::string tileAccessibleName(const OverviewTile& tile, bool saturated, bool mute, bool solo)
{
    const char* kind = tile.kind == TileKind::Input ? "Canal " : (tile.kind == TileKind::Group ? "Grupo " : "Bus ");
    std::string name = kind + std::to_string(tile.number) + ", " + tile.name;
    if (saturated)
        name += ", satur\xC3\xB3";
    if (solo)
        name += ", en solo";
    if (mute)
        name += ", en mute";
    return name;
}

std::string overviewButtonName(int saturated, bool selected)
{
    std::string name = "Todos los canales, vista general";
    if (saturated == 1)
        name += ", 1 satur\xC3\xB3";
    else if (saturated > 1)
        name += ", " + std::to_string(saturated) + " saturaron";
    if (selected)
        name += ", seleccionado";
    return name;
}

std::string tileMark(bool mute, bool solo)
{
    return solo ? "S" : (mute ? "M" : "");
}

std::string bankIdForJump(const std::vector<Bank>& banks, ChannelId channel)
{
    for (const auto& b : banks) // el banco propio de un grupo con canales
        if (b.kind == BankKind::Group && b.group == channel)
            return b.id;
    return bankIdOfChannel(banks, channel);
}

int tileWidth(const LayoutMetrics& m) noexcept
{
    return m.ctl >= 56 ? 58 : 46;
}

int tileHeight(const LayoutMetrics& m) noexcept
{
    return m.ctl >= 56 ? 140 : 118;
}

TileText tileTextSizes(const LayoutMetrics& m, int tileW) noexcept
{
    const bool big = m.ctl >= 56;
    const float minW = static_cast<float>(tileWidth(m));
    const float t =
        std::clamp((static_cast<float>(tileW) - minW) / (static_cast<float>(kTileFullTextWidth) - minW), 0.0f, 1.0f);
    const auto grow = [&](float base)
    {
        const float upTo13 = base + (std::max(base, 13.0f) - base) * t;
        const float beyond = tileW > kTileFullTextWidth ? static_cast<float>(tileW - kTileFullTextWidth) / 10.0f : 0.0f;
        return std::min(18.0f, upTo13 + beyond);
    };
    TileText text;
    text.name = grow(big ? 11.0f : 10.0f);
    text.number = grow(big ? 13.0f : 11.0f);
    text.mark = grow(big ? 12.0f : 11.0f);
    return text;
}

namespace
{
struct Choice
{
    int w = 0;
    int h = 0;
    int columns = 1;
    bool fits = false;
};

int rowsFor(int count, int columns)
{
    return count <= 0 ? 0 : (count + columns - 1) / columns;
}

/// La mayor ficha que cabe sin desplazar en `listW` x `listH` con `inputs` entradas y `buses` buses (tras un salto).
Choice chooseTile(const LayoutMetrics& m, int listW, int listH, int inputs, int buses)
{
    const int minW = tileWidth(m);
    const int minH = tileHeight(m);
    const int breakGap = inputs > 0 && buses > 0 ? m.gap : 0;
    Choice best;
    best.w = minW;
    best.h = minH;
    best.columns = std::max(1, (listW + kTileGap) / (minW + kTileGap));
    for (int w = kTileMaxWidth; w >= minW; --w)
    {
        const int columns = std::max(1, (listW + kTileGap) / (w + kTileGap));
        // Las fichas se estiran para llenar la fila (sin pasar del máximo).
        const int fillW = std::min(kTileMaxWidth, (listW + kTileGap) / columns - kTileGap);
        if (fillW < minW)
            continue;
        const int rows = rowsFor(inputs, columns) + rowsFor(buses, columns);
        const int hCap = static_cast<int>(static_cast<float>(fillW) * kTileAspectMax);
        if (rows == 0)
            return {fillW, std::max(minH, hCap), columns, true};
        const int hAvail = (listH - breakGap - (rows - 1) * kTileGap) / rows;
        const int h = std::min(hAvail, hCap);
        const int hNeeded = std::max(minH, static_cast<int>(std::ceil(static_cast<float>(fillW) * kTileAspectMin)));
        if (h >= hNeeded)
            return {fillW, h, columns, true};
    }
    return best;
}
} // namespace

OverviewLayout layoutOverview(const LayoutMetrics& m, int width, int height, const std::vector<OverviewTile>& tiles)
{
    OverviewLayout layout;
    layout.headerH = m.ctl + m.gap;
    layout.listHeight = std::max(0, height - layout.headerH);
    const int buses = static_cast<int>(
        std::count_if(tiles.begin(), tiles.end(), [](const auto& t) { return t.kind != TileKind::Input; }));
    const int inputs = static_cast<int>(tiles.size()) - buses;
    layout.listWidth = std::max(0, width);
    auto choice = chooseTile(m, layout.listWidth, layout.listHeight, inputs, buses);
    if (!choice.fits)
    {
        // Ni con el tamaño mínimo caben: el mínimo, con desplazamiento vertical (y su barra).
        layout.scrolls = true;
        layout.listWidth = std::max(0, width - kOverviewScrollBar);
        choice.w = tileWidth(m);
        choice.h = tileHeight(m);
        choice.columns = std::max(1, (layout.listWidth + kTileGap) / (choice.w + kTileGap));
    }
    layout.tileW = choice.w;
    layout.tileH = choice.h;
    layout.perRow = choice.columns;
    int x = 0;
    int y = 0;
    int column = 0;
    int rows = 0;
    for (const auto& t : tiles)
    {
        if (t.breakBefore)
        {
            if (column > 0)
                y += layout.tileH + kTileGap;
            y += m.gap; // salto entre las entradas y los buses
            x = 0;
            column = 0;
        }
        else if (column == layout.perRow)
        {
            x = 0;
            column = 0;
            y += layout.tileH + kTileGap;
        }
        if (column == 0)
            ++rows;
        layout.tiles.push_back({x, y, layout.tileW, layout.tileH});
        x += layout.tileW + kTileGap;
        ++column;
    }
    layout.rows = rows;
    layout.contentHeight = tiles.empty() ? 0 : y + layout.tileH;
    return layout;
}
} // namespace backlinedsp::ui
