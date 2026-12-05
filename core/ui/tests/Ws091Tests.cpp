// WS-091: lógica pura de las barras v2 (la superior y, desde WS-114 b, la franja de modos que sustituye a la
// inferior) y de la cola de avisos flotantes. Sin JUCE.
// Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/rack/BarsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <vector>

using namespace backlinedsp::ui;

namespace
{
TopBarMeasure measure(int width, bool show = false)
{
    TopBarMeasure m;
    m.width = width;
    m.gap = 8;
    m.ctl = 44;
    m.showMode = show;
    m.brandW = 80;
    m.nameW = 150;
    m.minNameW = 98;
    m.badgeFull = 190;
    m.badgeMedium = 120;
    m.badgeShort = 70;
    m.snapNameW = 110;
    m.snapNumW = 20;
    m.nextW = 110;
    m.chipW = 70;
    m.statusW = 170;
    m.showW = 96;
    m.panicW = 140;
    return m;
}

bool disjoint(const Span& a, const Span& b)
{
    return a.empty() || b.empty() || a.right() <= b.x || b.right() <= a.x;
}

std::vector<Span> visibleSpans(const TopBarPlan& p)
{
    std::vector<Span> out;
    for (const auto& s : {p.title, p.prev, p.block, p.next, p.status, p.show, p.panic})
        if (!s.empty())
            out.push_back(s);
    return out;
}
} // namespace

TEST_CASE("ws091 heights: the bar is ctl + 2 barPad in every density", "[ws091][bars]")
{
    CHECK(layoutFor(Density::Compact, TextScale::Normal).ctl +
              2 * layoutFor(Density::Compact, TextScale::Normal).barPad ==
          40);
    CHECK(layoutFor(Density::Normal, TextScale::Normal).ctl +
              2 * layoutFor(Density::Normal, TextScale::Normal).barPad ==
          60);
    CHECK(layoutFor(Density::Touch, TextScale::Normal).ctl + 2 * layoutFor(Density::Touch, TextScale::Normal).barPad ==
          72);
    // El cromo de ventana del anexo C sale de las dos barras: 2 x 60 + 2 x gap = 136 en Normal.
    CHECK(windowChrome(layoutFor(Density::Normal, TextScale::Normal)) == 136);
}

TEST_CASE("ws091 topbar: a wide bar keeps everything and the pieces do not overlap", "[ws091][bars][topbar]")
{
    const auto plan = planTopBar(measure(1500, true));
    CHECK(plan.fits);
    CHECK(plan.level == TopBarLevel::Full);
    CHECK(plan.showName);
    CHECK(plan.showStatus);
    CHECK(plan.showNext);
    CHECK_FALSE(plan.numberOnly);
    const auto spans = visibleSpans(plan);
    for (std::size_t i = 0; i < spans.size(); ++i)
    {
        CHECK(spans[i].x >= 0);
        CHECK(spans[i].right() <= 1500);
        for (std::size_t j = i + 1; j < spans.size(); ++j)
            CHECK(disjoint(spans[i], spans[j]));
    }
}

TEST_CASE("ws091 topbar: the cuts come in the documented order", "[ws091][bars][topbar]")
{
    // Se estrecha la barra de a un píxel: el nivel nunca baja y cada nivel recorta exactamente lo que dice el diseño.
    int previous = 0;
    bool seen[5] = {false, false, false, false, false};
    for (int width = 1500; width >= 480; --width)
    {
        const auto plan = planTopBar(measure(width));
        const int level = static_cast<int>(plan.level);
        CHECK(level >= previous);
        previous = level;
        seen[level] = true;
        CHECK(plan.showName == (level < 1));
        CHECK(plan.showStatus == (level < 2));
        CHECK(plan.showNext == (level < 3));
        CHECK(plan.numberOnly == (level >= 4));
    }
    for (const bool s : seen)
        CHECK(s); // los cinco niveles aparecen al estrechar
}

TEST_CASE("ws091 topbar: SHOW and PANIC never give way and nothing overlaps while it fits", "[ws091][bars][topbar]")
{
    for (const bool show : {false, true})
        for (int width = 1920; width >= 560; width -= 7)
        {
            const auto m = measure(width, show);
            const auto plan = planTopBar(m);
            INFO("width=" << width << " show=" << show);
            CHECK(plan.show.width == m.showW);
            CHECK(plan.panic.width == m.panicW);
            CHECK(plan.panic.right() == width); // pegado al borde derecho
            CHECK(plan.show.right() + m.gap == plan.panic.x);
            if (!plan.fits)
                continue;
            const auto spans = visibleSpans(plan);
            for (std::size_t i = 0; i < spans.size(); ++i)
            {
                CHECK(spans[i].right() <= width);
                for (std::size_t j = i + 1; j < spans.size(); ++j)
                    CHECK(disjoint(spans[i], spans[j]));
            }
            // El título deja sitio a la marca (y a la insignia en SHOW) con el mínimo de cada una.
            CHECK(plan.title.width >= m.brandW + (show ? m.gap + m.badgeShort : 0));
        }
}

TEST_CASE("ws091 topbar: the snapshot block is centred when there is room", "[ws091][bars][topbar]")
{
    const auto m = measure(1800);
    const auto plan = planTopBar(m);
    const int centre = plan.prev.x + (plan.next.right() - plan.prev.x) / 2;
    CHECK(std::abs(centre - m.width / 2) <= 2);
    CHECK(plan.prev.width == m.ctl);
    CHECK(plan.next.width == m.ctl);
}

TEST_CASE("ws091 topbar: the chip travels with the next-snapshot text", "[ws091][bars][topbar]")
{
    const auto wide = planTopBar(measure(1500));
    CHECK_FALSE(wide.chip.empty());
    auto m = measure(1500);
    m.chipW = 0;
    CHECK(planTopBar(m).chip.empty());
    // Con el último snapshot (sin siguiente) no hay «sig.:» ni chip.
    m.nextW = 0;
    const auto last = planTopBar(m);
    CHECK_FALSE(last.showNext);
    CHECK(last.chip.empty());
}

TEST_CASE("ws091 modebar: labels turn into icons all at once, never mixed", "[ws091][bars][modebar][ws114]")
{
    ModeBarMeasure m;
    m.gap = 8;
    m.ctl = 44;
    m.modeLabelled = {96, 118, 92, 112, 114};
    m.paletteW = 44;
    m.settingsW = 44;
    m.counterW = 170;
    m.latencyW = 100;
    bool sawLabels = false, sawIcons = false;
    for (int width = 1400; width >= 400; width -= 5)
    {
        m.width = width;
        const auto plan = planModeBar(m);
        INFO("width=" << width);
        for (int i = 0; i < kModeBarCount; ++i)
            CHECK(plan.mode[static_cast<std::size_t>(i)].width ==
                  (plan.labels ? m.modeLabelled[static_cast<std::size_t>(i)] : m.ctl));
        (plan.labels ? sawLabels : sawIcons) = true;
        // Sin solapes mientras quepa.
        if (plan.fits)
        {
            std::vector<Span> spans(plan.mode.begin(), plan.mode.end());
            spans.push_back(plan.palette);
            spans.push_back(plan.settings);
            if (plan.showLatency)
                spans.push_back(plan.latency);
            if (plan.showCounter)
                spans.push_back(plan.counter);
            for (std::size_t i = 0; i < spans.size(); ++i)
            {
                CHECK(spans[i].x >= 0);
                CHECK(spans[i].right() <= width);
                for (std::size_t j = i + 1; j < spans.size(); ++j)
                    CHECK(disjoint(spans[i], spans[j]));
            }
        }
    }
    CHECK(sawLabels);
    CHECK(sawIcons);
}

TEST_CASE("ws091 modebar: the Free counter goes first, then the latency, and the modes are never clipped",
          "[ws091][bars][modebar][ws114]")
{
    ModeBarMeasure m;
    m.modeLabelled = {96, 118, 92, 112, 114};
    m.counterW = 170;
    m.latencyW = 100;
    m.width = 1400;
    auto plan = planModeBar(m);
    CHECK(plan.labels);
    CHECK(plan.showCounter);
    CHECK(plan.showLatency);
    // Sólo iconos y sin sitio para el contador: se quita el contador, no la latencia.
    m.width = 5 * 44 + 4 * 8 + 2 * 8 + (44 + 8 + 44) + (100 + 16) + 4;
    plan = planModeBar(m);
    CHECK_FALSE(plan.labels);
    CHECK_FALSE(plan.showCounter);
    CHECK(plan.showLatency);
    CHECK(plan.fits);
    // Más estrecho aún: cae también la latencia, pero los cinco modos siguen enteros.
    m.width = 5 * 44 + 4 * 8 + 2 * 8 + (44 + 8 + 44) + 4;
    plan = planModeBar(m);
    CHECK_FALSE(plan.labels);
    CHECK_FALSE(plan.showCounter);
    CHECK_FALSE(plan.showLatency);
    CHECK(plan.latency.empty());
    CHECK(plan.fits);
    for (const auto& span : plan.mode)
        CHECK(span.width == 44);
    // Pro: sin contador en ningún ancho.
    m.counterW = 0;
    m.width = 1400;
    plan = planModeBar(m);
    CHECK_FALSE(plan.showCounter);
    CHECK(plan.counter.empty());
}

TEST_CASE("ws114 modebar: compact forces icons at any width and keeps the same height inputs", "[ws114][bars][modebar]")
{
    ModeBarMeasure m;
    m.modeLabelled = {96, 118, 92, 112, 114};
    m.counterW = 170;
    m.latencyW = 100;
    m.width = 1920;
    CHECK(planModeBar(m).labels);
    m.compact = true;
    const auto plan = planModeBar(m);
    CHECK_FALSE(plan.labels);
    CHECK(plan.showCounter); // sobra sitio: la compacta sólo quita los rótulos
    CHECK(plan.showLatency);
    for (const auto& span : plan.mode)
        CHECK(span.width == m.ctl);
}

TEST_CASE("ws114 modebar: the right group keeps its order, with Settings at the end", "[ws114][bars][modebar]")
{
    ModeBarMeasure m;
    m.modeLabelled = {96, 118, 92, 112, 114};
    m.counterW = 170;
    m.latencyW = 100;
    m.width = 1600;
    const auto plan = planModeBar(m);
    REQUIRE(plan.fits);
    CHECK(plan.mode.back().right() <= plan.counter.x);
    CHECK(plan.counter.right() <= plan.latency.x);
    CHECK(plan.latency.right() <= plan.palette.x);
    CHECK(plan.palette.right() <= plan.settings.x);
    CHECK(plan.settings.right() == m.width);
}
