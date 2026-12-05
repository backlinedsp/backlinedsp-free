// WS-076: mover y copiar llegan al motor real (EngineImpl con audio simulado, en el propio proceso) y el estado cambia;
// deshacer con la lógica de DragLogic devuelve el rack a como estaba. Sin hardware, sin ventanas y sin entrada del
// sistema. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "Ws060aSupport.h"
#include "backlinedsp/ui/rack/DragLogic.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws060a;

namespace
{
std::vector<PluginId> chain(const RackState& st, ChannelId channel)
{
    std::vector<PluginId> out;
    for (const auto& c : st.channels)
        if (c.id == channel)
            for (const auto& s : c.slots)
                out.push_back(s.id);
    return out;
}
} // namespace

TEST_CASE("ws076 sim: a move reaches the real engine and undo puts the plugin back", "[ws076][protocol]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    const auto ch1 = ChannelId{1};
    const auto ch2 = ChannelId{2};
    const auto original = chain(rig.source.state(), ch1);
    REQUIRE(original.size() >= 2);
    const auto moved = original.front();
    const auto ch2Before = chain(rig.source.state(), ch2);

    // Lo que hace soltar la tarjeta en el hueco 0 de la tira 2.
    RackUndo undo;
    undo.kind = UndoKind::Move;
    undo.plugin = moved;
    undo.channel = ch1;
    undo.index = 0;
    REQUIRE(rig.source.movePlugin(moved, ch2, 0) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return chain(rig.source.state(), ch2).size() == ch2Before.size() + 1; }));
    CHECK(chain(rig.source.state(), ch2).front() == moved);
    CHECK(chain(rig.source.state(), ch1).size() == original.size() - 1);

    const auto plan = planUndo(rig.source.state(), undo);
    REQUIRE(plan.possible);
    REQUIRE(rig.source.movePlugin(plan.plugin, plan.channel, plan.gap) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return chain(rig.source.state(), ch1) == original; }));
    CHECK(chain(rig.source.state(), ch2) == ch2Before);
}

TEST_CASE("ws076 sim: a copy reaches the real engine and undo removes only the copy", "[ws076][protocol]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    const auto ch1 = ChannelId{1};
    const auto ch3 = ChannelId{3};
    const auto original = chain(rig.source.state(), ch1);
    REQUIRE_FALSE(original.empty());
    const auto ch3Before = chain(rig.source.state(), ch3);

    RackUndo undo;
    undo.kind = UndoKind::Copy;
    undo.channel = ch3;
    undo.before = allPluginIds(rig.source.state());
    REQUIRE(rig.source.copyPlugin(original.front(), ch3, 0) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return chain(rig.source.state(), ch3).size() == ch3Before.size() + 1; }));
    CHECK(chain(rig.source.state(), ch1) == original); // el original sigue
    const auto plan = planUndo(rig.source.state(), undo);
    REQUIRE(plan.possible);
    CHECK(plan.plugin != original.front());
    REQUIRE(rig.source.removePlugin(plan.plugin) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return chain(rig.source.state(), ch3) == ch3Before; }));
    CHECK(chain(rig.source.state(), ch1) == original);
}

TEST_CASE("ws076 sim: SHOW in the real engine refuses move and copy", "[ws076][protocol]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    const auto plugin = chain(rig.source.state(), ChannelId{1}).front();
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    CHECK(rig.source.movePlugin(plugin, ChannelId{2}, 0) == CommandResult::Locked);
    CHECK(rig.source.copyPlugin(plugin, ChannelId{2}, 0) == CommandResult::Locked);
    CHECK_FALSE(planKeyboardMove(rig.source.state(), plugin, MoveDir::NextStrip).valid);
}
