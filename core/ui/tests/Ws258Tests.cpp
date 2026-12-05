// WS-258: lógica pura de los flecos de los avisos tras la beta.27. D1 (el icono de «nada que contar»), D4 (la insignia
// con 0 cortes y sin avisos es sólo ✓). Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/IndicatorLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace backlinedsp::ui;

TEST_CASE("ws258 d1 indicator: the icon of nothing to count is the bell", "[ws258][indicator]")
{
    CHECK(indicator::idleGlyph() == indicator::Glyph::Bell);
    CHECK(indicator::idleGlyph() == indicator::alertsGlyph()); // un solo dibujo para «avisos»: campana
    CHECK(indicator::idleGlyph() != indicator::cutsGlyph(false));
    CHECK(indicator::idleGlyph() != indicator::cutsGlyph(true));
}

TEST_CASE("ws258 d4 indicator: zero cuts and no alerts is a check with no number", "[ws258][indicator]")
{
    const AlertsState none{AlertsLook::Off, 0};
    const auto calm = indicator::labelFor(true, 0, none, IndicatorLevel::Badge);
    CHECK(calm.badge.empty());
    CHECK(calm.badgeOf == indicator::BadgeOf::None);
    CHECK_FALSE(calm.alertsMark);
    CHECK(calm.hasCuts);
    CHECK_FALSE(calm.hasAlerts);
    // El icono de la parte de cortes en calma es la comprobacion.
    CHECK(indicator::cutsGlyph(false) == indicator::Glyph::Check);

    // Con avisos y 0 cortes, la insignia es la cuenta de avisos; con cortes, la de cortes.
    const auto withAlerts = indicator::labelFor(true, 0, AlertsState{AlertsLook::Amber, 3}, IndicatorLevel::Badge);
    CHECK(withAlerts.badge == "3");
    CHECK(withAlerts.badgeOf == indicator::BadgeOf::Alerts);
    const auto withCuts = indicator::labelFor(true, 7, none, IndicatorLevel::Badge);
    CHECK(withCuts.badge == "7");
    CHECK(withCuts.badgeOf == indicator::BadgeOf::Cuts);

    // El nombre accesible sigue diciendo la frase entera.
    CutsSummary summary;
    summary.known = true;
    CHECK(indicator::accessibleName(true, summary, none, false).find("0 cortes") != std::string::npos);
}
