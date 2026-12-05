// WS-153 (fase c): proyección de `engine.audio.xruns` (desde cuándo, último corte, lastSeq) al estado de la UI, el
// intérprete de `audio.xrunLog` y el recorrido completo contra el motor real con audio simulado (el estado publica los
// cortes provocados, `audio.xrunLog` trae el historial, «Poner a cero» deja una marca y conserva lo anterior). Sin
// hardware, sin ventanas y sin entrada simulada. Nombres de TEST_CASE solo ASCII.

#include "Ws060aSupport.h"
#include "backlinedsp/ui/rack/CutsModel.h"
#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <chrono>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws060a;
using json = nlohmann::json;

namespace
{
json baseDocument()
{
    return json::parse(R"({
      "engine": {"audio": {"state": "running", "backend": "ASIO", "deviceName": "Volt", "sampleRate": 48000,
                           "bufferSize": 128, "effectiveBufferSize": 128, "measuredPeriodMs": 2.7,
                           "inputLatencySamples": 96, "outputLatencySamples": 96, "cpuLoad": 0.25,
                           "driverXruns": 1, "overruns": 0, "callbackGaps": 3},
                 "showLocked": false},
      "limits": {"channels": {"used": 0, "max": 4}, "pluginInstances": {"used": 0, "max": 5},
                 "remoteClients": {"used": 0, "max": null}},
      "session": {"id": "abc", "name": "Bar", "path": null, "dirty": false, "readOnly": false},
      "channelOrder": [], "channels": {}, "plugins": {}, "snapshots": {}, "snapshotOrder": []
    })");
}

ProjectedState project(const json& doc)
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{10, doc.dump()}));
    return mirror.project(kReferenceLimits);
}

const char* kXruns = R"({"total": 4, "overload": 1, "late": 2, "driver": 1, "startup": 3, "interruptions": 1,
    "since": {"atMs": 7000, "wallTimeMs": 1762978443120, "wallTime": "2026-11-12T21:04:03.120+01:00", "reason": "user"},
    "last": {"seq": 9, "type": "cut", "kind": "late", "source": "gap", "valueMs": 23.4, "periodMs": 5.333,
             "msSinceStreamStart": 220000.0, "driverXruns": 1, "atMs": 90000, "wallTimeMs": 1762978526000,
             "wallTime": "2026-11-12T21:05:26.000+01:00"},
    "lastSeq": 9})";

template <typename Rig> void pumpFor(Rig& rig, std::chrono::milliseconds duration)
{
    const auto deadline = std::chrono::steady_clock::now() + duration;
    while (std::chrono::steady_clock::now() < deadline)
        rig.pumpOnce();
}
} // namespace

TEST_CASE("ws153c projection: since, the last cut and lastSeq reach ProjectedState and the Rack io state",
          "[ws153c][projection]")
{
    auto doc = baseDocument();
    doc["engine"]["audio"]["xruns"] = json::parse(kXruns);
    const auto p = project(doc);
    REQUIRE(p.xrunSince.has_value());
    CHECK(p.xrunSince->reason == SinceReason::User);
    CHECK(p.xrunSince->wallTimeMs == 1'762'978'443'120);
    CHECK(p.xrunSince->wallTime == "2026-11-12T21:04:03.120+01:00");
    REQUIRE(p.xrunLast.has_value());
    CHECK(p.xrunLast->seq == 9);
    CHECK(p.xrunLast->type == CutEntryType::Cut);
    CHECK(p.xrunLast->kind == CutKind::Late);
    CHECK(p.xrunLast->source == "gap");
    CHECK(p.xrunLast->valueMs == 23.4);
    CHECK(p.xrunLast->periodMs == 5.333);
    CHECK(p.xrunLast->msSinceStreamStart == 220000.0);
    CHECK(p.xrunLast->driverXruns == 1);
    CHECK(p.xrunLast->wallTimeMs == 1'762'978'526'000);
    CHECK(p.xrunLastSeq == 9);

    const auto rack = projectRackState(p, {});
    const auto& cuts = rack.io.cuts;
    CHECK(cuts.known);
    CHECK(cuts.total == 4);
    CHECK(rack.io.xruns == 4); // el mismo número en la barra y en Dispositivo
    CHECK(cuts.overload == 1);
    CHECK(cuts.late == 2);
    CHECK(cuts.driver == 1);
    CHECK(cuts.startup == 3);
    CHECK(cuts.interruptions == 1);
    CHECK(cuts.lastSeq == 9);
    REQUIRE(cuts.since.has_value());
    CHECK(cuts.since->reason == SinceReason::User);
    REQUIRE(cuts.last.has_value());
    CHECK(cuts.last->kind == CutKind::Late);
    CHECK(rack.io.backend == "ASIO");
    // Un cambio de `last` o de `lastSeq` es un cambio de `io` (la barra y el panel se refrescan).
    auto other = p;
    other.xrunLastSeq = 10;
    CHECK(projectRackState(other, {}).io != rack.io);
}

TEST_CASE("ws153c projection: null since and last, unknown entry types and an engine without xruns",
          "[ws153c][projection]")
{
    auto doc = baseDocument();
    doc["engine"]["audio"]["xruns"] = json::parse(
        R"({"total": 0, "overload": 0, "late": 0, "driver": 0, "startup": 0, "interruptions": 0,
            "since": null, "last": null, "lastSeq": 0})");
    auto p = project(doc);
    CHECK_FALSE(p.xrunSince.has_value());
    CHECK_FALSE(p.xrunLast.has_value());
    CHECK(projectRackState(p, {}).io.cuts.known);
    CHECK(projectRackState(p, {}).io.cuts.total == 0);

    // `msSinceStreamStart` null = no se sabe (-1); un `last` que no es un corte se ignora.
    doc["engine"]["audio"]["xruns"]["last"] = json::parse(
        R"({"seq": 3, "type": "cut", "kind": "driver", "source": "driver", "valueMs": 0, "periodMs": 5.0,
            "msSinceStreamStart": null, "driverXruns": 2, "atMs": 5, "wallTimeMs": 6, "wallTime": "x"})");
    p = project(doc);
    REQUIRE(p.xrunLast.has_value());
    CHECK(p.xrunLast->kind == CutKind::Driver);
    CHECK(p.xrunLast->msSinceStreamStart == -1.0);
    doc["engine"]["audio"]["xruns"]["last"] = json::parse(R"({"seq": 3, "type": "mystery"})");
    CHECK_FALSE(project(doc).xrunLast.has_value());

    // Motor anterior a WS-153: sólo el total de respaldo; nada de desglose, desde ni último.
    auto legacy = baseDocument();
    legacy["engine"]["audio"]["overruns"] = 2;
    const auto lp = project(legacy);
    CHECK_FALSE(lp.xrunSince.has_value());
    CHECK_FALSE(lp.xrunLast.has_value());
    const auto rack = projectRackState(lp, {});
    CHECK_FALSE(rack.io.cuts.known);
    CHECK(rack.io.cuts.total == 5); // 2 + max(1, 3)
    CHECK(rack.io.xruns == 5);
    CHECK(rack.io.cuts.overload == 0);
}

TEST_CASE("ws153c projection: audio.xrunLog reply is read in order, skipping what it does not know",
          "[ws153c][projection]")
{
    CutsLogReply reply;
    CHECK_FALSE(parseCutsLogReply("no es json", reply));
    CHECK_FALSE(parseCutsLogReply(R"({"lastSeq": 3})", reply)); // sin `entries`
    const auto ok = parseCutsLogReply(R"({
      "entries": [
        {"seq": 3, "type": "cut", "kind": "overload", "source": "callback", "valueMs": 31.2, "periodMs": 5.333,
         "msSinceStreamStart": 4000.0, "driverXruns": 0, "atMs": 300, "wallTimeMs": 3000,
         "wallTime": "2026-11-12T21:07:42.000+01:00"},
        {"seq": 1, "type": "deviceOpened", "atMs": 100, "wallTimeMs": 1000, "wallTime": "2026-11-12T21:04:10.000+01:00",
         "backend": "ASIO", "device": "Focusrite USB ASIO", "sampleRate": 48000, "bufferSize": 128},
        {"seq": 2, "type": "reset", "reason": "user", "atMs": 200, "wallTimeMs": 2000, "wallTime": "x"},
        {"seq": 4, "type": "deviceLost", "backend": "ASIO", "device": "Focusrite USB ASIO", "reason": "se desconectó",
         "atMs": 400, "wallTimeMs": 4000, "wallTime": "x"},
        {"seq": 5, "type": "deviceRestored", "backend": "ASIO", "device": "Focusrite USB ASIO", "reason": null,
         "atMs": 500, "wallTimeMs": 5000, "wallTime": "x"},
        {"seq": 6, "type": "algo-nuevo"}],
      "lastSeq": 6, "dropped": 2, "droppedEvents": 1,
      "since": {"atMs": 200, "wallTimeMs": 2000, "wallTime": "x", "reason": "user"}, "capacity": 200})",
                                      reply);
    REQUIRE(ok);
    REQUIRE(reply.entries.size() == 5); // el tipo desconocido se salta
    CHECK(reply.entries[0].seq == 1);   // ordenadas por `seq`
    CHECK(reply.entries[0].type == CutEntryType::DeviceOpened);
    CHECK(reply.entries[0].device == "Focusrite USB ASIO");
    CHECK(reply.entries[0].sampleRate == 48000.0);
    CHECK(reply.entries[0].bufferSize == 128);
    CHECK(reply.entries[1].type == CutEntryType::Reset);
    CHECK(reply.entries[1].reason == "user");
    CHECK(reply.entries[2].kind == CutKind::Overload);
    CHECK(reply.entries[2].valueMs == 31.2);
    CHECK(reply.entries[3].type == CutEntryType::DeviceLost);
    CHECK(reply.entries[3].reason == "se desconectó");
    CHECK(reply.entries[4].type == CutEntryType::DeviceRestored);
    CHECK(reply.entries[4].reason.empty());
    CHECK(reply.lastSeq == 6);
    CHECK(reply.dropped == 2);
    CHECK(reply.droppedEvents == 1);
    CHECK(reply.capacity == 200);
    REQUIRE(reply.since.has_value());
    CHECK(reply.since->reason == SinceReason::User);
}

TEST_CASE("ws153c sim: the real engine publishes the cuts, audio.xrunLog returns them and a reset leaves a mark",
          "[ws153c][protocol][sim]")
{
    using namespace std::chrono_literals;
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    const auto& io = rig.source.state().io;
    REQUIRE(rig.waitFor([&] { return io.cuts.known && io.cuts.since.has_value(); }));
    CHECK(io.cuts.since->reason == SinceReason::Open);
    CHECK(io.cuts.total == 0);
    CHECK(io.cuts.last.has_value() == false);

    // Pasa la ventana de gracia de 2 s del arranque y provoca una sobrecarga de 60 ms (el periodo es de 1,3 ms).
    pumpFor(rig, 2600ms);
    REQUIRE(rig.sim.load()->injectFaults({{audio_detail::SimulatedFault::Kind::Overload, 0, 60}}) == 1);
    REQUIRE(rig.waitFor([&] { return io.cuts.overload >= 1 && io.cuts.last.has_value(); }));
    CHECK(io.xruns == io.cuts.total);
    CHECK(io.xruns >= 1);
    CHECK(io.cuts.last->wallTimeMs > 0);
    CHECK(io.cuts.lastSeq > 0);
    CHECK(io.cuts.since->reason == SinceReason::Open);

    // El historial: la marca de apertura, y el corte con su hora y duración.
    CHECK(rig.source.cutsLog().seq == 0);
    REQUIRE(rig.source.requestXrunLog(0) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.cutsLog().loaded; }));
    const auto log = rig.source.cutsLog();
    CHECK(log.ok);
    CHECK(log.droppedEvents == 0);
    REQUIRE_FALSE(log.entries.empty());
    CHECK(log.entries.front().type == CutEntryType::DeviceOpened);
    CHECK(log.entries.front().backend == "Simulated");
    const auto overload = std::find_if(log.entries.begin(), log.entries.end(), [](const CutEntry& e)
                                       { return e.type == CutEntryType::Cut && e.kind == CutKind::Overload; });
    REQUIRE(overload != log.entries.end());
    CHECK(overload->valueMs >= 50.0);
    CHECK(overload->wallTimeMs > 0);
    CHECK_FALSE(cuts::clockOf(overload->wallTime, true).empty());
    CHECK(log.lastSeq >= io.cuts.lastSeq);
    // La respuesta no sale como aviso general (no hay «outcome» de audio.xrunLog para la barra).
    CHECK(rig.outcomeOf("audio.xrunLog") == nullptr);

    // Poner a cero: contadores a cero, `since` del usuario, y el historial conserva lo anterior más una marca.
    const auto cutsBefore = log.entries.size();
    REQUIRE(rig.source.resetXruns() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return io.cuts.since.has_value() && io.cuts.since->reason == SinceReason::User; }));
    CHECK(io.cuts.total == 0);
    CHECK(io.xruns == 0);
    REQUIRE(rig.source.requestXrunLog(cuts::nextSinceSeq(rig.source.cutsLog())) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.cutsLog().entries.size() > cutsBefore; }));
    const auto after = rig.source.cutsLog();
    CHECK(after.entries.size() > cutsBefore);
    CHECK(std::any_of(after.entries.begin(), after.entries.end(),
                      [](const CutEntry& e) { return e.type == CutEntryType::Reset; }));
    CHECK(std::any_of(after.entries.begin(), after.entries.end(),
                      [](const CutEntry& e) { return e.type == CutEntryType::Cut && e.kind == CutKind::Overload; }));
    // Sin repetidos: los `seq` crecen estrictamente.
    for (std::size_t i = 1; i < after.entries.size(); ++i)
        CHECK(after.entries[i].seq > after.entries[i - 1].seq);
    const auto rows = cuts::historyRows(after.entries, cuts::HistoryFilter::SinceReset, false);
    REQUIRE_FALSE(rows.empty());
    CHECK(rows.back().text == "Contador puesto a cero"); // «desde el último cero» empieza en la marca
}

TEST_CASE("ws153c projection: the engine buffer and rate come from engine.audio, not from the session",
          "[ws153c][projection]")
{
    auto doc = baseDocument();
    doc["engine"]["audio"]["sampleRate"] = 44100;
    doc["engine"]["audio"]["bufferSize"] = 128;
    doc["engine"]["audio"]["effectiveBufferSize"] = 256;
    auto rack = projectRackState(project(doc), {});
    CHECK(rack.io.engineSampleRate == 44100.0);
    CHECK(rack.io.engineBufferSize == 256);
    doc["engine"]["audio"]["effectiveBufferSize"] = 0;
    rack = projectRackState(project(doc), {});
    CHECK(rack.io.engineBufferSize == 128); // sin el efectivo, el pedido al motor
}

TEST_CASE("ws153c projection: the UI shows what the engine says, since, last and the counters together",
          "[ws153c][projection]")
{
    // Sin defensas en la proyección: el motor publica `since`, `last` y los contadores juntos y la UI los enseña tal
    // cual.
    auto doc = baseDocument();
    doc["engine"]["audio"]["xruns"] = json::parse(kXruns);
    doc["engine"]["audio"]["xruns"]["since"]["wallTimeMs"] = 1'762'978'600'000; // posterior al último corte
    doc["engine"]["audio"]["xruns"]["since"]["reason"] = "user";
    const auto rack = projectRackState(project(doc), {});
    CHECK(rack.io.xruns == 4);
    CHECK(rack.io.cuts.total == 4);
    CHECK(rack.io.cuts.late == 2);
    CHECK(rack.io.cuts.since->reason == SinceReason::User);
}
