// WS-061: Ajustes sobre el motor real en proceso (audio simulado). El MIDI entra por la cola del motor y los
// dispositivos son una lista fija: nunca se abre un dispositivo MIDI real. Nombres de TEST_CASE sólo ASCII
// (ctest/Windows).

#include "Ws061Support.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"
#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws061;

TEST_CASE("ws061 engine: control.devices fills the list and the engine version reaches the source",
          "[ws061][protocol][midi]")
{
    MidiRig rig;
    REQUIRE(rig.waitFor([&] { return rig.source.midiDevices().size() == 2; }));
    CHECK(rig.source.midiDevices()[0].id == "dev-1");
    CHECK(rig.source.midiDevices()[1].name == "Pedalera de prueba");
    CHECK(rig.source.engineVersion() == "0.0.1");
    // La lista no sale como aviso: es una consulta interna.
    CHECK(rig.outcomeOf("control.devices") == nullptr);

    // Buscar de nuevo no cambia la lista y tampoco avisa.
    REQUIRE(rig.source.refreshMidiDevices() == CommandResult::Ok);
    rig.settle();
    CHECK(rig.source.midiDevices().size() == 2);
    CHECK(rig.outcomeOf("control.devices") == nullptr);

    const auto view = describeMidi(rig.source.state(), rig.source.midiDevices(), true, std::nullopt);
    CHECK(view.devices.size() == 2);
    CHECK(view.indicator == MidiIndicator::Idle);
}

TEST_CASE("ws061 engine: choosing a device reaches state.control and an unknown one is refused",
          "[ws061][protocol][midi]")
{
    MidiRig rig;
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.known; }));
    CHECK(rig.source.state().control.midiDevice.empty());

    REQUIRE(rig.source.setMidiDevice("dev-1") == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.midiDevice == "dev-1"; }));
    // El dispositivo de la lista es de mentira (no existe en el sistema): el motor lo dice en lastError y sigue vivo.
    const auto view = describeMidi(rig.source.state(), rig.source.midiDevices(), true, std::nullopt);
    REQUIRE(view.devices.size() == 2);
    CHECK(view.devices[0].active);

    REQUIRE(rig.source.setMidiDevice("no-existe") == CommandResult::Ok); // la validación es del motor
    REQUIRE(rig.waitFor(
        [&]
        {
            return rig.outcomeOf("control.setDevice") != nullptr &&
                   rig.outcomeOf("control.setDevice")->result != CommandResult::Ok;
        }));
    CHECK(rig.outcomeOf("control.setDevice")->errorCode == "control.deviceNotFound");
    CHECK(rig.source.state().control.midiDevice == "dev-1"); // se conserva el anterior

    REQUIRE(rig.source.setMidiDevice("") == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.midiDevice.empty(); }));
}

TEST_CASE("ws061 engine: learn then an injected Program Change creates the binding and the recall works",
          "[ws061][protocol][midi]")
{
    MidiRig rig;
    const auto first = rig.source.state().snapshots[0].id;
    const auto second = rig.addSnapshot("Segundo");
    REQUIRE(rig.activeSnapshot() == second);

    REQUIRE(rig.source.learnSnapshot(second) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    CHECK(describeMidi(rig.source.state(), {}, true, second).learnLine.find("Esperando MIDI") == 0);

    rig.sendProgramChange(7);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().control.learnArmed && rig.rows()[1].assigned(); }));
    CHECK(rig.rows()[1].origin == SnapshotBindingRow::Origin::Binding);
    CHECK(rig.rows()[1].text == "PC 7 · canal 1");
    CHECK(rig.rows()[0].origin == SnapshotBindingRow::Origin::Trigger); // sn1 conserva su disparador de la sesión

    // El learn consume el mensaje: aprender no recupera nada. Ahora sí, un PC 7 recupera el segundo snapshot.
    REQUIRE(rig.source.recallSnapshot(first) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == first; }));
    rig.sendProgramChange(7);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == second; }));
}

TEST_CASE("ws061 engine: learning again replaces the old binding and the trigger of the snapshot",
          "[ws061][protocol][midi]")
{
    MidiRig rig;
    const auto first = rig.source.state().snapshots[0].id; // trae el disparador PC 0 canal 1 de la sesión
    const auto second = rig.addSnapshot("Segundo");
    REQUIRE(rig.rows()[0].origin == SnapshotBindingRow::Origin::Trigger);

    // Segundo snapshot: aprende el PC 7 y luego lo cambia por el 9; el 7 deja de recuperarlo.
    REQUIRE(rig.source.learnSnapshot(second) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    rig.sendProgramChange(7);
    REQUIRE(rig.waitFor([&] { return rig.rows()[1].text == "PC 7 · canal 1"; }));
    REQUIRE(rig.source.learnSnapshot(second) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    rig.sendProgramChange(9);
    REQUIRE(rig.waitFor([&] { return rig.rows()[1].text == "PC 9 · canal 1"; }));
    REQUIRE(rig.waitFor([&] { return snapshotBindingIds(rig.source.state().control, second).size() == 1; }));

    REQUIRE(rig.source.recallSnapshot(first) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == first; }));
    rig.sendProgramChange(7);
    rig.settle();
    CHECK(rig.activeSnapshot() == first); // el 7 viejo ya no hace nada
    rig.sendProgramChange(9);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == second; }));

    // Primer snapshot: aprender sustituye también su disparador de sesión (PC 0), no se quedan dos.
    REQUIRE(rig.source.learnSnapshot(first) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    rig.sendProgramChange(5);
    REQUIRE(rig.waitFor([&] { return rig.rows()[0].origin == SnapshotBindingRow::Origin::Binding; }));
    REQUIRE(rig.waitFor([&] { return !rig.source.state().snapshots[0].trigger.has_value(); }));
    CHECK(rig.rows()[0].text == "PC 5 · canal 1");
    rig.sendProgramChange(0);
    rig.settle();
    CHECK(rig.activeSnapshot() == second); // el PC 0 antiguo ya no recupera el primero
    rig.sendProgramChange(5);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == first; }));
}

TEST_CASE("ws061 engine: removing clears the binding and the Program Change no longer recalls",
          "[ws061][protocol][midi]")
{
    MidiRig rig;
    const auto first = rig.source.state().snapshots[0].id;
    const auto second = rig.addSnapshot("Segundo");
    REQUIRE(rig.source.learnSnapshot(second) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    rig.sendProgramChange(7);
    REQUIRE(rig.waitFor([&] { return rig.rows()[1].assigned(); }));

    REQUIRE(rig.source.removeSnapshotBinding(second) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.rows()[1].assigned(); }));
    CHECK(rig.rows()[1].text == "Sin asignar");
    CHECK(rig.source.removeSnapshotBinding(second) == CommandResult::NoChange);

    REQUIRE(rig.source.recallSnapshot(first) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == first; }));
    rig.sendProgramChange(7);
    rig.settle();
    CHECK(rig.activeSnapshot() == first);

    // También quita el disparador de la sesión (el del primer snapshot).
    REQUIRE(rig.rows()[0].origin == SnapshotBindingRow::Origin::Trigger);
    REQUIRE(rig.source.removeSnapshotBinding(first) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.rows()[0].assigned(); }));
}

TEST_CASE("ws061 engine: cancelling the learn disarms it without creating a binding", "[ws061][protocol][midi]")
{
    MidiRig rig;
    const auto second = rig.addSnapshot("Segundo");
    REQUIRE(rig.source.learnSnapshot(second) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    REQUIRE(rig.source.cancelLearn() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().control.learnArmed; }));
    rig.sendProgramChange(7);
    rig.settle();
    CHECK(rig.source.state().control.bindings.empty());
    CHECK_FALSE(rig.rows()[1].assigned());
}

TEST_CASE("ws061 engine: SHOW locks device, learn and removal at the source and sends nothing",
          "[ws061][protocol][midi][show]")
{
    MidiRig rig;
    const auto first = rig.source.state().snapshots[0].id;
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    CHECK(rig.source.setMidiDevice("dev-1") == CommandResult::Locked);
    CHECK(rig.source.learnSnapshot(first) == CommandResult::Locked);
    CHECK(rig.source.removeSnapshotBinding(first) == CommandResult::Locked);
    rig.settle();
    CHECK_FALSE(rig.source.state().control.learnArmed);
    CHECK(rig.source.state().control.midiDevice.empty());
    CHECK(rig.outcomeOf("control.setDevice") == nullptr);
    CHECK(rig.outcomeOf("control.learn.start") == nullptr);
    CHECK(rig.source.refreshMidiDevices() == CommandResult::Ok); // sólo lee: sigue permitido
    CHECK(rig.source.cancelLearn() == CommandResult::Ok);        // soltar un learn armado siempre se puede
}
