// WS-143: reparto vertical del Rack (fader con más recorrido, sin hueco muerto) y tarjeta vacía de Directo. Widgets
// JUCE sin ventana sobre MockEngine: sin escritorio real, sin dispositivos y sin entrada simulada. Nombres de TEST_CASE
// sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ColumnLayout.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/StripLayout.h"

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

/// Escenario Stress (5 plugins por canal) con límites sin tope, recortado: canal 1 = 0 plugins, canal 2 = 2, el
/// resto 5.
std::unique_ptr<MockEngine> makeEngine(const std::vector<std::size_t>& keep = {0, 2, 5, 5, 5})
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

int lastBottom(ChannelColumn& c)
{
    int bottom = c.cards().getBottom();
    if (c.addZone().isVisible())
        bottom = std::max(bottom, c.addZone().getBottom());
    if (c.sendsRow().isVisible())
        bottom = std::max(bottom, c.sendsRow().getBottom());
    return bottom;
}

/// Problemas de solape o de salida de la tira entre las piezas visibles; vacío si todo bien.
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

TEST_CASE("ws143 widget: every strip of a row shares the same fader and meters rects", "[ws143][widget][rack]")
{
    JuceFixture juceFixture;
    for (const auto& keep : {std::vector<std::size_t>{0, 2, 5, 5, 5}, std::vector<std::size_t>{0, 2, 1, 2, 0},
                             std::vector<std::size_t>{0, 0, 0, 0, 0}})
        for (const Density d : {Density::Normal, Density::Touch})
            for (const int width : {1366, 1024, 1920})
            {
                auto engine = makeEngine(keep);
                RackView view(*engine, {d, ThemeMode::Dark, false});
                view.setPluginLibrary(engine.get(), {});
                view.setSize(width, 768);
                REQUIRE(view.columnCount() >= 5);
                for (int i = 0; i < view.columnCount(); ++i)
                    for (int j = i + 1; j < view.columnCount(); ++j)
                    {
                        auto& a = *view.column(i);
                        auto& b = *view.column(j);
                        if (a.getY() != b.getY())
                            continue; // otra fila
                        INFO("densidad " << static_cast<int>(d) << " " << width << " columnas " << i + 1 << " y "
                                         << j + 1);
                        CHECK(a.fader().getY() == b.fader().getY());
                        CHECK(a.fader().getHeight() == b.fader().getHeight());
                        CHECK(a.inMeter().getY() == b.inMeter().getY());
                        CHECK(a.outMeter().getY() == b.outMeter().getY());
                        CHECK(a.outMeter().getHeight() == b.outMeter().getHeight());
                        CHECK(a.bypassToggle().getY() == b.bypassToggle().getY());
                    }
            }
}

TEST_CASE("ws143 widget: Normal 1366x768 fader is at least 45 percent of the strip when the fullest strip has 0 or 2",
          "[ws143][widget][rack]")
{
    JuceFixture juceFixture;
    for (const auto& keep : {std::vector<std::size_t>{0, 2, 1, 2, 0}, std::vector<std::size_t>{0, 0, 0, 0, 0}})
    {
        auto engine = makeEngine(keep);
        RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
        view.setPluginLibrary(engine.get(), {});
        view.setSize(1366, 768);
        REQUIRE(view.columnCount() >= 5);
        int fullest = 0;
        for (int i = 0; i < view.columnCount(); ++i)
            if (view.column(i)->view().active)
                fullest = std::max(fullest, static_cast<int>(view.column(i)->view().slots.size()));
        for (int i = 0; i < view.columnCount(); ++i)
        {
            auto& c = *view.column(i);
            INFO("columna " << i + 1 << " con " << c.view().slots.size() << " plugins; la mas llena tiene " << fullest);
            // WS-180 (b): el módulo de plugin mide 64 px (antes 56): con 2 plugins la lista come 2 x 8 = 16 px más y el
            // fader pasa de 350 px (55,4 %) a 334 px (52,8 %) de la tira de 632 px. Conservar el 55 % exigiría quitar
            // esos 16 px de huecos de `ChannelColumn` (parte c); los 3 módulos a 1366x768 se conservan. La parte c debe
            // devolverlo a 55 %.
            // WS-205: el pie con la ruta (48 px) sale del sobrante que iba al fader: 334 -> 286 px (45,3 %) de la tira
            // de 632 px. Si el pie crece, este umbral lo dice.
            CHECK(c.fader().getHeight() * 100 >= 45 * c.getHeight());
            CHECK(audit(c).empty());
            // El hueco bajo la lista sólo se exige a la tira más llena de la fila.
            if (c.view().active && static_cast<int>(c.view().slots.size()) == fullest)
                CHECK(c.outMeter().getY() - lastBottom(c) <= 60);
        }
    }
}

TEST_CASE("ws143 widget: with 5 plugins the fader keeps 120 px of travel and nothing overlaps", "[ws143][widget][rack]")
{
    JuceFixture juceFixture;
    auto engine = makeEngine();
    for (const Density d : {Density::Normal, Density::Touch})
        for (const int width : {1366, 1920})
        {
            RackView view(*engine, {d, ThemeMode::Dark, false});
            view.setPluginLibrary(engine.get(), {});
            view.setSize(width, 768);
            for (int i = 0; i < view.columnCount(); ++i)
            {
                auto& c = *view.column(i);
                INFO("densidad " << static_cast<int>(d) << " " << width << " columna " << i + 1);
                CHECK(audit(c).empty());
                if (c.view().slots.size() == 5)
                {
                    const int travel = c.fader().getHeight() - c.metrics().valueLine;
                    CHECK(travel >= 120);
                }
            }
        }
}

TEST_CASE("ws143 widget: the strips end where they ended and the fullest one sets the row", "[ws143][widget][rack]")
{
    JuceFixture juceFixture;
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setPluginLibrary(engine.get(), {});
    view.setSize(1366, 768);
    // M / S / B y medidores acaban en el mismo sitio con 0, 2 o 5 plugins.
    for (int i = 1; i < view.columnCount(); ++i)
    {
        CHECK(view.column(i)->bypassToggle().getBottom() == view.column(0)->bypassToggle().getBottom());
        CHECK(view.column(i)->outMeter().getBottom() == view.column(0)->outMeter().getBottom());
    }
    // La tira con 5 plugins marca la fila: sin hueco; las de 0 y 2 dejan hueco entre su lista y la zona común.
    CHECK(view.column(2)->outMeter().getY() - lastBottom(*view.column(2)) <= 60);
    CHECK(view.column(0)->outMeter().getY() - lastBottom(*view.column(0)) > 60);
    CHECK(view.column(1)->outMeter().getY() - lastBottom(*view.column(1)) > 60);
    // La salida alinea sus medidores con los de las tiras de su fila.
    CHECK(view.outputSection().meter(0) != nullptr);
    CHECK(view.outputSection().getY() + view.outputSection().meter(0)->getY() ==
          view.column(0)->getY() + view.column(0)->outMeter().getY());
}
