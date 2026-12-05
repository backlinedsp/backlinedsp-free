// WS-050 (a): botón de pánico en el control externo y el protocolo. Binding MIDI con ControlActionKind::Panic (Note
// momentáneo con el Note Off, CC por umbral, PC alterna), el learn que no captura un Note Off, el JSON de la acción,
// `panic.set` y `pong.clockMs` en el codec y la política SHOW. Sin hardware: MidiMessage directos. Nombres ASCII.

#include "backlinedsp/control/ControlRouter.h"
#include "backlinedsp/protocol/Codec.h"
#include "engine/ShowMode.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>

using namespace backlinedsp;

namespace
{
MidiMessage msg(MidiKind kind, int channel, int number, int value)
{
    return {kind, static_cast<std::uint8_t>(channel), static_cast<std::uint8_t>(number),
            static_cast<std::uint8_t>(value)};
}

Binding panicBinding(MidiSource source, std::uint32_t id)
{
    Binding binding;
    binding.id = id;
    binding.source = source;
    binding.action.kind = ControlActionKind::Panic;
    binding.label = "Panico";
    return binding;
}
} // namespace

TEST_CASE("ws050 router: panic note is momentary, cc uses the threshold and pc toggles", "[ws050][control][router]")
{
    ControlRouter router;
    const std::vector<Binding> bindings{panicBinding({MidiSourceKind::Note, 1, 40, {}}, 1),
                                        panicBinding({MidiSourceKind::ControlChange, 0, 21, {}}, 2),
                                        panicBinding({MidiSourceKind::ProgramChange, 2, 9, {}}, 3)};

    const auto press = router.resolve(bindings, msg(MidiKind::Note, 1, 40, 90));
    REQUIRE(press.size() == 1);
    CHECK(press[0].kind == ControlActionKind::Panic);
    CHECK(press[0].state);
    CHECK_FALSE(press[0].toggle);
    CHECK(press[0].binding == 1u);
    const auto release = router.resolve(bindings, msg(MidiKind::NoteOff, 1, 40, 0));
    REQUIRE(release.size() == 1);
    CHECK_FALSE(release[0].state);
    CHECK_FALSE(release[0].toggle);
    CHECK(router.resolve(bindings, msg(MidiKind::NoteOff, 1, 41, 0)).empty()); // otra nota

    const auto on = router.resolve(bindings, msg(MidiKind::ControlChange, 5, 21, 64));
    REQUIRE(on.size() == 1);
    CHECK(on[0].state);
    const auto off = router.resolve(bindings, msg(MidiKind::ControlChange, 5, 21, 63));
    REQUIRE(off.size() == 1);
    CHECK_FALSE(off[0].state);

    const auto program = router.resolve(bindings, msg(MidiKind::ProgramChange, 2, 9, 0));
    REQUIRE(program.size() == 1);
    CHECK(program[0].toggle);
}

TEST_CASE("ws050 router: note off does not trigger the other actions", "[ws050][control][router]")
{
    ControlRouter router;
    Binding recall;
    recall.id = 1;
    recall.source = {MidiSourceKind::Note, 1, 36, {}};
    recall.action.kind = ControlActionKind::RecallSnapshot;
    recall.action.snapshot = SnapshotId{2};
    Binding bypass;
    bypass.id = 2;
    bypass.source = {MidiSourceKind::Note, 1, 37, {}};
    bypass.action.kind = ControlActionKind::SetBypass;
    bypass.action.plugin = PluginId{1};
    Binding param;
    param.id = 3;
    param.source = {MidiSourceKind::Note, 0, 38, {}};
    param.action.kind = ControlActionKind::SetParam;
    param.action.param = {PluginId{1}, ParamId{1001}};
    const std::vector<Binding> bindings{recall, bypass, param};
    for (int number : {36, 37, 38})
    {
        INFO("nota " << number);
        CHECK(router.resolve(bindings, msg(MidiKind::Note, 1, number, 100)).size() == 1);
        CHECK(router.resolve(bindings, msg(MidiKind::NoteOff, 1, number, 0)).empty());
    }
}

TEST_CASE("ws050 learn ignores note off and captures the panic action", "[ws050][control][learn]")
{
    Learn learn;
    ControlAction action;
    action.kind = ControlActionKind::Panic;
    learn.arm(action, "Panico", Learn::Clock::now());
    CHECK_FALSE(learn.onMessage(msg(MidiKind::NoteOff, 1, 40, 0)).has_value()); // soltar una tecla: sigue armado
    CHECK(learn.armed());
    const auto binding = learn.onMessage(msg(MidiKind::Note, 1, 40, 100));
    REQUIRE(binding.has_value());
    CHECK(binding->source.kind == MidiSourceKind::Note);
    CHECK(binding->source.number == 40);
    CHECK(binding->action.kind == ControlActionKind::Panic);
    CHECK(binding->label == "Panico");
    CHECK_FALSE(learn.armed());
}

TEST_CASE("ws050 codec: panic.set, panic bindings and pong clockMs round-trip", "[ws050][protocol][codec]")
{
    ErrorInfo error;
    for (bool on : {true, false})
    {
        const auto text = serialize(ClientMessage{CommandEnvelope{7, PanicSet{on}}});
        CHECK(text.find(R"("type":"panic.set")") != std::string::npos);
        const auto parsed = parseClientMessage(text, error);
        REQUIRE(parsed.has_value());
        const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
        REQUIRE(envelope != nullptr);
        const auto* panic = std::get_if<PanicSet>(&envelope->command);
        REQUIRE(panic != nullptr);
        CHECK(panic->on == on);
    }
    CHECK_FALSE(parseClientMessage(R"({"type":"panic.set","id":3,"data":{}})", error).has_value()); // falta "on"

    ControlBindingAdd add;
    add.source = *parseMidiSource("note:1:40");
    add.action.kind = ControlActionKind::Panic;
    add.label = "Panico";
    const auto text = serialize(ClientMessage{CommandEnvelope{8, add}});
    CHECK(text.find(R"("action":{"kind":"panic"})") != std::string::npos);
    const auto parsed = parseClientMessage(text, error);
    REQUIRE(parsed.has_value());
    const auto* back = std::get_if<ControlBindingAdd>(&std::get<CommandEnvelope>(*parsed).command);
    REQUIRE(back != nullptr);
    CHECK(back->action == add.action);
    CHECK(serialize(*parsed) == text);

    const auto pong = serialize(ServerMessage{Pong{3, 4, 5, 123456}});
    const auto pongBack = parseServerMessage(pong, error);
    REQUIRE(pongBack.has_value());
    CHECK(std::get<Pong>(*pongBack).clockMs == 123456u);
    const auto old = parseServerMessage(R"({"type":"pong","data":{"seq":1,"revision":2,"audioBlocks":3}})", error);
    REQUIRE(old.has_value());
    CHECK(std::get<Pong>(*old).clockMs == 0u); // un motor anterior: sin reloj
}

TEST_CASE("ws050 show mode never locks panic.set", "[ws050][show]")
{
    CHECK_FALSE(isLockedByShowMode(PanicSet{true}));
    CHECK_FALSE(isLockedByShowMode(PanicSet{false}));
    ControlAction action;
    action.kind = ControlActionKind::Panic;
    CHECK(isLockedByShowMode(ControlLearnStart{action, ""})); // aprender sigue bloqueado durante un show
}
