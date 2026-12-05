#include "backlinedsp/ui/rack/IndicatorLogic.h"

#include <algorithm>

namespace backlinedsp::ui::indicator
{
Glyph cutsGlyph(bool cutsWorry) noexcept
{
    return cutsWorry ? Glyph::Warning : Glyph::Check;
}

Glyph alertsGlyph() noexcept
{
    return Glyph::Bell;
}

Glyph idleGlyph() noexcept
{
    return Glyph::Bell;
}

Glyph badgeGlyph(BadgeOf of, bool cutsWorry) noexcept
{
    return of == BadgeOf::Alerts ? alertsGlyph() : cutsGlyph(cutsWorry);
}

std::string cutsNumber(std::uint64_t total)
{
    return total > kCutsCap ? std::to_string(kCutsCap) + "+" : std::to_string(total);
}

std::string alertsNumber(int count)
{
    return count > kAlertsCap ? std::string("99+") : std::to_string(std::max(0, count));
}

Label labelFor(bool cutsVisible, std::uint64_t cutsTotal, const AlertsState& alerts, IndicatorLevel level)
{
    Label label;
    const bool anyAlerts = alerts.look != AlertsLook::Off && alerts.count > 0;
    label.hasCuts = cutsVisible;
    label.hasAlerts = anyAlerts;
    const auto capped = std::min(cutsTotal, cuts::kBarCap);
    switch (level)
    {
    case IndicatorLevel::Full:
        if (cutsVisible)
            label.cuts = cuts::counterText(cutsTotal);
        if (anyAlerts)
            label.alerts = alertsNumber(alerts.count) + (alerts.count == 1 ? " aviso" : " avisos");
        else if (!cutsVisible)
            label.alerts = "Avisos"; // audio cerrado y nada que contar: el indicador sigue siendo la entrada a la lista
        break;
    case IndicatorLevel::Short:
        if (cutsVisible)
            label.cuts = cutsNumber(capped);
        if (anyAlerts)
            label.alerts = alertsNumber(alerts.count);
        break;
    case IndicatorLevel::Badge:
        // N12: la insignia enseña el número de CORTES; los avisos se marcan con un punto y con el color. Sin cortes que
        // contar la insignia es la cuenta de avisos, con la campana (la forma dice de qué es el número).
        if (cutsVisible && cutsTotal > 0)
        {
            label.badge = cutsNumber(capped);
            label.badgeOf = BadgeOf::Cuts;
            label.alertsMark = anyAlerts;
        }
        else if (anyAlerts)
        {
            label.badge = alertsNumber(alerts.count);
            label.badgeOf = BadgeOf::Alerts;
        }
        break;
    }
    return label;
}

std::string alertsReserve(IndicatorLevel level)
{
    switch (level)
    {
    case IndicatorLevel::Full:
        return "99+ avisos";
    case IndicatorLevel::Short:
        return "99+";
    case IndicatorLevel::Badge:
        return {};
    }
    return {};
}

std::string accessibleName(bool cutsVisible, const CutsSummary& summary, const AlertsState& alerts, bool open)
{
    const bool anyAlerts = alerts.look != AlertsLook::Off && alerts.count > 0;
    if (!anyAlerts && cutsVisible)
        return cuts::counterAccessibleName(summary, open); // el contador de siempre
    std::string name;
    if (cutsVisible)
    {
        const auto total = std::min(summary.total, cuts::kBarCap);
        name = std::to_string(total) + (summary.total == 1 ? " corte de audio" : " cortes de audio") + ". ";
    }
    if (!anyAlerts)
        name += "Avisos: ninguno";
    else
    {
        name += std::to_string(alerts.count) + (alerts.count == 1 ? " aviso sin ver" : " avisos sin ver");
        if (alerts.look == AlertsLook::Red)
            name += ", hay un fallo que afecta al sonido";
    }
    name += open ? ". Cerrar el panel de avisos y cortes" : ". Abrir el panel de avisos y cortes";
    return name;
}
} // namespace backlinedsp::ui::indicator
