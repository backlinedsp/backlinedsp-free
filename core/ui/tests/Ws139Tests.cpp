// WS-139: reparto de la fila única del panel de edición (`planPanelBar`). Lógica pura (sin JUCE). Nombres de TEST_CASE
// sólo ASCII.
//
// Anchos de partida medidos sobre las capturas de beta.6 (Normal: ctl 44, gap 8; Táctil: ctl 56, gap 12): Volver
// 95/119, Parámetros 130/154, Flotante 109/131, «Escuchar sin plugin» 180/210; pestañas: la activa 130/150 y las demás
// 92/110.

#include "backlinedsp/ui/rack/BarsLogic.h"
#include "backlinedsp/ui/rack/EditPanelLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <vector>

using namespace backlinedsp::ui;

namespace
{
PanelBarMeasure measure(bool touch, int width, int channels, int plugins)
{
    PanelBarMeasure m;
    m.width = width;
    m.ctl = touch ? 56 : 44;
    m.gap = touch ? 12 : 8;
    m.nChannels = channels;
    m.nPlugins = plugins;
    const int active = touch ? 150 : 130;
    const int other = touch ? 110 : 92;
    m.tabsIdealWidth = plugins == 0 ? 0 : active + (plugins - 1) * (m.gap + other);
    m.backLabelled = touch ? 119 : 95;
    m.paramsLabelled = touch ? 154 : 130;
    m.floatLabelled = touch ? 131 : 109;
    m.listenLabelled = touch ? 210 : 180;
    return m;
}

std::vector<Span> visibleSpans(const PanelBarPlan& p)
{
    std::vector<Span> out;
    for (const auto& s : {p.back, p.tabs, p.retry, p.closeAll, p.listen, p.params, p.floatBtn, p.abA, p.abB, p.bypass,
                          p.prev, p.next, p.more})
        if (!s.empty())
            out.push_back(s);
    std::sort(out.begin(), out.end(), [](const Span& a, const Span& b) { return a.x < b.x; });
    return out;
}

void checkNoOverlap(const PanelBarPlan& p, int width)
{
    const auto spans = visibleSpans(p);
    for (std::size_t i = 0; i < spans.size(); ++i)
    {
        CHECK(spans[i].x >= 0);
        CHECK(spans[i].right() <= width);
        if (i > 0)
            CHECK(spans[i - 1].right() <= spans[i].x);
    }
}
} // namespace

TEST_CASE("ws139 plan: 1366 Normal with 5 channels and 2 plugins keeps the name, all channels and no menu",
          "[ws139][plan]")
{
    const auto p = planPanelBar(measure(false, 1342, 5, 2));
    CHECK(p.level == PanelBarLevel::ListenIcon);
    CHECK(p.fits);
    CHECK(p.overflow.empty());
    CHECK(p.more.empty());
    CHECK(p.channelNames);
    CHECK(p.channelsShown == 5);
    CHECK(p.back.width == 95);
    CHECK(p.listen.width == 44);
    CHECK(p.params.width == 130);
    CHECK(p.floatBtn.width == 109);
    checkNoOverlap(p, 1342);
}

TEST_CASE("ws139 plan: a wide window keeps every label", "[ws139][plan]")
{
    const auto p = planPanelBar(measure(false, 1800, 5, 2));
    CHECK(p.level == PanelBarLevel::Full);
    CHECK(p.listen.width == 180);
    CHECK(p.channelNames);
    CHECK(p.channelsShown == 5);
    checkNoOverlap(p, 1800);
}

TEST_CASE("ws139 plan: 1366 Normal with 5 plugins drops the labels but keeps A/B", "[ws139][plan]")
{
    const auto p = planPanelBar(measure(false, 1342, 5, 5));
    CHECK(p.level == PanelBarLevel::IconsOnly);
    CHECK_FALSE(p.channelNames);
    CHECK(p.back.width == 44);
    CHECK(p.params.width == 44);
    CHECK(p.floatBtn.width == 44);
    CHECK_FALSE(p.abA.empty());
    CHECK_FALSE(p.abB.empty());
    CHECK(p.overflow.empty());
    checkNoOverlap(p, 1342);
}

TEST_CASE("ws139 plan: 1024 Normal is icons only with a window of channels and no overlaps", "[ws139][plan]")
{
    const auto p = planPanelBar(measure(false, 1000, 5, 2));
    CHECK(p.level == PanelBarLevel::IconsOnly);
    CHECK(p.fits);
    CHECK(p.channelsShown == 5);
    CHECK_FALSE(p.channelNames);
    checkNoOverlap(p, 1000);
}

TEST_CASE("ws139 plan: 1024 Normal with 6 channels and 6 plugins scrolls the tabs", "[ws139][plan]")
{
    const auto p = planPanelBar(measure(false, 1000, 6, 6));
    CHECK(p.level >= PanelBarLevel::IconsOnly);
    CHECK(p.fits);
    CHECK(p.scrolls);
    CHECK(p.channelsShown <= 6);
    checkNoOverlap(p, 1000);
}

TEST_CASE("ws139 plan: 1366 Touch is icons only and every control is at least 56 px", "[ws139][plan]")
{
    const auto p = planPanelBar(measure(true, 1334, 5, 2));
    CHECK(p.level == PanelBarLevel::IconsOnly);
    CHECK(p.fits);
    for (const auto& s : {p.back, p.listen, p.params, p.floatBtn, p.abA, p.abB, p.bypass, p.prev, p.next})
        CHECK(s.width >= 56);
    checkNoOverlap(p, 1334);
}

TEST_CASE("ws139 plan: 1024 Touch with many plugins moves CloseAll and A/B to the menu, Listen stays", "[ws139][plan]")
{
    auto m = measure(true, 992, 5, 5);
    m.hasCloseAll = true;
    const auto p = planPanelBar(m);
    CHECK(p.level == PanelBarLevel::AbInMenu);
    CHECK(p.fits);
    CHECK(p.more.width == 56);
    CHECK(p.overflow == std::vector<PanelBarItem>{PanelBarItem::CloseAll, PanelBarItem::AbA, PanelBarItem::AbB});
    CHECK_FALSE(p.listen.empty()); // «Escuchar» exige mantener pulsado: nunca va a un menú
    CHECK(p.closeAll.empty());
    CHECK(p.abA.empty());
    CHECK(p.abB.empty());
    checkNoOverlap(p, 992);
}

TEST_CASE("ws139 plan: the retry button goes to the menu before A/B", "[ws139][plan]")
{
    auto m = measure(false, 1000, 6, 6);
    m.hasRetry = true;
    const auto p = planPanelBar(m);
    CHECK(p.level >= PanelBarLevel::OverflowMenu);
    CHECK(p.retry.empty());
    CHECK(std::find(p.overflow.begin(), p.overflow.end(), PanelBarItem::Retry) != p.overflow.end());
    CHECK_FALSE(p.more.empty());
}

TEST_CASE("ws139 plan: without an editor there are no params, float or A/B and they take no width", "[ws139][plan]")
{
    auto m = measure(false, 1342, 5, 2);
    m.hasParams = m.hasFloat = m.hasAb = false;
    const auto p = planPanelBar(m);
    CHECK(p.params.empty());
    CHECK(p.floatBtn.empty());
    CHECK(p.abA.empty());
    CHECK(p.abB.empty());
    CHECK_FALSE(p.bypass.empty());
    CHECK_FALSE(p.prev.empty());
    CHECK_FALSE(p.next.empty());
    checkNoOverlap(p, 1342);
}

TEST_CASE("ws139 plan: the menu button exists exactly when something moved to it", "[ws139][plan]")
{
    for (const int width : {992, 1000, 1200, 1342, 2000})
        for (const bool touch : {false, true})
            for (const bool closeAll : {false, true})
            {
                auto m = measure(touch, width, 6, 8);
                m.hasCloseAll = closeAll;
                m.hasRetry = closeAll;
                const auto p = planPanelBar(m);
                CHECK(p.overflow.empty() == p.more.empty());
            }
}

TEST_CASE("ws139 plan: no channels and no plugins still leaves an area for the tabs", "[ws139][plan]")
{
    const auto p = planPanelBar(measure(false, 1342, 0, 0));
    CHECK(p.channelsShown == 0);
    CHECK_FALSE(p.scrolls);
    CHECK(p.tabs.width > 0);
    checkNoOverlap(p, 1342);
}

TEST_CASE("ws139 plan: property sweep, monotone level and no overlap from 1024 to 2560", "[ws139][plan]")
{
    for (const bool touch : {false, true})
        for (int channels = 0; channels <= 8; channels += 2)
            for (int plugins = 0; plugins <= 10; plugins += 2)
                for (const bool extras : {false, true})
                {
                    int previous = 99;
                    for (int width = 960; width <= 2560; width += 37)
                    {
                        auto m = measure(touch, width, channels, plugins);
                        m.hasCloseAll = m.hasRetry = extras;
                        const auto p = planPanelBar(m);
                        CHECK(static_cast<int>(p.level) <= previous); // más ancho nunca recorta más
                        previous = static_cast<int>(p.level);
                        if (p.fits)
                            checkNoOverlap(p, width);
                        CHECK(p.overflow.empty() == p.more.empty());
                        CHECK(p.channelsShown <= channels);
                    }
                }
}

// ---- planWholeTabs: nunca una pestana a medias --------------------------------------------------------------------
namespace
{
std::vector<int> idealTabs(int count)
{
    std::vector<int> v;
    for (int i = 0; i < count; ++i)
        v.push_back(i == 0 ? 130 : 92);
    return v;
}

void checkWhole(const TabStripPlan& plan, int available, int chipW, int gap, int minTab, int current)
{
    int shown = 0;
    int lastEnd = -1;
    for (std::size_t i = 0; i < plan.tabs.size(); ++i)
    {
        const auto& t = plan.tabs[i];
        if (!t.visible)
        {
            CHECK(t.width == 0);
            continue;
        }
        ++shown;
        CHECK(t.x >= 0);
        CHECK(t.x + t.width <= std::max(available, 1)); // entera dentro de su zona
        if (lastEnd >= 0)
            CHECK(t.x >= lastEnd + gap);
        lastEnd = t.x + t.width;
        CHECK(t.width >= (shown > 1 || plan.hidden == 0 ? std::min(minTab, available) : minTab / 2));
    }
    CHECK(shown + plan.hidden == static_cast<int>(plan.tabs.size()));
    CHECK(plan.scrolls == (plan.hidden > 0));
    if (!plan.tabs.empty() && (plan.hidden == 0 || available - chipW - gap >= minTab / 2))
        CHECK(plan.tabs[static_cast<std::size_t>(std::clamp(current, 0, static_cast<int>(plan.tabs.size()) - 1))]
                  .visible);
    if (plan.hidden > 0 && available >= minTab + gap + chipW)
        CHECK(plan.contentWidth + gap + chipW <= available); // el chip «+N» tiene sitio tras la última pestaña
}
} // namespace

TEST_CASE("ws139 tabs: when everything fits nothing is hidden", "[ws139][tabs]")
{
    const auto plan = planWholeTabs(idealTabs(2), 600, 88, 440, 8, 0, 66);
    CHECK(plan.hidden == 0);
    CHECK_FALSE(plan.scrolls);
    checkWhole(plan, 600, 66, 8, 88, 0);
}

TEST_CASE("ws139 tabs: tabs that do not fit whole are hidden and counted, the active one stays", "[ws139][tabs]")
{
    for (int current = 0; current < 9; ++current)
    {
        const auto plan = planWholeTabs(idealTabs(9), 500, 88, 440, 8, current, 66);
        CHECK(plan.hidden > 0);
        CHECK(plan.scrolls);
        CHECK(plan.contentWidth + 8 + 66 <= 500);
        checkWhole(plan, 500, 66, 8, 88, current);
    }
}

TEST_CASE("ws139 tabs: property sweep, whole tabs only", "[ws139][tabs]")
{
    for (int count = 0; count <= 12; ++count)
        for (int available = 150; available <= 1400; available += 53)
            for (int current = 0; current < std::max(count, 1); current += 3)
            {
                const auto plan = planWholeTabs(idealTabs(count), available, 88, 440, 8, current, 66);
                if (count == 0)
                {
                    CHECK(plan.tabs.empty());
                    continue;
                }
                checkWhole(plan, available, 66, 8, 88, current);
            }
}
