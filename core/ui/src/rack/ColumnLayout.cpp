#include "backlinedsp/ui/rack/ColumnLayout.h"

#include <algorithm>

namespace backlinedsp::ui
{
int zoneContentHeight(const LayoutMetrics& m, int cardsUsed, bool sends, bool add) noexcept
{
    int h = std::max(cardsUsed, 0);
    if (sends)
        h += (h > 0 ? m.cardGap : 0) + m.cardCompact;
    if (add)
        h += (h > 0 ? m.cardGap : 0) + m.cardCompact;
    return h;
}

int stripFooterHeight(const LayoutMetrics& m, int rows) noexcept
{
    return rows <= 0 ? 0 : rows * (m.cardCompact + m.cardGap);
}

ColumnSplit splitColumnHeight(int zoneBudget, int content, int fader) noexcept
{
    ColumnSplit out;
    out.content = std::min(std::max(content, 0), std::max(zoneBudget, 0));
    out.spare = std::max(0, zoneBudget - out.content);
    out.fader = fader + out.spare;
    return out;
}

RowSplit splitRowHeights(int zoneBudget, int faderBase, std::span<const int> contents) noexcept
{
    int most = 0;
    for (const int c : contents)
        most = std::max(most, c);
    const auto split = splitColumnHeight(zoneBudget, most, faderBase);
    return {split.content, split.fader};
}
} // namespace backlinedsp::ui
