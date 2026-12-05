// WS-075: el Rack v2 contra el motor real en proceso (audio simulado, plugin de prueba): el fader y el mute de una tira
// llegan al motor, la tarjeta enseña el plugin real, el mini-panel manda param.set y la sección de salida recibe los
// medidores `out`. Sin ventanas (el editor no se abre), sin dispositivos reales y sin entrada simulada. Nombres de
// TEST_CASE sólo ASCII (ctest en Windows).

#include "Ws032bSupport.h"
#include "backlinedsp/ui/RackView.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws032b;

namespace
{
/// La tira que contiene ese plugin (nullptr si aún no llegó).
ChannelColumn* columnWith(RackView& view, PluginId plugin)
{
    for (int i = 0; i < view.columnCount(); ++i)
        if (view.column(i)->containsPlugin(plugin))
            return view.column(i);
    return nullptr;
}
} // namespace

TEST_CASE("ws075 real: the fader and the mute of a strip reach the real engine", "[ws075][real]")
{
    EditorRig rig;
    RackView view(rig.source, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 800);
    REQUIRE(view.columnCount() >= 1);
    auto& column = *view.column(0);
    const auto channel = column.channelId();
    const auto gainOf = [&]
    {
        for (const auto& c : rig.source.state().channels)
            if (c.id == channel)
                return c.gainDb;
        return 99.0f;
    };
    const auto muteOf = [&]
    {
        for (const auto& c : rig.source.state().channels)
            if (c.id == channel)
                return c.mute;
        return false;
    };

    column.fader().setValueDb(-6.0f, true); // lo que hace arrastrar el tirador
    REQUIRE(rig.waitFor([&] { return std::abs(gainOf() + 6.0f) < 0.05f; }));
    CHECK(std::abs(column.fader().valueDb() + 6.0f) < 0.05f);

    column.muteToggle().toggle();
    REQUIRE(rig.waitFor([&] { return muteOf(); }));
    CHECK(column.muteToggle().isActive());
    column.muteToggle().toggle();
    REQUIRE(rig.waitFor([&] { return !muteOf(); }));
    CHECK_FALSE(column.muteToggle().isActive());

    column.soloToggle().toggle();
    REQUIRE(rig.waitFor(
        [&]
        {
            for (const auto& c : rig.source.state().channels)
                if (c.id == channel)
                    return c.solo;
            return false;
        }));
    CHECK(column.soloToggle().isActive());
}

TEST_CASE("ws075 real: the card shows the real plugin and the mini-panel sends param.set", "[ws075][real][cards]")
{
    ProbeExtraParams extra;
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).params.size() >= 4; }));

    RackView view(rig.source, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1920, 1000);
    ChannelColumn* column = nullptr;
    REQUIRE(rig.waitFor(
        [&]
        {
            column = columnWith(view, id);
            return column != nullptr && column->cards().cardFor(id) != nullptr;
        }));
    auto* card = column->cards().cardFor(id);
    CHECK(card->isVisible());
    CHECK(card->model().name == kEditorPlugin);
    CHECK(card->model().format == "VST3");
    CHECK_FALSE(column->slotBounds(id).isEmpty());

    CHECK(view.runAction("card:" + toString(id)) == "abierto");
    auto* panel = column->cards().panel();
    REQUIRE(panel != nullptr);
    REQUIRE(panel->paramCount() >= 2);
    const auto param = panel->shownIds().front();
    const auto valueOf = [&]
    {
        for (const auto& p : rig.source.pluginDetail(id).params)
            if (p.id == param)
                return p.value;
        return -1.0f;
    };
    const float before = valueOf();
    const float target = before > 0.5f ? 0.15f : 0.85f;
    panel->bar(0).onNormChanged(target);
    REQUIRE(rig.waitFor([&] { return std::abs(valueOf() - target) < 0.01f; }));
    // La tira sigue entera (sin solapes) con el panel abierto sobre datos reales.
    CHECK(column->getLocalBounds().contains(column->cards().getBounds()));
    CHECK(column->cards().getBottom() <= column->fader().getY());
}

TEST_CASE("ws075 real: the output meters of the engine reach the output section", "[ws075][real][output]")
{
    EditorRig rig;
    RackView view(rig.source, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 800);
    auto& out = view.outputSection();
    REQUIRE(out.meterCount() >= 1);
    CHECK(out.outputs() == usedOutputs(rig.source.state()));
    // El motor publica el punto `out` (la fuente se suscribe a el): una lista por salida fisica, sin inventar ninguna.
    REQUIRE(rig.waitFor([&] { return !rig.source.outputMeters().empty(); }));
    const auto levels = rig.source.outputMeters();
    for (const auto& l : levels)
    {
        CHECK(l.peakDb >= kMinDb);
        CHECK(l.peakDb <= kMaxDb);
    }
    out.setLevels(levels, 1000);
    CHECK(out.meter(0)->levels().peakDb == (levels.empty() ? kMinDb : levels.front().peakDb));
    // Un toque en la seccion abre I/O.
    CHECK(view.runAction("output") == "ok");
    CHECK(view.ioVisible());
}
