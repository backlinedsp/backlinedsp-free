#include "backlinedsp/ui/rack/StripLayout.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
int r(double x) noexcept
{
    return static_cast<int>(std::floor(x + 0.5));
}

int cardHeight(const LayoutMetrics& m, CardForm form) noexcept
{
    return form == CardForm::Full ? m.cardFull : m.cardCompact;
}

int blockHeight(const LayoutMetrics& m, int count, CardForm form) noexcept
{
    return count <= 0 ? 0 : count * cardHeight(m, form) + (count - 1) * m.cardGap;
}

/// Cuántas tarjetas de `form` caben en `room` px (con huecos entre ellas).
int fitCount(const LayoutMetrics& m, int room, CardForm form) noexcept
{
    return std::max(0, (room + m.cardGap) / (cardHeight(m, form) + m.cardGap));
}

/// Elige `count` de `candidates` (orden de cadena): primero los fijados, luego el resto, hasta llenar.
std::vector<int> pick(std::span<const StripItem> items, const std::vector<int>& candidates, int count)
{
    std::vector<int> chosen;
    for (const int i : candidates)
        if (static_cast<int>(chosen.size()) < count && items[static_cast<std::size_t>(i)].pinned)
            chosen.push_back(i);
    for (const int i : candidates)
        if (static_cast<int>(chosen.size()) < count && !items[static_cast<std::size_t>(i)].pinned)
            chosen.push_back(i);
    std::sort(chosen.begin(), chosen.end());
    return chosen;
}
} // namespace

int faderHeight(const LayoutMetrics& m, int clientHeight) noexcept
{
    return std::clamp(r(0.25 * (clientHeight - windowChrome(m))), m.faderMin, m.faderMax);
}

int cardZoneHeight(const LayoutMetrics& m, int clientHeight) noexcept
{
    return std::max(0, clientHeight - windowChrome(m) - stripChrome(m) - faderHeight(m, clientHeight));
}

int cardCapacity(const LayoutMetrics& m, int zone, CardForm form) noexcept
{
    return fitCount(m, zone, form);
}

int miniPanelColumns(const LayoutMetrics& m, int panelWidth) noexcept
{
    return panelWidth - 2 * m.stripPad >= 2 * m.paramMin + m.gap ? 2 : 1;
}

int miniPanelHeight(const LayoutMetrics& m, int params, int columns) noexcept
{
    params = std::clamp(params, 2, 8);
    columns = std::clamp(columns, 1, 2);
    const int rows = (params + columns - 1) / columns + 1;
    return 1 + m.stripPad + rows * m.ctl + (rows - 1) * m.cardGap + m.stripPad;
}

CardHeaderFit cardHeaderFit(const LayoutMetrics&, int) noexcept
{
    // WS-180 (b): el módulo de plugin de la dirección A no lleva «⋯» ni miniatura del editor (tres celdas: bypass,
    // nombre con miniatura de trazo y ojo); el menú va en la pulsación larga, el clic derecho y Mayús+F10, así que el
    // mini-panel siempre enseña su propio «⋯».
    return {false, false};
}

StripLayout layoutStrip(const LayoutMetrics& m, const StripLayoutInput& in)
{
    StripLayout out;
    out.fader = faderHeight(m, in.clientHeight);
    out.cardZone = std::max(0, cardZoneHeight(m, in.clientHeight) - std::max(in.reserve, 0)); // WS-205
    const int Z = out.cardZone;
    const int count = static_cast<int>(in.items.size());
    const int cardWidth = in.cardWidth;
    const auto header = cardHeaderFit(m, cardWidth);
    out.showMoreButton = header.more;
    out.showThumbnail = header.thumbnail;

    std::optional<int> open;
    if (in.openIndex && *in.openIndex >= 0 && *in.openIndex < count)
        open = in.openIndex;

    // Mini-panel: el mayor k de 2..perfil que deja sitio a la tarjeta llena, al panel y a una compacta (o «+N»).
    int k = 0;
    int columns = 0;
    int panelHeight = 0;
    if (open && in.profileParams >= 2)
    {
        columns = miniPanelColumns(m, cardWidth);
        for (int candidate = std::min(in.profileParams, 8); candidate >= 2; --candidate)
        {
            const int panel = miniPanelHeight(m, candidate, columns);
            const int tail = count > 1 ? m.cardGap + m.cardCompact : 0;
            if (m.cardFull + panel + tail <= Z)
            {
                k = candidate;
                panelHeight = panel;
                break;
            }
        }
    }
    out.panelParams = k;
    out.panelColumns = k > 0 ? columns : 0;
    out.panelHeight = panelHeight;

    std::vector<int> all;
    for (int i = 0; i < count; ++i)
        all.push_back(i);

    if (k > 0)
    {
        // Abierta + panel arriba; las demás con lo que queda: O = Z − cardFull − M(k) − cardGap.
        std::vector<int> others;
        for (const int i : all)
            if (i != *open)
                others.push_back(i);
        const int room = Z - m.cardFull - panelHeight - m.cardGap;
        const int n = static_cast<int>(others.size());
        int shown = 0;
        out.form = CardForm::Full;
        if (n > 0)
        {
            if (blockHeight(m, n, CardForm::Full) <= room)
                shown = n;
            else if (blockHeight(m, n, CardForm::Compact) <= room)
            {
                out.form = CardForm::Compact;
                shown = n;
            }
            else
            {
                out.form = CardForm::Compact;
                shown = std::max(0, fitCount(m, room, CardForm::Compact) - 1);
            }
        }
        auto chosen = pick(in.items, others, shown);
        chosen.push_back(*open);
        std::sort(chosen.begin(), chosen.end());
        out.visible = std::move(chosen);
        out.hidden = count - static_cast<int>(out.visible.size());
        const int othersShown = static_cast<int>(out.visible.size()) - 1;
        int used = m.cardFull + panelHeight;
        if (othersShown > 0)
            used += m.cardGap + blockHeight(m, othersShown, out.form);
        if (out.hidden > 0)
            used += m.cardGap + m.cardCompact;
        out.usedHeight = used;
    }
    else
    {
        if (blockHeight(m, count, CardForm::Full) <= Z)
        {
            out.form = CardForm::Full;
            out.visible = all;
        }
        else if (blockHeight(m, count, CardForm::Compact) <= Z)
        {
            out.form = CardForm::Compact;
            out.visible = all;
        }
        else
        {
            out.form = CardForm::Compact;
            const int shown = std::max(0, fitCount(m, Z, CardForm::Compact) - 1);
            std::vector<int> candidates = all;
            std::vector<int> chosen;
            if (open && shown > 0) // la tarjeta tocada, aunque no quepa su panel, sigue siendo la primera en prioridad
            {
                chosen.push_back(*open);
                candidates.erase(std::remove(candidates.begin(), candidates.end(), *open), candidates.end());
            }
            const auto rest = pick(in.items, candidates, shown - static_cast<int>(chosen.size()));
            chosen.insert(chosen.end(), rest.begin(), rest.end());
            std::sort(chosen.begin(), chosen.end());
            out.visible = std::move(chosen);
        }
        out.hidden = count - static_cast<int>(out.visible.size());
        const int shown = static_cast<int>(out.visible.size());
        int used = blockHeight(m, shown, out.form);
        if (out.hidden > 0)
            used += (shown > 0 ? m.cardGap : 0) + m.cardCompact;
        out.usedHeight = used;
    }
    out.addTarget =
        !in.showMode && out.hidden == 0 && Z - out.usedHeight >= m.cardCompact + (out.usedHeight > 0 ? m.cardGap : 0);
    return out;
}
} // namespace backlinedsp::ui
