// WS-114 (d): el modo Mapping de la app (RackView sobre ProtocolRackSource) contra el motor REAL en proceso (audio
// simulado, sesión de prueba del motor). El MIDI entra por la cola del motor (`EngineOptions::midiInbox`) y los
// dispositivos son una lista fija: nunca se abre un dispositivo MIDI real, no hay ventanas ni entrada simulada del
// sistema; las capturas son de la propia vista, fuera del escritorio. Recorre el flujo del técnico: abrir Mapping,
// aprender el Program Change de un snapshot desde su fila, usarlo (recall real del motor), aprender un CC
// que silencia un canal y ver el último valor en la tabla, y entrar en SHOW (se ve, no se edita).
//
// Con WS_114D_OUT=<carpeta> guarda PNG `d-08-NN-*-real.png`; sin ella sólo ejecuta y registra el recorrido ([08] en
// la salida). Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "Ws061Support.h"

#include "backlinedsp/ui/RackView.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws061;

namespace
{
void savePng(juce::Component& c, const std::string& dir, const std::string& name)
{
    if (dir.empty())
        return;
    const auto image = c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
    const juce::File file = juce::File(juce::String(dir)).getChildFile(juce::String(name));
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "[08] guardado " << file.getFullPathName() << "\n";
}

std::string envOr(const char* name)
{
    const char* v = std::getenv(name);
    return v == nullptr ? std::string() : std::string(v);
}

void sendCc(MidiRig& rig, int number, int value, int channel = 1)
{
    REQUIRE(rig.inbox->push({MidiKind::ControlChange, static_cast<std::uint8_t>(channel),
                             static_cast<std::uint8_t>(number), static_cast<std::uint8_t>(value)}));
}

std::string describeRow(const MappingRow& r)
{
    return r.sourceText + " | " + r.detail + " | " + r.actionText + " | " + r.target +
           (r.options.empty() ? std::string() : " | " + r.options) +
           (r.lastValue.empty() ? std::string() : " | valor " + r.lastValue);
}
} // namespace

TEST_CASE("ws114d real: Mapping on the real engine learns a PC, recalls with it, mutes with a CC and locks with SHOW",
          "[ws114d][realengine]")
{
    const auto out = envOr("WS_114D_OUT");
    MidiRig rig;
    RackViewOptions options;
    options.animate = false;
    RackView view(rig.source, options);
    view.setSize(1366, 768);
    view.showMode(Mode::Mapping);
    REQUIRE(view.mappingVisible());
    auto& mv = *view.mappingView();
    const auto show = [&](const char* title)
    {
        std::cout << "[08] --- " << title << " ---\n";
        std::cout << "[08] cabecera: " << mv.header().device << " | " << mv.header().lastLine
                  << (mv.header().learnLine.empty() ? std::string() : " | " + mv.header().learnLine) << "\n";
        for (const auto& r : mv.allRows())
            if (r.assigned || r.learning)
                std::cout << "[08]   " << r.id << ": " << describeRow(r) << (r.learning ? " [aprendiendo]" : "")
                          << "\n";
    };
    const auto pump = [&] { rig.waitFor([] { return false; }, std::chrono::milliseconds(150)); };

    // 1. El técnico abre Mapping. El dispositivo de la lista es de mentira (no existe en el sistema) y el MIDI entra
    // por la cola del motor, así que la cabecera dice «Sin dispositivo MIDI»; el dispositivo real se elige en Ajustes >
    // MIDI.
    REQUIRE(rig.waitFor([&] { return rig.source.midiDevices().size() == 2; }));
    pump();
    CHECK(mv.header().device.find("Sin dispositivo MIDI") == 0);
    show("1. tabla con el disparador de la sesión (Program Change 0 del primer snapshot)");
    savePng(view, out, "d-08-01-tabla-motor-real.png");

    // 2. Un snapshot nuevo no tiene Program Change: su fila es un hueco. Aprender desde la fila.
    const auto first = rig.source.state().snapshots[0].id;
    const auto second = rig.addSnapshot("Segundo");
    pump();
    const auto holeId = "sn" + std::to_string(second.value) + ":pc";
    auto* hole = mv.rowViewById(holeId);
    REQUIRE(hole != nullptr);
    CHECK_FALSE(hole->row().assigned);
    hole->learnButton().onClick();
    REQUIRE(rig.waitFor(
        [&] { return rig.source.state().control.learnArmed && mv.header().learnLine.find("Esperando MIDI") == 0; }));
    CHECK(mv.rowViewById(holeId)->row().learning);
    CHECK(mv.rowViewById(holeId)->learnButton().text() == "Cancelar");
    show("2. aprendiendo el Program Change del snapshot nuevo (el motor armó control.learn)");
    savePng(view, out, "d-08-02-aprendiendo-motor-real.png");

    // 3. Llega el Program Change 7: la fila pasa a ser un binding con lo recibido.
    rig.sendProgramChange(7);
    REQUIRE(rig.waitFor(
        [&] { return !rig.source.state().control.learnArmed && rig.source.state().control.bindings.size() == 1; }));
    pump();
    const auto learnedId = bindingIdToString(rig.source.state().control.bindings[0].id);
    REQUIRE(mv.rowViewById(learnedId) != nullptr);
    CHECK(mv.rowViewById(learnedId)->row().detail == "PC 7 · canal 1");
    CHECK(mv.rowViewById(holeId) == nullptr);
    show("3. asignado: PC 7 recupera el snapshot nuevo");
    savePng(view, out, "d-08-03-asignado-motor-real.png");

    // 4. Usarlo: con el primero activo, el PC 7 recupera el segundo (el motor aplica el recall).
    REQUIRE(rig.source.recallSnapshot(first) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == first; }));
    rig.sendProgramChange(7);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == second; }));
    pump();
    std::cout << "[08] el motor recuperó el snapshot " << toString(second) << " al llegar el Program Change 7\n";
    savePng(view, out, "d-08-04-recall-por-pc-motor-real.png");

    // 5. Un CC que silencia el canal 1: aprender desde la tabla (aquí con la orden de la fila de mute de la lógica).
    const auto channel = rig.source.state().channels[0].id;
    ControlAction mute;
    mute.kind = ControlActionKind::SetMute;
    mute.channel = channel;
    REQUIRE(rig.source.learnBinding(mute, "Mute canal 1") == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    sendCc(rig, 20, 127);
    REQUIRE(rig.waitFor(
        [&] { return !rig.source.state().control.learnArmed && rig.source.state().control.bindings.size() == 2; }));
    sendCc(rig, 20, 127);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[0].mute; }));
    pump();
    pump();
    show("5. CC 20 asignado a mute del canal 1; el motor silenció el canal al recibir el CC 127");
    savePng(view, out, "d-08-05-cc-mute-motor-real.png");
    sendCc(rig, 20, 0);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().channels[0].mute; }));

    // 6. SHOW: la tabla se ve y no se edita; lo ya asignado sigue funcionando.
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    pump();
    CHECK_FALSE(mv.editable());
    for (int i = 0; i < mv.rowCount(); ++i)
    {
        CHECK_FALSE(mv.rowView(i)->learnButton().isEnabled());
        CHECK_FALSE(mv.rowView(i)->removeButton().isEnabled());
    }
    mv.rowViewById(learnedId)->removeButton().onClick(); // aunque se llame, no cambia nada
    rig.settle();
    CHECK(rig.source.state().control.bindings.size() == 2);
    REQUIRE(rig.source.recallSnapshot(first) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == first; }));
    rig.sendProgramChange(7);
    REQUIRE(rig.waitFor([&] { return rig.activeSnapshot() == second; }));
    pump();
    show("6. modo SHOW: tabla de sólo lectura; el PC 7 sigue recuperando el snapshot");
    savePng(view, out, "d-08-06-show-motor-real.png");
    std::cout << "[08] recorrido completo con el motor real (audio simulado, MIDI inyectado por la cola del motor)\n";

    // Los comandos que viajaron, en orden, con su resultado (el motor es la barrera)
    std::cout << "[08] órdenes enviadas al motor por la tabla:\n";
    for (const auto& o : rig.outcomes)
        if (o.type.rfind("control.", 0) == 0 || o.type.rfind("snapshot.", 0) == 0 || o.type == "show.set")
            std::cout << "[08]   " << o.type << " -> " << (o.result == CommandResult::Ok ? "ok" : o.errorCode) << "\n";
}
