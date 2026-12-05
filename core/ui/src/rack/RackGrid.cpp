#include "backlinedsp/ui/rack/RackGrid.h"

#include "backlinedsp/ui/rack/ColumnLayout.h"
#include "backlinedsp/ui/rack/StripLayout.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
constexpr int kMaxMeters = 8;
constexpr int kNoLimit = 1 << 20;

/// Tiras por fila para `rows` filas: lo más parejo posible, las primeras filas con una más.
std::vector<int> countsFor(int strips, int rows)
{
    std::vector<int> counts(static_cast<std::size_t>(rows), strips / rows);
    for (int i = 0; i < strips % rows; ++i)
        ++counts[static_cast<std::size_t>(i)];
    return counts;
}

/// Espacio que queda para las tiras de la fila `i` (la última lleva además la salida).
int stripSpace(const LayoutMetrics& m, int width, int count, bool last, int outW)
{
    const int gaps = last ? count : count - 1; // la salida es un elemento más de la fila
    return width - 2 * m.margin - gaps * m.gap - (last ? outW : 0);
}
} // namespace

int minRowHeight(const LayoutMetrics& m) noexcept
{
    return stripChrome(m) + m.faderMin + m.cardCompact + stripFooterHeight(m, 1); // WS-205: + el pie con la ruta
}

int touchStripMinWidth(const LayoutMetrics& m) noexcept
{
    return 3 * m.ctl + 2 * kNarrowButtonGap + 2 * m.stripPad;
}

int buttonGapFor(const LayoutMetrics& m, int inner) noexcept
{
    const int free = (inner - 3 * m.ctl) / 2;
    return std::clamp(free, std::min(kNarrowButtonGap, m.gap), m.gap);
}

RackGrid layoutRackGrid(const LayoutMetrics& m, int width, int height, int strips, int outputs, bool touch)
{
    RackGrid grid;
    strips = std::max(strips, 0);
    grid.outputWidth = outWidth(m, std::min(std::max(outputs, 1), kMaxMeters));
    const int outW = grid.outputWidth;

    // Filas: la menor cantidad con la que la tira más estrecha llega al mínimo (`stripMinWidth`; en Táctil, el de tres
    // botones M/S/B de objetivo completo).
    const int minW = touch ? std::min(m.stripMinWidth, touchStripMinWidth(m)) : m.stripMinWidth;
    const int maxRows = std::max(strips, 1);
    std::vector<int> counts;
    int rows = 1;
    for (;; ++rows)
    {
        counts = countsFor(strips, rows);
        int narrowest = kNoLimit;
        for (std::size_t i = 0; i < counts.size(); ++i)
        {
            if (counts[i] > 0)
                narrowest =
                    std::min(narrowest, stripSpace(m, width, counts[i], i + 1 == counts.size(), outW) / counts[i]);
        }
        grid.stripWidth = narrowest == kNoLimit ? 0 : narrowest;
        if (strips == 0 || grid.stripWidth >= minW || rows >= maxRows)
            break;
    }
    grid.rows = rows;
    grid.belowMinWidth = strips > 0 && grid.stripWidth < minW;

    // Alturas.
    const int avail = std::max(0, height - 2 * m.gap);
    const int perRow = (avail - (grid.rows - 1) * m.gap) / grid.rows;
    const int minRow = minRowHeight(m);
    grid.scrollVertical = grid.rows > 1 && perRow < minRow;
    grid.rowHeight = grid.scrollVertical ? minRow : std::max(perRow, 0);
    grid.contentHeight =
        grid.scrollVertical ? 2 * m.gap + grid.rows * minRow + (grid.rows - 1) * m.gap : std::max(height, 0);
    grid.clientHeight = grid.rowHeight + windowChrome(m);

    // WS-146: en Táctil, partir en filas que dejan un fader enano (o una fila fuera de la pantalla) es peor que
    // desplazar una sola fila. `rowFader` es el fader sin el suelo `faderMin`: lo que de verdad cabe en la fila.
    const int rowFader = (grid.rowHeight + 2) / 4;
    if (touch && strips > 0 && grid.rows > 1 && (grid.scrollVertical || rowFader < kTouchMinFaderTravel))
    {
        grid.rows = 1;
        grid.scrollHorizontal = true;
        grid.belowMinWidth = false;
        grid.stripWidth = m.stripMinWidth;
        grid.scrollVertical = false;
        grid.rowHeight = std::max(avail, 0);
        grid.contentHeight = std::max(height, 0);
        grid.clientHeight = grid.rowHeight + windowChrome(m);
        int x = m.margin;
        for (int j = 0; j < strips; ++j)
        {
            grid.strips.push_back({x, m.gap, grid.stripWidth, grid.rowHeight});
            x += grid.stripWidth + m.gap;
        }
        grid.contentWidth = x - m.gap + m.margin;
        grid.output = {width - m.margin - outW, m.gap, outW, grid.rowHeight};
        return grid;
    }

    // Posiciones.
    for (int r = 0; r < grid.rows; ++r)
    {
        const int c = counts[static_cast<std::size_t>(r)];
        const bool last = r + 1 == grid.rows;
        const int y = m.gap + r * (grid.rowHeight + m.gap);
        const int total = std::max(stripSpace(m, width, c, last, outW), c);
        int x = m.margin;
        for (int j = 0; j < c; ++j)
        {
            const int w = total / c + (j < total % c ? 1 : 0);
            grid.strips.push_back({x, y, w, grid.rowHeight});
            x += w + m.gap;
        }
        if (last)
            grid.output = {std::max(x, width - m.margin - outW), y, outW, grid.rowHeight};
    }
    return grid;
}
} // namespace backlinedsp::ui
