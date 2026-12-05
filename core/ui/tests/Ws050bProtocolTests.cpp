// WS-050 (b): el botón de pánico de la UI contra el motor real en proceso (audio simulado). `panic.set` llega a
// RackState::panic con su reloj, vale en modo SHOW, el MIDI learn del pánico crea el binding proyectado y el MIDI
// inyectado por la cola del motor (nunca un dispositivo real) lo activa. Nombres de TEST_CASE sólo ASCII
// (ctest/Windows).

#include "Ws061Support.h"
#include "backlinedsp/ui/rack/PanicLogic.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws061;

namespace
{
void pushNote(MidiRig& rig, MidiKind kind, int note, int velocity = 100)
{
    REQUIRE(rig.inbox->push({kind, 1, static_cast<std::uint8_t>(note), static_cast<std::uint8_t>(velocity)}));
}
} // namespace

TEST_CASE("ws050b engine: panic reaches RackState with the engine clock and counts seconds", "[ws050b][protocol]")
{
    MidiRig rig;
    CHECK_FALSE(rig.source.state().panic.on);
    CHECK_FALSE(rig.source.state().panic.sinceMs.has_value());

    REQUIRE(rig.source.setPanic(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().panic.on; }));
    // El reloj del motor llega con cada pong; con él "desde hace N s" se puede calcular.
    REQUIRE(rig.waitFor([&] { return rig.source.state().panic.clockMs != 0; }));
    const auto& panic = rig.source.state().panic;
    REQUIRE(panic.sinceMs.has_value());
    CHECK(panic.clockMs >= *panic.sinceMs);
    const auto elapsed = panicElapsedMs(panic, steadyNowMs());
    CHECK(elapsed >= 0);
    CHECK(elapsed < 5000);
    CHECK(panicStatusText(panic, steadyNowMs()).rfind("activo", 0) == 0);

    // Repetir el mismo valor no manda nada: NoChange en local.
    CHECK(rig.source.setPanic(true) == CommandResult::NoChange);

    REQUIRE(rig.source.setPanic(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().panic.on; }));
    CHECK_FALSE(rig.source.state().panic.sinceMs.has_value());
    CHECK(panicElapsedMs(rig.source.state().panic, steadyNowMs()) == -1);
    // El pánico es un control: no ensucia la sesión.
    CHECK_FALSE(rig.source.state().sessionDirty);
}

TEST_CASE("ws050b engine: panic works in SHOW and learning its MIDI is locked there", "[ws050b][protocol][show]")
{
    MidiRig rig;
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));

    CHECK(rig.source.learnPanic() == CommandResult::Locked);
    CHECK(rig.source.removePanicBinding() == CommandResult::Locked);
    REQUIRE(rig.source.setPanic(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().panic.on; }));
    REQUIRE(rig.waitFor(
        [&] { return rig.outcomeOf("panic.set") != nullptr; })); // WS-270 r2: la respuesta, no sólo el estado
    const auto* outcome = rig.outcomeOf("panic.set");
    REQUIRE(outcome != nullptr);
    CHECK(outcome->result == CommandResult::Ok);
    // Apagarlo en SHOW también vale.
    REQUIRE(rig.source.setPanic(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().panic.on; }));
}

TEST_CASE("ws050b engine: learn panic creates a projected binding and the learned note drives the panic",
          "[ws050b][protocol][midi]")
{
    MidiRig rig;
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.known; }));
    CHECK(describePanicBinding(rig.source.state().control, false).text == "Sin asignar");

    REQUIRE(rig.source.learnPanic() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    pushNote(rig, MidiKind::Note, 40);
    REQUIRE(rig.waitFor(
        [&]
        { return !rig.source.state().control.learnArmed && !panicBindingIds(rig.source.state().control).empty(); }));
    const auto row = describePanicBinding(rig.source.state().control, false);
    CHECK(row.assigned);
    CHECK(row.text == "Nota 40 · canal 1");
    CHECK_FALSE(rig.source.state().panic.on); // el learn consume el mensaje

    // Nota momentánea: activo mientras se mantiene, apagado al soltar.
    pushNote(rig, MidiKind::Note, 40);
    REQUIRE(rig.waitFor([&] { return rig.source.state().panic.on; }));
    pushNote(rig, MidiKind::NoteOff, 40, 0);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().panic.on; }));
}

TEST_CASE("ws050b engine: learning again replaces the old panic binding and remove clears it",
          "[ws050b][protocol][midi]")
{
    MidiRig rig;
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.known; }));
    REQUIRE(rig.source.learnPanic() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    pushNote(rig, MidiKind::Note, 40);
    REQUIRE(rig.waitFor([&] { return panicBindingIds(rig.source.state().control).size() == 1; }));

    REQUIRE(rig.source.learnPanic() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    pushNote(rig, MidiKind::Note, 41);
    REQUIRE(rig.waitFor(
        [&] { return describePanicBinding(rig.source.state().control, false).text == "Nota 41 · canal 1"; }));
    REQUIRE(rig.waitFor([&] { return panicBindingIds(rig.source.state().control).size() == 1; }));

    // La nota vieja ya no hace nada.
    pushNote(rig, MidiKind::Note, 40);
    rig.settle();
    CHECK_FALSE(rig.source.state().panic.on);

    REQUIRE(rig.source.removePanicBinding() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return panicBindingIds(rig.source.state().control).empty(); }));
    CHECK(rig.source.removePanicBinding() == CommandResult::NoChange);
}
