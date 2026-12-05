#include "backlinedsp/ui/rack/WindowLogic.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
constexpr int kMinVisibleWidth = 120;
constexpr int kMinVisibleHeight = 48;
} // namespace

WindowSize minimumWindowSize(Density density) noexcept
{
    return density == Density::Touch ? WindowSize{1180, 720} : WindowSize{1024, 640};
}

WindowSize minimumWindowSize(Density density, int requiredWidth) noexcept
{
    auto m = minimumWindowSize(density);
    m.width = std::max(m.width, requiredWidth);
    return m;
}

WindowSize effectiveMinimum(Density density, WindowRect usableArea, int requiredWidth) noexcept
{
    auto m = minimumWindowSize(density, requiredWidth);
    if (usableArea.width > 0)
        m.width = std::min(m.width, usableArea.width);
    if (usableArea.height > 0)
        m.height = std::min(m.height, usableArea.height);
    return m;
}

WindowSize overlapSize(WindowRect window, WindowRect area) noexcept
{
    const int w = std::min(window.right(), area.right()) - std::max(window.x, area.x);
    const int h = std::min(window.bottom(), area.bottom()) - std::max(window.y, area.y);
    return {std::max(w, 0), std::max(h, 0)};
}

WindowRect placeWindow(const std::optional<SavedWindow>& saved, const std::vector<WindowRect>& areas, Density density,
                       int requiredWidth) noexcept
{
    if (areas.empty())
        return {0, 0, kDefaultWindowSize.width, kDefaultWindowSize.height};

    WindowRect wanted{0, 0, kDefaultWindowSize.width, kDefaultWindowSize.height};
    const WindowRect* target = &areas.front();
    bool centre = true;
    if (saved)
    {
        wanted = {saved->x, saved->y, saved->width, saved->height};
        for (const auto& area : areas)
        {
            const auto o = overlapSize(wanted, area);
            if (o.width >= kMinVisibleWidth && o.height >= kMinVisibleHeight)
            {
                target = &area;
                centre = false;
                break;
            }
        }
    }

    const auto minimum = effectiveMinimum(density, *target, requiredWidth);
    wanted.width = std::clamp(wanted.width, minimum.width, std::max(target->width, minimum.width));
    wanted.height = std::clamp(wanted.height, minimum.height, std::max(target->height, minimum.height));
    if (centre)
    {
        wanted.x = target->x + (target->width - wanted.width) / 2;
        wanted.y = target->y + (target->height - wanted.height) / 2;
    }
    wanted.x = std::clamp(wanted.x, target->x, std::max(target->x, target->right() - wanted.width));
    wanted.y = std::clamp(wanted.y, target->y, std::max(target->y, target->bottom() - wanted.height));
    return wanted;
}
} // namespace backlinedsp::ui
