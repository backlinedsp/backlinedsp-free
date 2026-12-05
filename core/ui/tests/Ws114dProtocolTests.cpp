// WS-114 (d): el modo Mapping contra el motor real en proceso (audio simulado). El MIDI entra por la cola del motor
// (`EngineOptions::midiInbox`) y los dispositivos son una lista fija: nunca se abre un dispositivo MIDI real ni hay
// entrada simulada del sistema. Comprueba que las filas de la tabla y las órdenes que genera cada edición
// (aprender, volver a aprender, quitar, añadir a mano y cambiar el origen) hacen lo que dice la tabla en el motor de
// verdad: un Program Change recupera el snapshot, un CC activa el mute o el bypass, y el último mensaje llega al
// estado. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "Ws061Support.h"
#include "backlinedsp/ui/rack/MappingLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws061;

namespace
{
const MappingRow* rowById(const std::vector<MappingRow>& rows, const std::string& id)
{
    for (const auto& r : rows)
        if (r.id == id)
            return &r;
    return nullptr;
}

std::vector<MappingRow> rowsOf(MidiRig& rig)
{
    return buildMappingRows(rig.source.state());
}

std::string pcRowOf(const MidiRig& rig, SnapshotId id)
{
    (void)rig;
    return "sn" + std::to_string(id.value) + ":pc";
}

void sendCc(MidiRig& rig, int number, int value, int channel = 1)
{
    REQUIRE(rig.inbox->push({MidiKind::ControlChange, static_cast<std::uint8_t>(channel),
                             static_cast<std::uint8_t>(number), static_cast<std::uint8_t>(value)}));
}

/// El binding nuevo que no estaba en `before`, ya como fila de la tabla.
const MappingRow* newBindingRow(const std::vector<MappingRow>& rows, const std::vector<std::uint32_t>& before)
{
    for (const auto& r : rows)
        if (r.bindingId != 0 && std::find(before.begin(), before.end(), r.bindingId) == before.end())
            return &r;
    return nullptr;
}

std::vector<std::uint32_t> bindingIds(MidiRig& rig)
{
    std::vector<std::uint32_t> ids;
    for (const auto& b : rig.source.state().control.bindings)
        ids.push_back(b.id);
    return ids;
}
} // namespace

TEST_CASE("ws114d engine: learn a Program Change from its row, relearn it and remove it", "[ws114][ws114d][protocol]")
{
    MidiRig rig;
    const auto first = rig.source.state().snapshots[0].id; // trae el disparador PC 0 de la sesión
    const auto second = rig.addSnapshot("Segundo");
    REQUIRE(rig.activeSnapshot() == second);

    // La fila del segundo es un hueco; su orden de «Aprender» es la del snapshot.
    auto rows = rowsOf(rig);
    const auto* hole = rowById(rows, pcRowOf(rig, second));
    REQUIRE(hole != nullptr);
    REQUIRE_FALSE(hole->assigned);
    const auto learnOps = opsToLearn(*hole);
    REQUIRE(learnOps.size() == 1);
    REQUIRE(applyMappingOp(rig.source, learnOps.front()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    rig.sendProgramChange(7);
    REQUIRE(rig.waitFor(
        [&] { return !rig.source.state().control.learnArmed && !rig.source.state().control.bindings.empty(); }));

    rows = rowsOf(rig);
    CHECK(rowById(rows, pcRowOf(rig, second)) == nullptr); // el hueco pasó a ser un binding
    const auto learnedId = rig.source.state().control.bindings[0].id;
    const auto* learned = rowById(rows, bindingIdToString(learnedId));
    REQUIRE(learned != nullptr);
    CHECK(learned->detail == "PC 7 · canal 1");
    CHECK(learned->actionText == "Recuperar cue");
    CHECK(learned->target.find("Segundo") != std::string::npos);
    CHECK_FALSE(learned->broken);

    // El PC 7 recupera el segundo snapshot (primero se vuelve al primero).
    REQUIRE(rig.source.recallSnapshot(first) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == first; }));
    rig.sendProgramChange(7);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == second; }));

    // Volver a aprender desde la fila del binding: llega el PC 9 y el 7 deja de funcionar (se quitó el viejo).
    const auto relearn = opsToLearn(*rowById(rows, bindingIdToString(learnedId)));
    REQUIRE(relearn.size() == 1);
    CHECK(relearn[0].replace == learnedId);
    REQUIRE(applyMappingOp(rig.source, relearn.front()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    rig.sendProgramChange(9);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().control.learnArmed; }));
    REQUIRE(rig.waitFor([&] { return bindingIds(rig).size() == 1 && bindingIds(rig)[0] != learnedId; }));
    rows = rowsOf(rig);
    const auto* replaced = newBindingRow(rows, {learnedId});
    REQUIRE(replaced != nullptr);
    CHECK(replaced->detail == "PC 9 · canal 1");
    REQUIRE(rig.source.recallSnapshot(first) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == first; }));
    rig.sendProgramChange(7);
    rig.settle();
    CHECK(rig.activeSnapshot() == first); // el 7 viejo ya no hace nada
    rig.sendProgramChange(9);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == second; }));

    // Quitar desde la fila: el PC 9 ya no recupera nada.
    const auto removeOps = opsToRemove(*replaced);
    REQUIRE(removeOps.size() == 1);
    REQUIRE(applyMappingOp(rig.source, removeOps.front()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.bindings.empty(); }));
    REQUIRE(rig.source.recallSnapshot(first) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == first; }));
    rig.sendProgramChange(9);
    rig.settle();
    CHECK(rig.activeSnapshot() == first);
    CHECK(rowById(rowsOf(rig), pcRowOf(rig, second)) != nullptr); // vuelve el hueco
}

TEST_CASE("ws114d engine: a CC learned or added by hand mutes a channel and bypasses a plugin",
          "[ws114][ws114d][protocol]")
{
    MidiRig rig;
    const auto& channels = rig.source.state().channels;
    REQUIRE_FALSE(channels.empty());
    const auto channel = channels[0].id;

    // Mute por aprendizaje: el motor aprende el CC 20 y lo aplica al canal.
    ControlAction mute;
    mute.kind = ControlActionKind::SetMute;
    mute.channel = channel;
    const auto before = bindingIds(rig);
    REQUIRE(rig.source.learnBinding(mute, "Mute canal 1") == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    sendCc(rig, 20, 127);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().control.learnArmed; }));
    REQUIRE(rig.waitFor([&] { return bindingIds(rig).size() == before.size() + 1; }));
    const auto muteRows = rowsOf(rig);
    const auto* foundMute = newBindingRow(muteRows, before);
    REQUIRE(foundMute != nullptr);
    const MappingRow muteRow = *foundMute;
    CHECK(muteRow.detail == "CC 20 · canal 1");
    CHECK(muteRow.actionText == "Mute de canal");
    CHECK(muteRow.options == "Activa desde 64");
    CHECK(muteRow.channel == channel);
    CHECK_FALSE(rig.source.state().channels[0].mute); // aprender consume el mensaje: no silencia
    sendCc(rig, 20, 127);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[0].mute; }));
    sendCc(rig, 20, 0);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().channels[0].mute; }));

    // El último mensaje llega al estado y a la cabecera.
    REQUIRE(rig.waitFor(
        [&] { return rig.source.state().control.lastMessage && rig.source.state().control.lastMessage->value == 0; }));
    const auto header = describeMappingHeader(rig.source.state(), rig.source.midiDevices(), true, false);
    CHECK(header.lastLine == "Último mensaje: CC 20 · canal 1 · valor 0");

    // Añadir a mano un CC a bypass de un plugin, si la sesión tiene alguno.
    PluginId plugin;
    for (const auto& c : rig.source.state().channels)
        if (!c.slots.empty() && !plugin.isValid())
            plugin = c.slots[0].id;
    if (plugin.isValid())
    {
        ControlAction bypass;
        bypass.kind = ControlActionKind::SetBypass;
        bypass.plugin = plugin;
        const auto ids = bindingIds(rig);
        REQUIRE(rig.source.addBinding({MidiSourceKind::ControlChange, 1, 21, std::nullopt}, bypass, "Bypass") ==
                CommandResult::Ok);
        REQUIRE(rig.waitFor([&] { return bindingIds(rig).size() == ids.size() + 1; }));
        const auto isBypassed = [&]
        {
            for (const auto& c : rig.source.state().channels)
                for (const auto& s : c.slots)
                    if (s.id == plugin)
                        return s.bypass;
            return false;
        };
        const bool initial = isBypassed();
        sendCc(rig, 21, initial ? 0 : 127);
        REQUIRE(rig.waitFor([&] { return isBypassed() == !initial; }));
        sendCc(rig, 21, initial ? 127 : 0);
        REQUIRE(rig.waitFor([&] { return isBypassed() == initial; }));
    }

    // Cambiar el origen del mute: el CC 20 ya no hace nada y el 22 sí.
    REQUIRE(rig.source.updateBinding(muteRow.bindingId, MidiSource{MidiSourceKind::ControlChange, 1, 22, std::nullopt},
                                     std::nullopt, std::nullopt) == CommandResult::Ok);
    REQUIRE(rig.waitFor(
        [&]
        {
            return rowById(rowsOf(rig), bindingIdToString(muteRow.bindingId)) != nullptr &&
                   rowById(rowsOf(rig), bindingIdToString(muteRow.bindingId))->detail == "CC 22 · canal 1";
        }));
    sendCc(rig, 20, 127);
    rig.settle();
    CHECK_FALSE(rig.source.state().channels[0].mute);
    sendCc(rig, 22, 127);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[0].mute; }));
    // Un cambio sin efecto no se manda
    CHECK(rig.source.updateBinding(muteRow.bindingId, std::nullopt, std::nullopt, std::nullopt) ==
          CommandResult::NoChange);
    CHECK(rig.source.updateBinding(9999, std::nullopt, std::nullopt, std::string("x")) == CommandResult::NotFound);
    CHECK(rig.source.removeBinding(9999) == CommandResult::NotFound);
}

TEST_CASE("ws114d engine: a binding to something that does not exist is refused by the engine and invalid ones locally",
          "[ws114][ws114d][protocol]")
{
    MidiRig rig;
    ControlAction ghost;
    ghost.kind = ControlActionKind::SetMute;
    ghost.channel = ChannelId{999};
    const auto before = bindingIds(rig);
    REQUIRE(rig.source.addBinding({MidiSourceKind::ControlChange, 1, 30, std::nullopt}, ghost, "Fantasma") ==
            CommandResult::Ok);
    REQUIRE(rig.waitFor(
        [&]
        {
            return rig.outcomeOf("control.binding.add") != nullptr &&
                   rig.outcomeOf("control.binding.add")->result != CommandResult::Ok;
        }));
    CHECK(rig.outcomeOf("control.binding.add")->errorCode == "notFound.channel");
    CHECK(bindingIds(rig) == before);

    // Lo no válido ni sale de la UI
    ControlAction good;
    good.kind = ControlActionKind::SetMute;
    good.channel = rig.source.state().channels[0].id;
    CHECK(rig.source.addBinding({MidiSourceKind::ControlChange, 17, 30, std::nullopt}, good, "x") ==
          CommandResult::Invalid);
    CHECK(rig.source.addBinding({MidiSourceKind::ControlChange, 1, 130, std::nullopt}, good, "x") ==
          CommandResult::Invalid);
    ControlAction badParam;
    badParam.kind = ControlActionKind::SetParam;
    badParam.param = {PluginId{1}, ParamId{1}};
    badParam.min = 1.5f;
    CHECK(rig.source.learnBinding(badParam, "x") == CommandResult::Invalid);
}

TEST_CASE("ws114d engine: with SHOW the table cannot be edited but recall by Program Change and panic keep working",
          "[ws114][ws114d][protocol][show]")
{
    MidiRig rig;
    const auto first = rig.source.state().snapshots[0].id;
    const auto second = rig.addSnapshot("Segundo");
    REQUIRE(rig.source.learnSnapshot(second) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    rig.sendProgramChange(7);
    REQUIRE(rig.waitFor(
        [&] { return !rig.source.state().control.learnArmed && !rig.source.state().control.bindings.empty(); }));
    const auto id = rig.source.state().control.bindings[0].id;

    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    ControlAction mute;
    mute.kind = ControlActionKind::SetMute;
    mute.channel = rig.source.state().channels[0].id;
    CHECK(rig.source.learnBinding(mute, "x") == CommandResult::Locked);
    CHECK(rig.source.addBinding({MidiSourceKind::ControlChange, 1, 30, std::nullopt}, mute, "x") ==
          CommandResult::Locked);
    CHECK(rig.source.updateBinding(id, std::nullopt, std::nullopt, std::string("otro")) == CommandResult::Locked);
    CHECK(rig.source.removeBinding(id) == CommandResult::Locked);
    CHECK(rig.source.learnSnapshot(first) == CommandResult::Locked);
    CHECK(rig.source.learnPanic() == CommandResult::Locked);
    CHECK_FALSE(mappingEditable(true, true));
    CHECK(rig.source.state().control.bindings.size() == 1); // nada cambió

    // Lo que ya está asignado sigue funcionando: PC 7 recupera el segundo y el pánico se activa.
    REQUIRE(rig.source.recallSnapshot(first) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == first; }));
    rig.sendProgramChange(7);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == second; }));
    REQUIRE(rig.source.setPanic(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().panic.on; }));
    // La tabla se sigue construyendo con SHOW (se ve, no se edita)
    CHECK(rowById(rowsOf(rig), bindingIdToString(id)) != nullptr);
}
