#include "backlinedsp/ui/rack/HelpLogic.h"

#include "backlinedsp/ui/rack/LayerAvoidLogic.h"

#include <algorithm>
#include <array>

namespace backlinedsp::ui
{
namespace
{
int clampTo(int v, int lo, int hi) noexcept
{
    return std::max(lo, std::min(v, std::max(lo, hi)));
}
} // namespace

IRect placeHelpBubble(const IRect& anchor, int w, int h, const IRect& bounds, const std::vector<IRect>& avoid,
                      int gap) noexcept
{
    const auto fitX = [&](int x) { return clampTo(x, bounds.x, bounds.right() - w); };
    const auto fitY = [&](int y) { return clampTo(y, bounds.y, bounds.bottom() - h); };
    // Alineada con el borde izquierdo del control (o con el derecho si se saldría) y centrada en vertical en los lados.
    const int centreY = anchor.y + (anchor.h - h) / 2;
    const std::array<IRect, 4> candidates = {{
        {fitX(anchor.x), anchor.bottom() + gap, w, h}, // debajo
        {fitX(anchor.x), anchor.y - gap - h, w, h},    // encima
        {anchor.right() + gap, fitY(centreY), w, h},   // a la derecha
        {anchor.x - gap - w, fitY(centreY), w, h},     // a la izquierda
    }};
    const auto inside = [&](const IRect& r)
    { return r.x >= bounds.x && r.y >= bounds.y && r.right() <= bounds.right() && r.bottom() <= bounds.bottom(); };
    const auto clearOfAvoid = [&](const IRect& r)
    { return std::none_of(avoid.begin(), avoid.end(), [&](const IRect& a) { return rectsOverlap(r, a); }); };
    const auto clear = [&](const IRect& r) { return !rectsOverlap(r, anchor) && clearOfAvoid(r); };

    for (const auto& c : candidates)
        if (inside(c) && clear(c))
            return c;
    // Ninguna cabe entera: la primera que no tape ni el control ni el editor, recolocada dentro de la ventana.
    for (const auto& c : candidates)
    {
        const IRect moved{fitX(c.x), fitY(c.y), w, h};
        if (clear(moved))
            return moved;
    }
    // Último recurso: debajo, apartada del editor hacia arriba como los avisos (WS-128).
    IRect fallback{fitX(anchor.x), fitY(anchor.bottom() + gap), w, h};
    for (const auto& a : avoid)
        fallback = keepOutOf(fallback, a, gap, bounds.y);
    return fallback;
}
} // namespace backlinedsp::ui
