#include "backlinedsp/ui/rack/LayerAvoidLogic.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace backlinedsp::ui
{
bool rectsOverlap(const IRect& a, const IRect& b) noexcept
{
    if (a.empty() || b.empty())
        return false;
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

IRect keepOutOf(const IRect& box, const IRect& forbidden, int margin, int minY) noexcept
{
    if (!rectsOverlap(box, forbidden))
        return box;
    IRect out = box;
    out.y = std::max(forbidden.y - margin - box.h, minY);
    return out;
}

FloatCoverPlan planFloatCover(const std::optional<IRect>& layer, const std::vector<FloatWindow>& visible,
                              const std::vector<FloatWindow>& hidden)
{
    FloatCoverPlan plan;
    if (!layer.has_value())
    {
        for (const auto& h : hidden)
            plan.show.push_back(h.id);
        return plan;
    }
    for (const auto& v : visible)
        if (rectsOverlap(*layer, v.bounds))
            plan.hide.push_back(v.id);
    for (const auto& h : hidden)
        if (!rectsOverlap(*layer, h.bounds))
            plan.show.push_back(h.id);
    return plan;
}

namespace
{
long long overlapArea(const IRect& a, const IRect& b) noexcept
{
    if (!rectsOverlap(a, b))
        return 0;
    const int w = std::min(a.right(), b.right()) - std::max(a.x, b.x);
    const int h = std::min(a.bottom(), b.bottom()) - std::max(a.y, b.y);
    return static_cast<long long>(w) * h;
}

long long totalOverlap(const IRect& box, const std::vector<IRect>& zones) noexcept
{
    long long sum = 0;
    for (const auto& z : zones)
        sum += overlapArea(box, z);
    return sum;
}
} // namespace

std::vector<std::uint32_t> overlapState(const std::vector<FloatWindow>& boxes, const std::vector<IRect>& zones)
{
    std::vector<std::uint32_t> out;
    for (const auto& b : boxes)
        if (std::any_of(zones.begin(), zones.end(), [&](const IRect& z) { return rectsOverlap(b.bounds, z); }))
            out.push_back(b.id);
    return out;
}

FloatAvoidPlan planFloatAvoid(const IRect& window, const std::vector<IRect>& protectedZones, const IRect& area,
                              int margin)
{
    FloatAvoidPlan plan;
    plan.bounds = window;
    const bool unknownSize = window.w <= 0 || window.h <= 0;
    // Caja con la que se comprueba el solape: sin tamaño conocido, hasta el borde de la pantalla
    const auto probeOf = [&](int x, int y)
    {
        if (!unknownSize)
            return IRect{x, y, window.w, window.h};
        const int right = area.empty() ? x + 100000 : area.right();
        const int bottom = area.empty() ? y + 100000 : area.bottom();
        return IRect{x, y, std::max(1, right - x), std::max(1, bottom - y)};
    };
    if (protectedZones.empty() || totalOverlap(probeOf(window.x, window.y), protectedZones) == 0)
        return plan;

    const auto clampTo = [&](int& x, int& y)
    {
        if (area.empty())
            return;
        if (!unknownSize)
        {
            x = std::min(x, area.right() - window.w);
            y = std::min(y, area.bottom() - window.h);
        }
        x = std::max(x, area.x);
        y = std::max(y, area.y);
    };
    std::vector<std::pair<int, int>> candidates;
    int maxBottom = protectedZones.front().bottom();
    int maxRight = protectedZones.front().right();
    int minTop = protectedZones.front().y;
    int minLeft = protectedZones.front().x;
    for (const auto& z : protectedZones)
    {
        maxBottom = std::max(maxBottom, z.bottom());
        maxRight = std::max(maxRight, z.right());
        minTop = std::min(minTop, z.y);
        minLeft = std::min(minLeft, z.x);
        candidates.emplace_back(window.x, z.bottom() + margin);
        candidates.emplace_back(z.right() + margin, window.y);
        if (!unknownSize)
        {
            candidates.emplace_back(window.x, z.y - margin - window.h);
            candidates.emplace_back(z.x - margin - window.w, window.y);
        }
    }
    candidates.emplace_back(window.x, maxBottom + margin);
    candidates.emplace_back(maxRight + margin, window.y);
    if (!unknownSize)
    {
        candidates.emplace_back(window.x, minTop - margin - window.h);
        candidates.emplace_back(minLeft - margin - window.w, window.y);
    }

    bool found = false;
    long long bestMove = 0;
    long long bestOverlap = 0;
    IRect best = window;
    for (auto [x, y] : candidates)
    {
        clampTo(x, y);
        const IRect box = probeOf(x, y);
        const long long overlap = totalOverlap(box, protectedZones);
        const long long move =
            std::llabs(static_cast<long long>(x) - window.x) + std::llabs(static_cast<long long>(y) - window.y);
        const bool better = !found || overlap < bestOverlap || (overlap == bestOverlap && move < bestMove);
        if (better)
        {
            found = true;
            bestMove = move;
            bestOverlap = overlap;
            best = {x, y, window.w, window.h};
        }
    }
    plan.bounds = best;
    plan.resolved = found && bestOverlap == 0;
    plan.moved = best.x != window.x || best.y != window.y;
    return plan;
}
} // namespace backlinedsp::ui
