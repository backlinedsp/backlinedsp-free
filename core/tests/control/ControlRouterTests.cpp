// Tests del router de control y del MIDI learn (WS-018). Sin hardware: se pasan MidiMessage directamente.

#include "backlinedsp/control/ControlRouter.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace backlinedsp;
using Catch::Matchers::WithinAbs;

namespace
{
MidiMessage pc(int channel, int program)
{
    return {MidiKind::ProgramChange, static_cast<std::uint8_t>(channel), static_cast<std::uint8_t>(program), 0};
}
MidiMessage note(int channel, int number, int velocity = 100)
{
    return {MidiKind::Note, static_cast<std::uint8_t>(channel), static_cast<std::uint8_t>(number),
            static_cast<std::uint8_t>(velocity)};
}
MidiMessage cc(int channel, int number, int value)
{
    return {MidiKind::ControlChange, static_cast<std::uint8_t>(channel), static_cast<std::uint8_t>(number),
            static_cast<std::uint8_t>(value)};
}

Binding recall(MidiSource source, std::uint32_t snapshot, std::uint32_t id = 1)
{
    Binding binding;
    binding.id = id;
    binding.source = source;
    binding.action.kind = ControlActionKind::RecallSnapshot;
    binding.action.snapshot = SnapshotId{snapshot};
    return binding;
}

Binding setParam(MidiSource source, float min, float max, bool inverted)
{
    Binding binding;
    binding.id = 2;
    binding.source = source;
    binding.action.kind = ControlActionKind::SetParam;
    binding.action.param = {PluginId{2}, ParamId{1001}};
    binding.action.min = min;
    binding.action.max = max;
    binding.action.inverted = inverted;
    return binding;
}
} // namespace

TEST_CASE("router: Program Change recalls a snapshot", "[control][router]")
{
    ControlRouter router;
    const std::vector<Binding> bindings{recall({MidiSourceKind::ProgramChange, 1, 5, {}}, 3)};
    const auto commands = router.resolve(bindings, pc(1, 5));
    REQUIRE(commands.size() == 1);
    CHECK(commands[0].kind == ControlActionKind::RecallSnapshot);
    CHECK(commands[0].snapshot == SnapshotId{3});
    CHECK(commands[0].binding == 1u);
    CHECK(router.resolve(bindings, pc(1, 6)).empty());
}

TEST_CASE("router: Note On recalls a snapshot and steps move through the list", "[control][router]")
{
    ControlRouter router;
    Binding step;
    step.id = 4;
    step.source = {MidiSourceKind::Note, 10, 37, {}};
    step.action.kind = ControlActionKind::StepSnapshot;
    step.action.step = -1;
    const std::vector<Binding> bindings{recall({MidiSourceKind::Note, 10, 36, {}}, 2), step};

    const auto recalled = router.resolve(bindings, note(10, 36));
    REQUIRE(recalled.size() == 1);
    CHECK(recalled[0].snapshot == SnapshotId{2});
    const auto stepped = router.resolve(bindings, note(10, 37));
    REQUIRE(stepped.size() == 1);
    CHECK(stepped[0].kind == ControlActionKind::StepSnapshot);
    CHECK(stepped[0].step == -1);
}

TEST_CASE("router: CC sets a parameter with range and inversion", "[control][router]")
{
    ControlRouter router;
    const MidiSource source{MidiSourceKind::ControlChange, 0, 7, {}};

    auto normal = router.resolve(std::vector<Binding>{setParam(source, 0.0f, 1.0f, false)}, cc(1, 7, 127));
    REQUIRE(normal.size() == 1);
    CHECK_THAT(normal[0].value, WithinAbs(1.0, 1e-6));
    normal = router.resolve(std::vector<Binding>{setParam(source, 0.0f, 1.0f, false)}, cc(1, 7, 0));
    CHECK_THAT(normal[0].value, WithinAbs(0.0, 1e-6));

    const auto ranged = router.resolve(std::vector<Binding>{setParam(source, 0.2f, 0.6f, false)}, cc(1, 7, 127));
    CHECK_THAT(ranged[0].value, WithinAbs(0.6, 1e-6));
    const auto rangedLow = router.resolve(std::vector<Binding>{setParam(source, 0.2f, 0.6f, false)}, cc(1, 7, 0));
    CHECK_THAT(rangedLow[0].value, WithinAbs(0.2, 1e-6));

    const auto inverted = router.resolve(std::vector<Binding>{setParam(source, 0.0f, 1.0f, true)}, cc(1, 7, 127));
    CHECK_THAT(inverted[0].value, WithinAbs(0.0, 1e-6));
    const auto invertedRanged = router.resolve(std::vector<Binding>{setParam(source, 0.2f, 0.6f, true)}, cc(1, 7, 0));
    CHECK_THAT(invertedRanged[0].value, WithinAbs(0.6, 1e-6));

    const auto half = router.resolve(std::vector<Binding>{setParam(source, 0.0f, 1.0f, false)}, cc(1, 7, 64));
    CHECK_THAT(half[0].value, WithinAbs(64.0 / 127.0, 1e-6));
}

TEST_CASE("router: CC recall fires only when pressed and mute follows the value", "[control][router]")
{
    ControlRouter router;
    const std::vector<Binding> bindings{recall({MidiSourceKind::ControlChange, 1, 20, {}}, 1)};
    CHECK(router.resolve(bindings, cc(1, 20, 127)).size() == 1);
    CHECK(router.resolve(bindings, cc(1, 20, 0)).empty());

    Binding mute;
    mute.id = 5;
    mute.source = {MidiSourceKind::ControlChange, 1, 21, {}};
    mute.action.kind = ControlActionKind::SetMute;
    mute.action.channel = ChannelId{1};
    const std::vector<Binding> muteBindings{mute};
    const auto on = router.resolve(muteBindings, cc(1, 21, 127));
    REQUIRE(on.size() == 1);
    CHECK(on[0].state);
    CHECK_FALSE(on[0].toggle);
    CHECK_FALSE(router.resolve(muteBindings, cc(1, 21, 0))[0].state);

    mute.source = {MidiSourceKind::Note, 1, 21, {}};
    const auto toggled = router.resolve(std::vector<Binding>{mute}, note(1, 21));
    REQUIRE(toggled.size() == 1);
    CHECK(toggled[0].toggle);
}

TEST_CASE("router: bank select followed by Program Change", "[control][router]")
{
    ControlRouter router;
    const std::vector<Binding> bindings{recall({MidiSourceKind::ProgramChange, 1, 5, 129}, 7, 1),
                                        recall({MidiSourceKind::ProgramChange, 1, 5, {}}, 9, 2)};
    // Sin bank select: solo el binding sin banco.
    auto commands = router.resolve(bindings, pc(1, 5));
    REQUIRE(commands.size() == 1);
    CHECK(commands[0].snapshot == SnapshotId{9});

    // CC0 = 1, CC32 = 1 -> banco 1*128 + 1 = 129
    router.resolve(bindings, cc(1, 0, 1));
    router.resolve(bindings, cc(1, 32, 1));
    commands = router.resolve(bindings, pc(1, 5));
    REQUIRE(commands.size() == 1);
    CHECK(commands[0].snapshot == SnapshotId{7}); // el que lleva banco gana

    // Otro canal no hereda el banco.
    commands = router.resolve(bindings, pc(2, 5));
    CHECK(commands.empty());

    // Otro banco: vuelve al binding genérico.
    router.resolve(bindings, cc(1, 32, 2));
    commands = router.resolve(bindings, pc(1, 5));
    REQUIRE(commands.size() == 1);
    CHECK(commands[0].snapshot == SnapshotId{9});
}

TEST_CASE("router: omni matches any channel and a fixed channel only its own", "[control][router]")
{
    ControlRouter router;
    const std::vector<Binding> omni{recall({MidiSourceKind::ProgramChange, 0, 3, {}}, 1)};
    const std::vector<Binding> fixed{recall({MidiSourceKind::ProgramChange, 4, 3, {}}, 1)};
    for (int channel = 1; channel <= 16; ++channel)
    {
        CHECK(router.resolve(omni, pc(channel, 3)).size() == 1);
        CHECK(router.resolve(fixed, pc(channel, 3)).size() == (channel == 4 ? 1u : 0u));
    }
}

TEST_CASE("router: snapshot triggers act as implicit Program Change bindings", "[control][router]")
{
    ControlMap map;
    Snapshot snapshot;
    snapshot.id = SnapshotId{4};
    snapshot.trigger = MidiProgramChange{2, 9};
    Snapshot plain;
    plain.id = SnapshotId{5};
    const std::vector<Snapshot> snapshots{snapshot, plain};
    const auto bindings = effectiveBindings(map, snapshots);
    REQUIRE(bindings.size() == 1);
    CHECK(bindings[0].id == 0u);

    ControlRouter router;
    const auto commands = router.resolve(bindings, pc(2, 9));
    REQUIRE(commands.size() == 1);
    CHECK(commands[0].snapshot == SnapshotId{4});
    CHECK(map.bindings.empty()); // no se duplica en control.bindings
}

TEST_CASE("learn: captures the next message and creates the binding", "[control][learn]")
{
    Learn learn;
    ControlAction action;
    action.kind = ControlActionKind::SetParam;
    action.param = {PluginId{2}, ParamId{1001}};
    const auto start = Learn::Clock::now();

    CHECK_FALSE(learn.onMessage(cc(1, 7, 10)).has_value()); // sin armar no captura
    learn.arm(action, "Threshold", start);
    REQUIRE(learn.armed());

    const auto binding = learn.onMessage(cc(3, 74, 90));
    REQUIRE(binding.has_value());
    CHECK(binding->source == MidiSource{MidiSourceKind::ControlChange, 3, 74, {}});
    CHECK(binding->action == action);
    CHECK(binding->label == "Threshold");
    CHECK_FALSE(learn.armed()); // un solo mensaje por armado
    CHECK_FALSE(learn.onMessage(cc(3, 74, 91)).has_value());
}

TEST_CASE("learn: bank select is kept for the Program Change that follows", "[control][learn]")
{
    Learn learn;
    ControlAction action;
    action.snapshot = SnapshotId{1};
    learn.arm(action, "", Learn::Clock::now());
    CHECK_FALSE(learn.onMessage(cc(1, 0, 1)).has_value());
    CHECK_FALSE(learn.onMessage(cc(1, 32, 1)).has_value());
    REQUIRE(learn.armed());
    const auto binding = learn.onMessage(pc(1, 12));
    REQUIRE(binding.has_value());
    CHECK(binding->source == MidiSource{MidiSourceKind::ProgramChange, 1, 12, 129});
    CHECK(binding->label == "PC 12 canal 1 banco 129");
}

TEST_CASE("learn: cancel and timeout disarm without creating a binding", "[control][learn]")
{
    Learn learn;
    ControlAction action;
    const auto start = Learn::Clock::now();

    learn.arm(action, "", start);
    learn.cancel();
    CHECK_FALSE(learn.armed());
    CHECK_FALSE(learn.onMessage(pc(1, 1)).has_value());

    learn.arm(action, "", start);
    CHECK_FALSE(learn.expire(start + std::chrono::seconds(29)));
    CHECK(learn.armed());
    CHECK(learn.expire(start + Learn::kLearnTimeout));
    CHECK_FALSE(learn.armed());
    CHECK_FALSE(learn.expire(start + std::chrono::seconds(60))); // ya estaba desarmado
    CHECK_FALSE(learn.onMessage(pc(1, 1)).has_value());
}
