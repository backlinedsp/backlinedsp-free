// WS-081: "qué cambiará" y "cambios desde el recall" frente al estado real del motor. Dos pruebas sin red sobre la
// fixture ASCII `ws060a-state-full.json` (un `state.full` del motor con audio simulado) y dos contra el motor real en
// el propio proceso (EngineImpl con audio simulado, sin hardware ni ventanas). Nombres de TEST_CASE sólo ASCII.

#include "Ws060aFixtures.h"
#include "Ws060aSupport.h"
#include "backlinedsp/ui/rack/SnapshotDiffLogic.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"
#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws060a;
using json = nlohmann::json;

namespace
{
RackState projectFixture(const json& doc)
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{10, doc.dump()}));
    return projectRackState(mirror.project(kReferenceLimits), {});
}

/// Cuántos parámetros del snapshot `sn` difieren del valor vivo del documento, con la regla de tolerancia pública.
int rawParamDifferences(const json& doc, const std::string& sn)
{
    int count = 0;
    for (const auto& [plugin, saved] : doc["snapshots"][sn]["plugins"].items())
        for (const auto& [param, want] : saved["params"].items())
        {
            const auto& live = doc["plugins"][plugin]["params"][param];
            if (std::fabs(live["value"].get<float>() - want.get<float>()) >= paramTolerance(live["steps"].get<int>()))
                ++count;
        }
    return count;
}
} // namespace

TEST_CASE("ws081 proj: el estado real del motor da Que cambiara con trim, bypass y parametros", "[ws081][projection]")
{
    const auto doc = fixture();
    const auto rack = projectFixture(doc);
    REQUIRE(rack.snapshots.size() == 1);
    REQUIRE(rack.activeSnapshotIndex == 0);

    // Lo guardado y lo vivo llegan proyectados.
    const auto& saved = rack.snapshots[0].values;
    CHECK(saved.channels.size() == 4);
    CHECK(saved.plugins.size() == 2);
    CHECK(rack.live.channels.size() == 5);
    CHECK(rack.live.plugins.size() == 2);
    REQUIRE_FALSE(rack.live.plugins[0].params.empty());
    CHECK_FALSE(rack.live.plugins[0].params[0].name.empty()); // el nombre sale del documento, no se inventa

    const auto diff = diffAgainstSnapshot(rack, 0);
    // ch1 guarda +1,5 dB y vive a 0; ch3 y ch4 coinciden; pl2 guarda bypass y vive sin él.
    CHECK(diff.trims == 1);
    CHECK(diff.mutes == 0);
    CHECK(diff.bypasses == 1);
    CHECK(diff.params == rawParamDifferences(doc, "sn1"));
    CHECK(diff.sends == 0);
    CHECK(diff.absent == 0);
    CHECK(diff.total == diff.trims + diff.bypasses + diff.params);
    REQUIRE_FALSE(diff.channels.empty());
    CHECK(diff.channels[0].channel == ChannelId{1});
    CHECK(chipTexts(diff.channels[0])[0] == "fader +1,5 dB");
    CHECK(recallButtonText(diff.total) == "Recall (" + std::to_string(diff.total) + " cambios)");
}

TEST_CASE("ws081 proj: igualar el documento al snapshot deja la lista vacia", "[ws081][projection]")
{
    auto doc = fixture();
    // El estado vivo pasa a ser exactamente lo que guarda sn1.
    for (const auto& [id, c] : doc["snapshots"]["sn1"]["channels"].items())
    {
        doc["channels"][id]["gainDb"] = c["gainDb"];
        doc["channels"][id]["mute"] = c["mute"];
    }
    for (const auto& [id, p] : doc["snapshots"]["sn1"]["plugins"].items())
    {
        doc["plugins"][id]["bypass"] = p["bypass"];
        for (const auto& [param, value] : p["params"].items())
            doc["plugins"][id]["params"][param]["value"] = value;
    }
    const auto rack = projectFixture(doc);
    const auto diff = diffAgainstSnapshot(rack, 0);
    CHECK(diff.empty());
    CHECK(recallButtonText(diff.total) == "Recall");

    // Y un plugin que desaparece de la sesion pero sigue en el snapshot (hueco hasta que el motor lo pode).
    doc["plugins"].erase("pl1");
    for (auto& [id, c] : doc["channels"].items())
        if (c.contains("chain"))
        {
            json chain = json::array();
            for (const auto& p : c["chain"])
                if (p != "pl1")
                    chain.push_back(p);
            c["chain"] = chain;
        }
    const auto without = projectFixture(doc);
    const auto missing = diffAgainstSnapshot(without, 0);
    CHECK(missing.absent >= 1);
    CHECK_FALSE(missing.missing.empty());
}

TEST_CASE("ws081 sim: guardar, tocar en directo y actualizar contra el motor real", "[ws081][protocol]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    const auto count = rig.source.state().snapshots.size();
    REQUIRE(rig.source.saveSnapshot("Prueba WS081") == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().snapshots.size() == count + 1; }));
    const int active = rig.source.state().activeSnapshotIndex;
    REQUIRE(active == static_cast<int>(count));
    // Recién guardado: el snapshot es el estado vivo, sin cambios.
    CHECK(diffAgainstSnapshot(rig.source.state(), active).empty());

    // Se toca el trim y el mute del primer canal en directo.
    const auto channel = rig.source.state().channels[0].id;
    const float gain = rig.source.state().channels[0].gainDb;
    REQUIRE(rig.source.setTrimDb(channel, gain + 2.0f) == CommandResult::Ok);
    REQUIRE(rig.source.setMute(channel, true) == CommandResult::Ok);
    REQUIRE(rig.waitFor(
        [&] { return diffAgainstSnapshot(rig.source.state(), rig.source.state().activeSnapshotIndex).total == 2; }));
    const auto since = diffAgainstSnapshot(rig.source.state(), rig.source.state().activeSnapshotIndex);
    CHECK(since.mutes == 1);
    CHECK(since.trims == 1);
    // El snapshot guarda el valor viejo: aplicarlo restaura -2 dB y quita el mute.
    CHECK(chipTexts(since.channels[0])[1] == "fader −2,0 dB");

    // Actualizar con estos cambios los absorbe.
    const auto id = rig.source.state().snapshots[static_cast<std::size_t>(active)].id;
    REQUIRE(rig.source.updateSnapshot(id) == CommandResult::Ok);
    REQUIRE(rig.waitFor(
        [&] { return diffAgainstSnapshot(rig.source.state(), rig.source.state().activeSnapshotIndex).empty(); }));
}

TEST_CASE("ws081 sim: el recall del motor deja el estado vivo igual al snapshot y sin cambios", "[ws081][protocol]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    REQUIRE(rig.source.saveSnapshot("A") == CommandResult::Ok);
    REQUIRE(rig.waitFor(
        [&] { return rig.source.state().snapshots.size() >= 1 && rig.source.state().activeSnapshotIndex >= 0; }));
    const auto idA = rig.source.state().snapshots[static_cast<std::size_t>(rig.source.state().activeSnapshotIndex)].id;

    const auto channel = rig.source.state().channels[0].id;
    REQUIRE(rig.source.setTrimDb(channel, 4.0f) == CommandResult::Ok);
    REQUIRE(rig.source.saveSnapshot("B") == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().snapshots.size() >= 2; }));

    // Con B activo, el "Que cambiara" de A es exactamente el trim de vuelta (y nada mas que el motor haya guardado).
    const int indexA = indexOfSnapshot(rig.source.state(), idA);
    REQUIRE(indexA >= 0);
    REQUIRE(rig.waitFor([&] { return diffAgainstSnapshot(rig.source.state(), indexA).trims >= 1; }));
    const auto before = diffAgainstSnapshot(rig.source.state(), indexA);
    CHECK(before.total > 0);

    REQUIRE(rig.source.recallSnapshot(idA) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().activeSnapshotIndex == indexA; }));
    REQUIRE(rig.waitFor([&] { return diffAgainstSnapshot(rig.source.state(), indexA).empty(); }));
}
