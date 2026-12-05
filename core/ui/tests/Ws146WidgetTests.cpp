// WS-146: Rack Táctil en una fila (o con desplazamiento horizontal y salida fija) y pozo de salida alineado. Widgets
// JUCE sin ventana sobre MockEngine: sin escritorio real, sin dispositivos y sin entrada simulada. Nombres de TEST_CASE
// sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/RackGrid.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> makeEngine(const std::vector<std::size_t>& keep = {0, 2, 1, 2, 0})
{
    auto limits = kReferenceLimits;
    limits.pluginInstances = EditionLimits::kUnlimited;
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Stress, limits, engine, error));
    for (std::size_t c = 0; c < keep.size(); ++c)
    {
        const auto slots = engine->state().channels.at(c).slots;
        for (std::size_t i = keep[c]; i < slots.size(); ++i)
            (void)engine->removePlugin(slots[i].id);
    }
    return engine;
}

int travel(ChannelColumn& c)
{
    return static_cast<int>(c.fader().trackBounds().getHeight()); // lo que se ve recorrer; igual que en la captura
}

/// Problemas de solape o de salida de la tira; vacío si todo bien.
std::string audit(ChannelColumn& c)
{
    std::vector<std::pair<std::string, juce::Rectangle<int>>> parts;
    if (c.cards().isVisible())
        parts.emplace_back("tarjetas", c.cards().getBounds());
    if (c.addZone().isVisible())
        parts.emplace_back("anadir", c.addZone().getBounds());
    if (c.sendsRow().isVisible())
        parts.emplace_back("envios", c.sendsRow().getBounds());
    parts.emplace_back("in", c.inMeter().getBounds());
    parts.emplace_back("out", c.outMeter().getBounds());
    parts.emplace_back("fader", c.fader().getBounds());
    parts.emplace_back("mute", c.muteToggle().getBounds());
    parts.emplace_back("solo", c.soloToggle().getBounds());
    parts.emplace_back("bypass", c.bypassToggle().getBounds());
    std::string problems;
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        if (!c.getLocalBounds().contains(parts[i].second))
            problems += parts[i].first + " fuera de la tira\n";
        for (std::size_t j = i + 1; j < parts.size(); ++j)
            if (!parts[i].second.getIntersection(parts[j].second).isEmpty())
                problems += parts[i].first + " solapa con " + parts[j].first + "\n";
    }
    return problems;
}

} // namespace

TEST_CASE("ws146 widget: touch 1366x768 puts five strips and the output in one row with a tall fader",
          "[ws146][widget][rack]")
{
    JuceFixture juceFixture;
    for (const auto& keep : {std::vector<std::size_t>{0, 2, 1, 2, 0}, std::vector<std::size_t>{0, 0, 0, 0, 0},
                             std::vector<std::size_t>{2, 2, 2, 2, 2}})
    {
        auto engine = makeEngine(keep);
        RackView view(*engine, {Density::Touch, ThemeMode::Dark, false});
        view.setPluginLibrary(engine.get(), {});
        view.setSize(1366, 768);
        REQUIRE(view.columnCount() >= 5);
        CHECK(view.grid().rows == 1);
        CHECK_FALSE(view.scrollsVertically());
        CHECK_FALSE(view.scrollsHorizontally());
        const int y0 = view.column(0)->getY();
        for (int i = 0; i < view.columnCount(); ++i)
        {
            auto& c = *view.column(i);
            INFO("columna " << i + 1 << " con " << c.view().slots.size() << " plugins");
            CHECK(c.getY() == y0);
            CHECK(c.getWidth() >= touchStripMinWidth(c.metrics()));
            CHECK(travel(c) >= 150);
            CHECK(audit(c).empty());
            // M / S / B: objetivo tactil completo
            for (auto* t : {&c.muteToggle(), &c.soloToggle(), &c.bypassToggle()})
            {
                CHECK(t->getWidth() >= 56);
                CHECK(t->getHeight() >= 56);
            }
            CHECK(c.fader().getWidth() >= 56);
        }
        // La salida va a la derecha de la ultima tira, en la misma fila, dentro del contenido
        auto& out = view.outputSection();
        CHECK(out.getY() == y0);
        CHECK(out.getX() >= view.column(view.columnCount() - 1)->getRight());
    }
}

TEST_CASE("ws146 widget: touch strips never cut a text or a control in half", "[ws146][widget][rack]")
{
    JuceFixture juceFixture;
    auto engine = makeEngine({0, 2, 1, 2, 0});
    for (const int width : {1366, 1024})
    {
        RackView view(*engine, {Density::Touch, ThemeMode::Dark, false});
        view.setPluginLibrary(engine.get(), {});
        view.setSize(width, 768);
        for (int i = 0; i < view.columnCount(); ++i)
            for (auto* child : view.column(i)->getChildren())
                if (auto* d = dynamic_cast<DesignComponent*>(child);
                    d != nullptr && d->isVisible() && d->getWidth() > 0)
                {
                    INFO(width << " columna " << i + 1 << " " << child->getTitle().toStdString());
                    CHECK(d->contentFits()); // el texto o la lectura del control cabe entero
                }
    }
}

TEST_CASE("ws146 widget: touch 1024 scrolls one row horizontally with the output fixed", "[ws146][widget][rack]")
{
    JuceFixture juceFixture;
    auto engine = makeEngine({0, 2, 1, 2, 0});
    RackView view(*engine, {Density::Touch, ThemeMode::Dark, false});
    view.setPluginLibrary(engine.get(), {});
    view.setSize(1024, 768);
    REQUIRE(view.columnCount() >= 5);
    CHECK(view.scrollsHorizontally());
    CHECK(view.grid().rows == 1);
    CHECK_FALSE(view.scrollsVertically());
    auto& viewport = view.rackViewport();
    // El contenido es mas ancho que el viewport y la salida queda fuera de el, a su derecha, sin tapar tiras
    CHECK(viewport.getViewedComponent()->getWidth() > viewport.getMaximumVisibleWidth());
    CHECK(viewport.getRight() <= view.outputSection().getX());
    CHECK(view.outputSection().getParentComponent() == &view);
    CHECK(view.outputSection().getRight() <= view.getWidth());
    CHECK(view.outputSection().getBottom() <= view.getHeight());
    const int y0 = view.column(0)->getY();
    for (int i = 0; i < view.columnCount(); ++i)
    {
        auto& c = *view.column(i);
        INFO("columna " << i + 1);
        CHECK(c.getY() == y0);
        CHECK(travel(c) >= 150);
        CHECK(audit(c).empty());
        CHECK(c.getWidth() >= touchStripMinWidth(c.metrics()));
    }
    // Se puede desplazar hasta la ultima tira (arrastre o rueda lo hacen por el viewport) y la salida no se mueve
    const int outX = view.outputSection().getX();
    const int maxX = viewport.getViewedComponent()->getWidth() - viewport.getMaximumVisibleWidth();
    viewport.setViewPosition(maxX, 0);
    CHECK(viewport.getViewPositionX() == maxX);
    CHECK(view.outputSection().getX() == outX);
    auto& last = *view.column(view.columnCount() - 1);
    CHECK(viewport.getLocalPoint(viewport.getViewedComponent(), last.getBounds().getBottomRight()).getX() <=
          viewport.getMaximumVisibleWidth());
    // La rueda vertical del ratón no queda muerta: sin desplazamiento vertical mueve en horizontal.
    viewport.setViewPosition(0, 0);
    juce::MouseWheelDetails wheel{0.0f, -0.5f, false, false, false};
    const auto where = juce::Point<float>(100.0f, 100.0f);
    const auto event = juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), where, juce::ModifierKeys(),
                                        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &viewport, &viewport,
                                        juce::Time::getCurrentTime(), where, juce::Time::getCurrentTime(), 1, false);
    viewport.mouseWheelMove(event, wheel);
    CHECK(viewport.getViewPositionX() > 0);
    CHECK(viewport.getViewPositionY() == 0);
    // Volver a una densidad Normal quita el desplazamiento y devuelve la salida al contenido
    view.setDensity(Density::Normal);
    CHECK_FALSE(view.scrollsHorizontally());
    CHECK(view.outputSection().getParentComponent() != &view);
}

TEST_CASE("ws146 widget: normal keeps the WS-143 layout at 1366 and 1024", "[ws146][widget][rack]")
{
    JuceFixture juceFixture;
    auto engine = makeEngine({0, 2, 5, 5, 5});
    {
        RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
        view.setPluginLibrary(engine.get(), {});
        view.setSize(1366, 768);
        CHECK(view.grid().rows == 1);
        CHECK_FALSE(view.scrollsHorizontally());
        CHECK(view.column(0)->getWidth() >= 200);
    }
    {
        RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
        view.setPluginLibrary(engine.get(), {});
        view.setSize(1024, 768);
        CHECK(view.grid().rows == 2);
        CHECK_FALSE(view.scrollsHorizontally());
        // WS-205: la fila mínima lleva ahora el pie con la ruta (48 px): a 1024x768 las dos filas ya no caben sin
        // desplazar en vertical; con 820 de alto, sí.
        CHECK(view.scrollsVertically());
        view.setSize(1024, 820);
        CHECK(view.grid().rows == 2);
        CHECK_FALSE(view.scrollsHorizontally());
        CHECK_FALSE(view.scrollsVertically());
    }
}

TEST_CASE("ws146 widget: the output well starts and ends where the strip meter wells do", "[ws146][widget][rack]")
{
    JuceFixture juceFixture;
    for (const auto& keep : {std::vector<std::size_t>{0, 2, 1, 2, 0}, std::vector<std::size_t>{0, 2, 5, 5, 5}})
        for (const Density d : {Density::Normal, Density::Touch})
            for (const int width : {1366, 1920, 1024})
            {
                auto engine = makeEngine(keep);
                RackView view(*engine, {d, ThemeMode::Dark, false});
                view.setPluginLibrary(engine.get(), {});
                view.setSize(width, 768);
                REQUIRE(view.outputSection().meter(0) != nullptr);
                // La fila de la salida es la de la ultima tira (con desplazamiento, la unica)
                auto& strip = *view.column(view.columnCount() - 1);
                auto* host = view.outputSection().getParentComponent(); // contenido o la propia vista
                INFO("densidad " << static_cast<int>(d) << " " << width);
                for (int k = 0; k < view.outputSection().meterCount(); ++k)
                {
                    auto& om = *view.outputSection().meter(k);
                    // todo en coordenadas del padre de la salida: la tira esta en el contenido
                    const int stripWellTop =
                        strip.getY() + strip.outMeter().getY() + strip.outMeter().wellBounds().getY();
                    const int stripWellBottom =
                        strip.getY() + strip.outMeter().getY() + strip.outMeter().wellBounds().getBottom();
                    // en los dos casos el origen y de la salida coincide con el de la fila (mismo y de las tiras)
                    const int outWellTop = view.outputSection().getY() + om.getY() + om.wellBounds().getY();
                    const int outWellBottom = view.outputSection().getY() + om.getY() + om.wellBounds().getBottom();
                    const int offset = (host == &view) ? view.rackViewport().getY() : 0;
                    CHECK(outWellTop - offset == stripWellTop);
                    CHECK(outWellBottom - offset == stripWellBottom);
                }
            }
}

TEST_CASE("ws146 widget: ChannelColumn minWidth keeps the density minimum (touch 220, normal 200)",
          "[ws146][widget][rack]")
{
    JuceFixture juceFixture;
    // `minWidth` es el mínimo de siempre (lo usa RackDemo); el Rack Táctil baja a `touchStripMinWidth` sólo por la
    // regla de RackGrid. Se conserva la comprobación que `RackWidgetTests` hacía antes de adaptarse.
    CHECK(ChannelColumn::minWidth(Density::Touch) == layoutFor(Density::Touch, currentTextScale()).stripMinWidth);
    CHECK(ChannelColumn::minWidth(Density::Touch) == 220);
    CHECK(ChannelColumn::minWidth(Density::Normal) == 200);
    CHECK(touchStripMinWidth(layoutFor(Density::Touch, currentTextScale())) < ChannelColumn::minWidth(Density::Touch));
    // Con 1920 px (todas las tiras caben a 220 px) no hay tira por debajo de `minWidth`.
    auto engine = makeEngine();
    RackView view(*engine, {Density::Touch, ThemeMode::Dark, false});
    view.setPluginLibrary(engine.get(), {});
    view.setSize(1920, 768);
    for (int i = 0; i < view.columnCount(); ++i)
        CHECK(view.column(i)->getWidth() >= ChannelColumn::minWidth(Density::Touch));
}
