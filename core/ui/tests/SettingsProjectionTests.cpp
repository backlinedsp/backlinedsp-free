// WS-061: proyección de `state.control` (dispositivo MIDI, learn y bindings) y de la respuesta de `control.devices`,
// sin red ni motor. Parte de la fixture real del motor con audio simulado (Ws060aFixtures.h). Nombres de TEST_CASE sólo
// ASCII.

#include "Ws060aFixtures.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"
#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using json = nlohmann::json;
using backlinedsp::ws060a::fixture;

namespace
{
ProjectedState project(const json& doc)
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{10, doc.dump()}));
    return mirror.project(kReferenceLimits);
}

Delta deltaOf(std::uint64_t revision, std::string path, DeltaOpKind kind, std::string value)
{
    Delta delta;
    delta.revision = revision;
    delta.ops.push_back({kind, std::move(path), std::move(value)});
    return delta;
}
} // namespace

TEST_CASE("ws061 proj: the real engine document without bindings gives an empty known ControlInfo",
          "[ws061][projection]")
{
    const auto p = project(fixture());
    CHECK(p.control.known);
    CHECK(p.control.midiDevice.empty());
    CHECK_FALSE(p.control.midiOpen);
    CHECK_FALSE(p.control.learnArmed);
    CHECK(p.control.lastError.empty()); // null en el documento
    CHECK(p.control.bindings.empty());
    // Llega entero a la vista Rack.
    CHECK(projectRackState(p, {}).control == p.control);
}

TEST_CASE("ws061 proj: state.control becomes ControlInfo with bindings in order and skips unreadable ones",
          "[ws061][projection]")
{
    auto doc = fixture();
    auto& control = doc["control"];
    control["midiOpen"] = true;
    control["learn"] = {{"armed", true}};
    control["lastError"] = "No se pudo abrir el puerto";
    control["map"]["midiDevice"] = "dev-1";
    control["map"]["bindingOrder"] = json::array({"bd2", "bd1", "bd3", "bd4", "bd5"});
    control["map"]["bindings"] = {
        {"bd1",
         {{"label", "Cancion 1"},
          {"source", "pc:1:5:b129"},
          {"action", {{"kind", "recallSnapshot"}, {"snapshot", "sn1"}}}}},
        {"bd2", {{"label", "Mute"}, {"source", "cc:*:7"}, {"action", {{"kind", "setMute"}, {"channel", "ch1"}}}}},
        {"bd3", {{"label", "Roto"}, {"source", "zz:9"}, {"action", {{"kind", "setMute"}, {"channel", "ch1"}}}}},
        {"bd4", {{"label", "Accion rara"}, {"source", "pc:1:1"}, {"action", {{"kind", "teleport"}}}}},
        {"bd5",
         {{"label", "Sin cue"}, {"source", "pc:1:2"}, {"action", {{"kind", "recallSnapshot"}, {"snapshot", "x"}}}}}};

    const auto p = project(doc);
    CHECK(p.control.midiDevice == "dev-1");
    CHECK(p.control.midiOpen);
    CHECK(p.control.learnArmed);
    CHECK(p.control.lastError == "No se pudo abrir el puerto");
    REQUIRE(p.control.bindings.size() == 2); // los tres ilegibles se saltan
    // Mismo orden que `bindingOrder`.
    CHECK(p.control.bindings[0].id == 2);
    CHECK(p.control.bindings[0].action.kind == ControlActionKind::SetMute);
    CHECK(p.control.bindings[0].source.channel == 0); // omni
    CHECK(p.control.bindings[1].id == 1);
    CHECK(p.control.bindings[1].label == "Cancion 1");
    CHECK(p.control.bindings[1].source.number == 5);
    CHECK(p.control.bindings[1].source.channel == 1);
    CHECK(p.control.bindings[1].source.bank == 129);
    CHECK(p.control.bindings[1].action.snapshot == SnapshotId{1});

    // Y la fila de la tabla sale de ahí: el binding manda sobre el disparador de sesión de sn1.
    const auto rack = projectRackState(p, {});
    const auto rows = snapshotBindingRows(rack);
    REQUIRE_FALSE(rows.empty());
    CHECK(rows[0].origin == SnapshotBindingRow::Origin::Binding);
    CHECK(rows[0].text == "PC 5 · canal 1 · banco 129");
}

TEST_CASE("ws061 proj: a delta on /control is applied, flagged and does not touch the Rack", "[ws061][projection]")
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{10, fixture().dump()}));

    const auto armed = mirror.applyDelta(deltaOf(11, "/control/learn/armed", DeltaOpKind::Replace, "true"));
    CHECK(armed.kind == DeltaApplied::Kind::Applied);
    CHECK(armed.control);
    CHECK_FALSE(armed.relevant); // el Rack no cambia: sólo Ajustes
    CHECK_FALSE(armed.details);
    CHECK_FALSE(armed.scanner);
    CHECK(mirror.project(kReferenceLimits).control.learnArmed);

    const auto added = mirror.applyDelta(
        deltaOf(12, "/control/map/bindings/bd1", DeltaOpKind::Add,
                R"({"label":"Cancion 1","source":"pc:1:7","action":{"kind":"recallSnapshot","snapshot":"sn1"}})"));
    CHECK(added.control);
    const auto order = mirror.applyDelta(deltaOf(13, "/control/map/bindingOrder", DeltaOpKind::Replace, R"(["bd1"])"));
    CHECK(order.control);
    const auto info = mirror.project(kReferenceLimits).control;
    REQUIRE(info.bindings.size() == 1);
    CHECK(info.bindings[0].source.number == 7);

    // Un delta de otra parte del documento no marca `control`.
    const auto other = mirror.applyDelta(deltaOf(14, "/session/dirty", DeltaOpKind::Replace, "true"));
    CHECK_FALSE(other.control);
}

TEST_CASE("ws061 proj: parseMidiDevices reads control.devices and skips entries without id", "[ws061][projection]")
{
    const auto devices = parseMidiDevices(
        R"({"devices":[{"id":"dev-1","name":"Controlador"},{"id":"dev-2"},{"name":"sin id"},{"id":""}]})");
    REQUIRE(devices.size() == 2);
    CHECK(devices[0].id == "dev-1");
    CHECK(devices[0].name == "Controlador");
    CHECK(devices[1].name == "dev-2"); // sin nombre se usa el id
    CHECK(parseMidiDevices("no es json").empty());
    CHECK(parseMidiDevices(R"({"devices":"x"})").empty());
    CHECK(parseMidiDevices("{}").empty());
}
