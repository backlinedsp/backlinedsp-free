// WS-050 (b): lógica pura del botón de pánico (sin JUCE): tiempo activo, textos, puerta de doble pulsación del atajo,
// política del modo SHOW, entrada de la paleta, fila de Ajustes y motor simulado. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"
#include "backlinedsp/ui/rack/PanicLogic.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>

using namespace backlinedsp;
using namespace backlinedsp::ui;

TEST_CASE("ws050b logic: elapsed time adds the pong clock and the local time since the pong", "[ws050b][logic]")
{
    PanicInfo p;
    CHECK(panicElapsedMs(p, 10'000) == -1); // apagado
    p.on = true;
    CHECK(panicElapsedMs(p, 10'000) == -1); // sin `since`
    p.sinceMs = 1'000;
    CHECK(panicElapsedMs(p, 10'000) == -1); // sin reloj en el pong
    p.clockMs = 6'000;
    p.clockLocalMs = 50'000;
    CHECK(panicElapsedMs(p, 50'000) == 5'000);
    CHECK(panicElapsedMs(p, 52'500) == 7'500);
    CHECK(panicElapsedMs(p, 40'000) == 5'000); // un reloj local hacia atrás no resta
    p.sinceMs = 9'000;                         // `since` posterior al pong: nunca negativo
    CHECK(panicElapsedMs(p, 50'000) == 0);
}

TEST_CASE("ws050b logic: duration and status texts", "[ws050b][logic]")
{
    CHECK(formatPanicDuration(0) == "0 s");
    CHECK(formatPanicDuration(12'900) == "12 s");
    CHECK(formatPanicDuration(65'000) == "1 min 05 s");
    CHECK(formatPanicDuration(3'720'000) == "1 h 02 min");

    PanicInfo off;
    CHECK(panicStatusText(off, 0).empty());
    CHECK(panicButtonText(off, 0) == "PÁNICO");
    PanicInfo on;
    on.on = true;
    CHECK(panicStatusText(on, 0) == "activo"); // sin reloj: no se inventa el tiempo
    on.sinceMs = 1'000;
    on.clockMs = 13'000;
    on.clockLocalMs = 100;
    CHECK(panicStatusText(on, 100) == "activo · 12 s");
    CHECK(panicButtonText(on, 100) == "PÁNICO\nactivo · 12 s");
    CHECK(panicAccessibleName(on, 100) == "Botón de pánico, activo desde hace 12 s");
    CHECK(panicAccessibleName(off, 0) == "Botón de pánico, desactivado");
}

TEST_CASE("ws050b logic: the key gate turns on with one press and off with two", "[ws050b][logic]")
{
    PanicKeyGate gate;
    CHECK(gate.press(false, 1'000) == PanicKeyGate::Outcome::TurnOn);
    CHECK(gate.press(true, 2'000) == PanicKeyGate::Outcome::Arm);
    CHECK(gate.armed(2'500));
    CHECK(gate.press(true, 2'000 + PanicKeyGate::kWindowMs) == PanicKeyGate::Outcome::TurnOff);
    CHECK_FALSE(gate.armed(2'600));

    // La segunda pulsación tarde vuelve a armar en vez de apagar.
    CHECK(gate.press(true, 10'000) == PanicKeyGate::Outcome::Arm);
    CHECK(gate.press(true, 10'000 + PanicKeyGate::kWindowMs + 1) == PanicKeyGate::Outcome::Arm);
    gate.reset();
    CHECK_FALSE(gate.armed(10'001));
}

TEST_CASE("ws050b logic: SHOW mode never locks the panic but locks learning its MIDI", "[ws050b][logic][show]")
{
    for (const bool show : {false, true})
        CHECK(ShowModePolicy{show}.isAllowed(RackCommand::SetPanic));
    CHECK_FALSE(isLockedByShowMode(RackCommand::SetPanic));
    CHECK_FALSE(ShowModePolicy{true}.isAllowed(RackCommand::MidiLearn));
    CHECK_FALSE(ShowModePolicy{true}.isAllowed(RackCommand::RemoveBinding));
    CHECK(panicLearnLockText(false).empty());
    CHECK_FALSE(panicLearnLockText(true).empty());
}

TEST_CASE("ws050b logic: Ctrl+Space resolves to the panic in every context but a disconnected engine",
          "[ws050b][logic][keyboard]")
{
    const KeyMap map = KeyMap::defaults();
    const KeyChord chord{Key::Space, true, false, false};
    KeyContext context;
    auto r = map.resolve(chord, context);
    CHECK(r.action == KeyAction::Panic);
    CHECK(r.run());

    context.showMode = true;
    CHECK(map.resolve(chord, context).run());
    context.textFocus = true;
    CHECK(map.resolve(chord, context).run());
    // Un espacio solo (sin Ctrl) es de quien escribe, no del pánico.
    CHECK(map.resolve(KeyChord{Key::Space, false, false, false}, context).action == KeyAction::None);

    context.connected = false;
    r = map.resolve(chord, context);
    CHECK(r.action == KeyAction::Panic);
    CHECK(r.blocked == KeyBlock::Disconnected);
    CHECK_FALSE(r.run());
}

TEST_CASE("ws050b logic: the palette offers the panic on, off and in SHOW but not without a link",
          "[ws050b][logic][palette]")
{
    RackState state;
    const KeyMap keys = KeyMap::defaults();
    const auto has = [](const std::vector<PaletteCommand>& commands, PaletteAction action)
    {
        return std::any_of(commands.begin(), commands.end(),
                           [&](const PaletteCommand& c) { return c.action == action; });
    };

    auto commands = buildPaletteCommands(state, true, keys);
    CHECK(has(commands, PaletteAction::PanicOn));
    CHECK_FALSE(has(commands, PaletteAction::PanicOff));
    const auto it = std::find_if(commands.begin(), commands.end(),
                                 [](const PaletteCommand& c) { return c.action == PaletteAction::PanicOn; });
    REQUIRE(it != commands.end());
    CHECK(it->hint == "Ctrl+Espacio");

    state.panic.on = true;
    commands = buildPaletteCommands(state, true, keys);
    CHECK(has(commands, PaletteAction::PanicOff));
    CHECK_FALSE(has(commands, PaletteAction::PanicOn));

    state.showMode = true;
    CHECK(has(buildPaletteCommands(state, true, keys), PaletteAction::PanicOff));
    CHECK_FALSE(has(buildPaletteCommands(state, false, keys), PaletteAction::PanicOff));
}

TEST_CASE("ws050b logic: the Settings row describes the first panic binding", "[ws050b][logic][settings]")
{
    ControlInfo control;
    auto row = describePanicBinding(control, false);
    CHECK_FALSE(row.assigned);
    CHECK(row.text == "Sin asignar");
    CHECK(describePanicBinding(control, true).learning);

    Binding other;
    other.id = 1;
    other.action.kind = ControlActionKind::StepSnapshot;
    Binding panic;
    panic.id = 2;
    panic.source = MidiSource{MidiSourceKind::ControlChange, 3, 64, std::nullopt};
    panic.action.kind = ControlActionKind::Panic;
    control.bindings = {other, panic};
    row = describePanicBinding(control, false);
    CHECK(row.assigned);
    CHECK(row.text == "CC 64 · canal 3");
    CHECK(panicBindingIds(control) == std::vector<std::uint32_t>{2});
}

TEST_CASE("ws050b mock: the simulated engine toggles the panic, counts time and refuses learning in SHOW",
          "[ws050b][logic][mock]")
{
    std::unique_ptr<MockEngine> mock;
    std::string error;
    REQUIRE(MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_RACK_FIXTURE), MockScenario::Demo, kReferenceLimits,
                                 mock, error));
    CHECK(mock->setPanic(true) == CommandResult::Ok);
    CHECK(mock->setPanic(true) == CommandResult::NoChange);
    mock->update(1.0);
    CHECK(mock->state().panic.on);
    CHECK(panicElapsedMs(mock->state().panic, steadyNowMs()) >= 0);
    CHECK(mock->setPanic(false) == CommandResult::Ok);
    CHECK(panicElapsedMs(mock->state().panic, steadyNowMs()) == -1);

    CHECK(mock->setShowMode(true) == CommandResult::Ok);
    CHECK(mock->setPanic(true) == CommandResult::Ok); // en SHOW sigue operativo
    CHECK(mock->learnPanic() == CommandResult::Locked);
    CHECK(mock->removePanicBinding() == CommandResult::Locked);
}
