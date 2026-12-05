// WS-143: reparto vertical del Rack (ColumnLayout). Lógica pura, sin JUCE. Nombres de TEST_CASE sólo ASCII
// (ctest/Windows).

#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/rack/ColumnLayout.h"
#include "backlinedsp/ui/rack/StripLayout.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <span>

using namespace backlinedsp::ui;

namespace
{
constexpr Density kDensities[] = {Density::Compact, Density::Normal, Density::Touch};
constexpr TextScale kScales[] = {TextScale::Normal, TextScale::Large, TextScale::XLarge};
} // namespace

TEST_CASE("ws143 logic: zone content adds a card gap between each block present", "[ws143][logic]")
{
    const auto m = layoutFor(Density::Normal, TextScale::Normal);
    CHECK(zoneContentHeight(m, 0, false, false) == 0);
    CHECK(zoneContentHeight(m, 0, false, true) == m.cardCompact);
    CHECK(zoneContentHeight(m, 100, false, true) == 100 + m.cardGap + m.cardCompact);
    CHECK(zoneContentHeight(m, 100, true, true) == 100 + 2 * (m.cardGap + m.cardCompact));
    CHECK(zoneContentHeight(m, 0, true, true) == m.cardCompact + m.cardGap + m.cardCompact);
    CHECK(zoneContentHeight(m, -5, false, false) == 0);
}

TEST_CASE("ws143 logic: the spare of the card budget goes to the fader and the total does not change", "[ws143][logic]")
{
    const auto s = splitColumnHeight(330, 164, 158);
    CHECK(s.content == 164);
    CHECK(s.spare == 166);
    CHECK(s.fader == 324);
    CHECK(s.content + s.fader == 330 + 158);

    // Contenido mayor que el presupuesto: no se inventa espacio.
    const auto over = splitColumnHeight(100, 140, 158);
    CHECK(over.content == 100);
    CHECK(over.spare == 0);
    CHECK(over.fader == 158);

    // Presupuesto cero.
    const auto none = splitColumnHeight(0, 0, 90);
    CHECK(none.spare == 0);
    CHECK(none.fader == 90);
}

TEST_CASE("ws143 logic: every strip of the layout table keeps zone plus fader and gains travel", "[ws143][logic]")
{
    int audited = 0;
    for (const auto d : kDensities)
        for (const auto scale : kScales)
        {
            const auto m = layoutFor(d, scale);
            for (const int hc : {600, 690, 768, 900, 1002})
                for (const int count : {0, 1, 2, 5})
                {
                    const int F = faderHeight(m, hc);
                    const int Z = cardZoneHeight(m, hc);
                    const int cardsUsed = count <= 0 ? 0 : std::min(count * m.cardFull + (count - 1) * m.cardGap, Z);
                    const auto s = splitColumnHeight(Z, zoneContentHeight(m, cardsUsed, false, count < 5), F);
                    INFO("densidad " << static_cast<int>(d) << " escala " << static_cast<int>(scale) << " Hc " << hc
                                     << " plugins " << count);
                    CHECK(s.content + s.fader == Z + F);
                    CHECK(s.fader >= F);
                    CHECK(s.spare >= 0);
                    ++audited;
                }
        }
    CHECK(audited == 3 * 3 * 5 * 4);
}

TEST_CASE("ws143 logic: meter marks are the five documented levels in descending order", "[ws143][logic]")
{
    REQUIRE(kMeterMarksDb.size() == 5);
    CHECK(kMeterMarksDb[0] == 0.0f);
    CHECK(kMeterMarksDb[1] == -6.0f);
    CHECK(kMeterMarksDb[2] == -12.0f);
    CHECK(kMeterMarksDb[3] == -24.0f);
    CHECK(kMeterMarksDb[4] == -48.0f);
    for (std::size_t i = 1; i < kMeterMarksDb.size(); ++i)
        CHECK(kMeterMarksDb[i] < kMeterMarksDb[i - 1]);
}

TEST_CASE("ws143 logic: a row takes the zone of its fullest strip and one fader height", "[ws143][logic][row]")
{
    const std::array<int, 3> mixed{0, 164, 296};
    const auto row = splitRowHeights(332, 158, mixed);
    CHECK(row.listZone == 296);
    CHECK(row.fader == 158 + 332 - 296);

    const std::array<int, 3> two{0, 164, 100};
    const auto r2 = splitRowHeights(332, 158, two);
    CHECK(r2.listZone == 164);
    CHECK(r2.fader == 326);

    const std::array<int, 2> none{0, 0};
    CHECK(splitRowHeights(332, 158, none).listZone == 0);
    CHECK(splitRowHeights(332, 158, none).fader == 490);

    // Sin tiras, o contenido por encima del presupuesto: no se inventa espacio.
    CHECK(splitRowHeights(332, 158, std::span<const int>{}).fader == 490);
    const std::array<int, 1> over{400};
    const auto r3 = splitRowHeights(332, 158, over);
    CHECK(r3.listZone == 332);
    CHECK(r3.fader == 158);

    // Invariante: zona + fader = presupuesto + F, sea cual sea la fila.
    for (const int most : {0, 44, 164, 296, 332, 500})
    {
        const std::array<int, 2> c{most, 10};
        const auto s = splitRowHeights(332, 158, c);
        CHECK(s.listZone + s.fader == 332 + 158);
    }
}
