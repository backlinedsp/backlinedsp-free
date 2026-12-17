#include "backlinedsp/ui/rack/IndicatorLogic.h"

#include "backlinedsp/i18n/I18n.h"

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

namespace
{
/// «3 avisos»: el número sale con tope («99+») y el plural lo decide el recuento real.
std::string alertsCountText(int count)
{
    const auto number = alertsNumber(count);
    return i18n::tr("app.topbar.alerts.label", {{"count", count}, {"number", std::string_view(number)}});
}
} // namespace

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
            label.alerts = alertsCountText(alerts.count);
        else if (!cutsVisible)
            label.alerts = i18n::tr("app.topbar.alerts.idle"); // audio cerrado y nada que contar: el indicador sigue
                                                               // siendo la entrada a la lista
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
        return alertsCountText(kAlertsCap + 1);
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
    // La frase entera es una plantilla que reúne tres partes ya traducidas: la puntuación entre ellas es del catálogo.
    std::string alertsPart;
    if (!anyAlerts)
        alertsPart = i18n::tr("app.topbar.alerts.a11yNone");
    else if (alerts.look == AlertsLook::Red)
        alertsPart = i18n::tr("app.topbar.alerts.a11yUnseenRed", {{"count", alerts.count}});
    else
        alertsPart = i18n::tr("app.topbar.alerts.a11yUnseen", {{"count", alerts.count}});
    const std::string panelPart =
        open ? i18n::tr("app.topbar.alerts.panelClose") : i18n::tr("app.topbar.alerts.panelOpen");
    if (!cutsVisible)
        return i18n::tr("app.topbar.indicator.a11yNoCuts",
                        {{"alerts", std::string_view(alertsPart)}, {"panel", std::string_view(panelPart)}});
    const auto cutsPart = i18n::tr("app.topbar.cuts.a11y", {{"count", std::min(summary.total, cuts::kBarCap)}});
    return i18n::tr("app.topbar.indicator.a11y", {{"cuts", std::string_view(cutsPart)},
                                                  {"alerts", std::string_view(alertsPart)},
                                                  {"panel", std::string_view(panelPart)}});
}
} // namespace backlinedsp::ui::indicator
