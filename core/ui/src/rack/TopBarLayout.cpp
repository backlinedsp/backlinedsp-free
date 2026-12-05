#include "backlinedsp/ui/rack/TopBarLayout.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
int badgeWidth(const TopBarTitleInputs& in, BadgeText text) noexcept
{
    switch (text)
    {
    case BadgeText::Full:
        return in.badgeFull;
    case BadgeText::Medium:
        return in.badgeMedium;
    case BadgeText::Short:
        return in.badgeShort;
    }
    return in.badgeShort;
}
} // namespace

TopBarTitleLayout layoutTopBarTitle(const TopBarTitleInputs& in) noexcept
{
    TopBarTitleLayout out;
    const int total = std::max(0, in.areaWidth);
    const int gap = std::max(0, in.gap);
    int brand = std::min(std::max(0, in.brandWidth), total);

    if (!in.showMode)
    {
        out.brand = {0, brand};
        const int free = total - brand - (brand > 0 ? gap : 0);
        const int name = std::min(std::max(0, in.nameWidth), std::max(0, free));
        if (name >= std::min(in.minNameWidth, std::max(0, in.nameWidth)) && name > 0)
            out.name = {brand + (brand > 0 ? gap : 0), name};
        return out;
    }

    const int minName = std::max(0, in.minNameWidth);
    // Con marca y nombre mínimo: el texto más largo de la insignia que deje sitio a los tres.
    bool placed = false;
    for (const auto text : {BadgeText::Full, BadgeText::Medium, BadgeText::Short})
    {
        const int badge = badgeWidth(in, text);
        if (brand + gap + minName + gap + badge <= total)
        {
            out.badgeText = text;
            out.badge = {total - badge, badge};
            placed = true;
            break;
        }
    }
    if (!placed)
    {
        // Sin sitio para el nombre: marca + insignia, con el texto más largo que quepa.
        for (const auto text : {BadgeText::Full, BadgeText::Medium, BadgeText::Short})
        {
            const int badge = badgeWidth(in, text);
            if (brand + gap + badge <= total)
            {
                out.badgeText = text;
                out.badge = {total - badge, badge};
                placed = true;
                break;
            }
        }
    }
    if (!placed)
    {
        // Ni marca ni insignia caben juntas: manda la insignia, sin marca, con el texto más largo que quepa.
        brand = 0;
        out.badgeText = BadgeText::Short;
        for (const auto text : {BadgeText::Full, BadgeText::Medium, BadgeText::Short})
            if (badgeWidth(in, text) <= total)
            {
                out.badgeText = text;
                break;
            }
        const int badge = std::min(badgeWidth(in, out.badgeText), total);
        out.badge = {total - badge, badge};
    }

    out.brand = {0, brand};
    const int nameStart = brand + (brand > 0 ? gap : 0);
    const int nameFree = out.badge.x - gap - nameStart;
    if (nameFree >= minName && nameFree > 0)
        out.name = {nameStart, std::min(std::max(0, in.nameWidth), nameFree)};
    return out;
}
} // namespace backlinedsp::ui
