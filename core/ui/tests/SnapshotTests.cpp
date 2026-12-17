// WS-035: pantalla de snapshots, parte de logica: guardar, actualizar, recall, renombrar, color, Program Change y
// borrar contra MockEngine, mas los textos y el selector numerico. Sin JUCE. Nombres sólo ASCII.

#include "backlinedsp/ui/ThemeTokens.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
std::unique_ptr<MockEngine> loadEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

bool anyBypass(const MockEngine& e)
{
    for (const auto& c : e.state().channels)
        for (const auto& s : c.slots)
            if (s.bypass)
                return true;
    return false;
}
} // namespace

TEST_CASE("Snapshots: guardar nuevo captura el estado actual, se vuelve activo y recibe nombre y color",
          "[ui][snapshots]")
{
    auto engine = loadEngine();
    REQUIRE(engine->state().snapshots.size() == 3);
    REQUIRE(engine->setTrimDb(ChannelId{1}, -5.0f) == CommandResult::Ok);
    REQUIRE(engine->setBypass(PluginId{1}, true) == CommandResult::Ok);

    CHECK(engine->saveSnapshot("") == CommandResult::Ok);
    const auto& st = engine->state();
    REQUIRE(st.snapshots.size() == 4);
    CHECK(st.snapshots.back().name == "Cue 4");
    CHECK(st.activeSnapshotIndex == 3);
    CHECK(st.snapshots.back().colourArgb != 0);
    CHECK(snapshotColourIndex(st.snapshots.back().colourArgb) < 8);
    // Lo capturado es lo que se ve ahora: ganancia -5 dB del canal 1 y el bypass del plugin 1.
    const auto lines = snapshotLines(st, st.snapshots.back()); // WS-317: las líneas se componen bajo demanda
    CHECK(lines.channels.front().find("−5,0 dB") != std::string::npos);
    CHECK(lines.plugins.front().find("BYPASS") != std::string::npos);

    CHECK(engine->saveSnapshot("Solo de guitarra") == CommandResult::Ok);
    CHECK(engine->state().snapshots.back().name == "Solo de guitarra");
    CHECK(engine->state().snapshots.size() == 5);
}

TEST_CASE("Snapshots: recall aplica ganancia y bypass y cambia el estado visible del Rack", "[ui][snapshots][recall]")
{
    auto engine = loadEngine();
    REQUIRE(engine->state().activeSnapshotIndex == 0);
    const float gainBefore = engine->state().channels[0].gainDb;
    CHECK_FALSE(anyBypass(*engine));

    // El snapshot 3 sube +1 dB cada canal y pone en bypass un plugin de cada dos.
    REQUIRE(engine->recallSnapshot(SnapshotId{3}) == CommandResult::Ok);
    CHECK(engine->state().activeSnapshotIndex == 2);
    CHECK(engine->state().channels[0].gainDb == gainBefore + 1.0f);
    CHECK(anyBypass(*engine));
    CHECK(snapshotText(engine->state()) == "Cue 3: Canci\xC3\xB3n 3 - cierre");

    // Volver al 1 deshace los cambios; recall del activo vuelve a aplicarlo (descarta lo movido a mano).
    REQUIRE(engine->recallSnapshot(SnapshotId{1}) == CommandResult::Ok);
    const float gainSnap1 = engine->state().channels[0].gainDb; // el fixture guarda su propio valor
    CHECK(gainSnap1 != gainBefore + 1.0f);
    REQUIRE(engine->setTrimDb(ChannelId{1}, -9.0f) == CommandResult::Ok);
    CHECK(engine->recallSnapshot(SnapshotId{1}) == CommandResult::Ok);
    CHECK(engine->state().channels[0].gainDb == gainSnap1);

    CHECK(engine->recallSnapshot(SnapshotId{99}) == CommandResult::NotFound);
}

TEST_CASE("Snapshots: anterior y siguiente recorren la lista y paran en los extremos", "[ui][snapshots][recall]")
{
    auto engine = loadEngine();
    CHECK(engine->stepSnapshot(-1) == CommandResult::NoChange); // ya en el primero
    CHECK(engine->stepSnapshot(+1) == CommandResult::Ok);
    CHECK(engine->state().activeSnapshotIndex == 1);
    CHECK(engine->stepSnapshot(+1) == CommandResult::Ok);
    CHECK(engine->stepSnapshot(+1) == CommandResult::NoChange); // ya en el ultimo
    CHECK(engine->state().activeSnapshotIndex == 2);
    CHECK(engine->stepSnapshot(-1) == CommandResult::Ok);
    CHECK(engine->state().activeSnapshotIndex == 1);
}

TEST_CASE("Snapshots: actualizar vuelve a capturar el estado actual y conserva nombre, color y disparador",
          "[ui][snapshots]")
{
    auto engine = loadEngine();
    const auto name = engine->state().snapshots[1].name;
    const auto colour = engine->state().snapshots[1].colourArgb;
    const auto trigger = engine->state().snapshots[1].trigger;
    REQUIRE(trigger.has_value());

    REQUIRE(engine->setTrimDb(ChannelId{1}, -7.0f) == CommandResult::Ok);
    REQUIRE(engine->updateSnapshot(SnapshotId{2}) == CommandResult::Ok);
    CHECK(engine->state().snapshots[1].name == name);
    CHECK(engine->state().snapshots[1].colourArgb == colour);
    CHECK(engine->state().snapshots[1].trigger == trigger);
    CHECK(engine->state().activeSnapshotIndex == 1);

    // Tras mover otra cosa y recordar otro snapshot, volver al 2 trae el valor actualizado.
    REQUIRE(engine->recallSnapshot(SnapshotId{1}) == CommandResult::Ok);
    REQUIRE(engine->recallSnapshot(SnapshotId{2}) == CommandResult::Ok);
    CHECK(engine->state().channels[0].gainDb == -7.0f);
    CHECK(engine->updateSnapshot(SnapshotId{99}) == CommandResult::NotFound);
}

TEST_CASE("Snapshots: renombrar y cambiar de color validan la entrada", "[ui][snapshots]")
{
    auto engine = loadEngine();
    CHECK(engine->renameSnapshot(SnapshotId{2}, "Estribillo") == CommandResult::Ok);
    CHECK(engine->state().snapshots[1].name == "Estribillo");
    CHECK(engine->renameSnapshot(SnapshotId{2}, "Estribillo") == CommandResult::NoChange);
    CHECK(engine->renameSnapshot(SnapshotId{2}, "") == CommandResult::Invalid);
    CHECK(engine->renameSnapshot(SnapshotId{99}, "X") == CommandResult::NotFound);
    CHECK(engine->state().snapshots[1].name == "Estribillo");

    const auto original = engine->state().snapshots[1].colourArgb;
    const auto other = kSnapshotColours[(static_cast<std::size_t>(snapshotColourIndex(original)) + 1) % 8];
    CHECK(engine->setSnapshotColour(SnapshotId{2}, other) == CommandResult::Ok);
    CHECK(engine->state().snapshots[1].colourArgb == other);
    CHECK(engine->setSnapshotColour(SnapshotId{2}, other) == CommandResult::NoChange);
    CHECK(engine->setSnapshotColour(SnapshotId{2}, 0xFF123456u) == CommandResult::Invalid); // fuera de la paleta
    CHECK(engine->setSnapshotColour(SnapshotId{99}, other) == CommandResult::NotFound);
}

TEST_CASE("Snapshots: asignar Program Change con selector numerico, quitarlo y detectar repetidos",
          "[ui][snapshots][midi]")
{
    auto engine = loadEngine();
    const MidiProgramChange pc{3, 40};
    CHECK(engine->setSnapshotTrigger(SnapshotId{1}, pc) == CommandResult::Ok);
    REQUIRE(engine->state().snapshots[0].trigger.has_value());
    CHECK(engine->state().snapshots[0].trigger->channel == 3);
    CHECK(engine->state().snapshots[0].trigger->program == 40);
    CHECK(triggerText(engine->state().snapshots[0].trigger) == "Program Change: canal 3, programa 40");
    CHECK(triggerShortText(engine->state().snapshots[0].trigger) == "PC 3:40");
    CHECK(engine->setSnapshotTrigger(SnapshotId{1}, pc) == CommandResult::NoChange);

    // Valores fuera del rango MIDI se rechazan sin tocar el snapshot.
    CHECK(engine->setSnapshotTrigger(SnapshotId{1}, MidiProgramChange{0, 5}) == CommandResult::Invalid);
    CHECK(engine->setSnapshotTrigger(SnapshotId{1}, MidiProgramChange{17, 5}) == CommandResult::Invalid);
    CHECK(engine->setSnapshotTrigger(SnapshotId{1}, MidiProgramChange{1, 128}) == CommandResult::Invalid);
    CHECK(engine->setSnapshotTrigger(SnapshotId{1}, MidiProgramChange{1, -1}) == CommandResult::Invalid);
    CHECK(engine->state().snapshots[0].trigger == std::optional<MidiProgramChange>(pc));

    // Repetido: el snapshot 2 ya usa canal 1, programa 1 en la demo.
    const auto dup = duplicateTriggerIndex(engine->state(), SnapshotId{1}, MidiProgramChange{1, 1});
    REQUIRE(dup.has_value());
    CHECK(*dup == 1);
    CHECK_FALSE(duplicateTriggerIndex(engine->state(), SnapshotId{2}, MidiProgramChange{1, 1}).has_value());

    CHECK(engine->setSnapshotTrigger(SnapshotId{1}, std::nullopt) == CommandResult::Ok);
    CHECK_FALSE(engine->state().snapshots[0].trigger.has_value());
    CHECK(triggerText(std::nullopt) == "Sin Program Change");
    CHECK(engine->setSnapshotTrigger(SnapshotId{99}, pc) == CommandResult::NotFound);
}

TEST_CASE("Snapshots: borrar quita el snapshot, libera el activo y elige la fila vecina", "[ui][snapshots]")
{
    auto engine = loadEngine();
    REQUIRE(engine->state().activeSnapshotIndex == 0);
    CHECK(engine->deleteSnapshot(SnapshotId{99}) == CommandResult::NotFound);
    CHECK(engine->deleteSnapshot(SnapshotId{1}) == CommandResult::Ok); // el activo
    CHECK(engine->state().snapshots.size() == 2);
    CHECK(engine->state().activeSnapshotIndex == -1);
    CHECK(snapshotText(engine->state()) == "Sin cue");
    CHECK(indexOfSnapshot(engine->state(), SnapshotId{1}) == -1);
    CHECK(indexOfSnapshot(engine->state(), SnapshotId{3}) == 1);

    CHECK(selectionAfterRemoval(0, 2) == 0);
    CHECK(selectionAfterRemoval(2, 2) == 1);
    CHECK(selectionAfterRemoval(0, 0) == -1);

    // Sin snapshot activo, siguiente empieza por el primero.
    CHECK(engine->stepSnapshot(+1) == CommandResult::Ok);
    CHECK(engine->state().activeSnapshotIndex == 0);
}

TEST_CASE("Snapshots: con SHOW activo borrar esta bloqueado y el recall esta permitido", "[ui][snapshots][show]")
{
    auto engine = loadEngine();
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    const auto count = engine->state().snapshots.size();

    CHECK(engine->deleteSnapshot(SnapshotId{2}) == CommandResult::Locked);
    CHECK(engine->state().snapshots.size() == count);
    CHECK(describeResult(CommandResult::Locked) == "Bloqueado por el modo SHOW");

    CHECK(engine->recallSnapshot(SnapshotId{3}) == CommandResult::Ok);
    CHECK(engine->state().activeSnapshotIndex == 2);
    CHECK(engine->stepSnapshot(-1) == CommandResult::Ok);
    // Guardar, renombrar, color y disparador no tocan el routing: siguen operativos (decision de WS-036).
    CHECK(engine->saveSnapshot("En directo") == CommandResult::Ok);
    CHECK(engine->renameSnapshot(SnapshotId{2}, "Otro nombre") == CommandResult::Ok);

    REQUIRE(engine->setShowMode(false) == CommandResult::Ok);
    CHECK(engine->deleteSnapshot(SnapshotId{2}) == CommandResult::Ok);
}

TEST_CASE("Snapshots: el detalle lista los canales y plugins que incluye cada snapshot", "[ui][snapshots]")
{
    auto engine = loadEngine();
    const auto& sn = engine->state().snapshots[2];         // "Cancion 3 - cierre": +1 dB y bypass alterno
    const auto lines = snapshotLines(engine->state(), sn); // WS-317: las líneas se componen bajo demanda
    REQUIRE(lines.channels.size() == 5);
    CHECK(lines.channels[0] == "1  Voz principal  +1,0 dB");
    REQUIRE_FALSE(lines.plugins.empty());
    CHECK(lines.plugins[0] == "EQ voz  activo");
    CHECK(lines.plugins[1] == "Din\xC3\xA1mica voz  BYPASS");
    // Cada plugin de la sesion aparece una vez.
    CHECK(lines.plugins.size() == engine->session().plugins.size());
}

TEST_CASE("Snapshots: selector numerico sin dar la vuelta, nombres por defecto y paleta de colores",
          "[ui][snapshots][logic]")
{
    CHECK(stepNumber(5, +1, 0, 127) == 6);
    CHECK(stepNumber(127, +10, 0, 127) == 127);
    CHECK(stepNumber(3, -10, 0, 127) == 0);
    CHECK(stepNumber(16, +1, 1, 16) == 16);
    CHECK(stepNumber(1, -1, 1, 16) == 1);
    CHECK(isValidProgramChange({16, 127}));
    CHECK(isValidProgramChange({1, 0}));
    CHECK_FALSE(isValidProgramChange({0, 0}));

    auto engine = loadEngine();
    CHECK(nextSnapshotName(engine->state()) == "Cue 4");
    REQUIRE(engine->renameSnapshot(SnapshotId{1}, "Cue 4") == CommandResult::Ok);
    CHECK(nextSnapshotName(engine->state()) == "Cue 5"); // no repite un nombre existente
    CHECK(snapshotCountText(engine->state()) == "Cues (3)");

    // La paleta tiene ocho colores distintos y el indice 8 significa "fuera de la paleta".
    for (std::size_t i = 0; i < 8; ++i)
        CHECK(snapshotColourIndex(kSnapshotColours[i]) == static_cast<int>(i));
    CHECK(snapshotColourIndex(0xFF000001u) == 8);
}
