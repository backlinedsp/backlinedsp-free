// WS-114 (d): proyección de `state.control` para el modo Mapping, sin red ni motor: el último mensaje MIDI
// (`lastMessage`, WS-062), el estado de OSC y el detalle de las acciones `setParam` (plugin, parámetro, `min`, `max`,
// `inverted`), `setBypass` y `setMute`, que antes de este bloque sólo se leían por su tipo. Parte del documento real
// del motor con audio simulado (Ws060aFixtures.h). Nombres de TEST_CASE sólo ASCII.

#include "Ws060aFixtures.h"
#include "backlinedsp/ui/rack/MappingLogic.h"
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
} // namespace

TEST_CASE("ws114d proj: lastMessage becomes a MidiActivity and null or unknown kinds give none",
          "[ws114][ws114d][projection]")
{
    auto doc = fixture();
    CHECK_FALSE(project(doc).control.lastMessage.has_value()); // null en el documento
    doc["control"]["lastMessage"] = {
        {"kind", "controlChange"}, {"channel", 3}, {"number", 7}, {"value", 64}, {"ageMs", 12}};
    auto p = project(doc);
    REQUIRE(p.control.lastMessage.has_value());
    CHECK(p.control.lastMessage->kind == MidiSourceKind::ControlChange);
    CHECK(p.control.lastMessage->channel == 3);
    CHECK(p.control.lastMessage->number == 7);
    CHECK(p.control.lastMessage->value == 64);
    CHECK(p.control.lastMessage->ageMs == 12);
    CHECK(describeMidiActivity(*p.control.lastMessage) == "CC 7 · canal 3 · valor 64");

    doc["control"]["lastMessage"] = {{"kind", "note"}, {"channel", 10}, {"number", 36}, {"value", 100}, {"ageMs", 0}};
    CHECK(project(doc).control.lastMessage->kind == MidiSourceKind::Note);
    doc["control"]["lastMessage"] = {
        {"kind", "programChange"}, {"channel", 1}, {"number", 5}, {"value", 0}, {"ageMs", 0}};
    CHECK(project(doc).control.lastMessage->kind == MidiSourceKind::ProgramChange);
    doc["control"]["lastMessage"] = {{"kind", "sysex"}, {"channel", 1}, {"number", 5}, {"value", 0}, {"ageMs", 0}};
    CHECK_FALSE(project(doc).control.lastMessage.has_value());
}

TEST_CASE("ws114d proj: OSC state comes from the map and the live socket", "[ws114][ws114d][projection]")
{
    auto doc = fixture();
    auto p = project(doc);
    CHECK_FALSE(p.control.oscEnabled);
    CHECK_FALSE(p.control.oscOpen);
    CHECK(p.control.oscPort == 0);
    doc["control"]["map"]["osc"] = {{"enabled", true}, {"inPort", 9000}, {"outHost", ""}, {"outPort", 9001}};
    doc["control"]["oscOpen"] = true;
    doc["control"]["oscPort"] = 9000;
    p = project(doc);
    CHECK(p.control.oscEnabled);
    CHECK(p.control.oscOpen);
    CHECK(p.control.oscPort == 9000);
    // Y la tabla lo enseña como tres filas de sólo lectura
    const auto rows = buildMappingRows(projectRackState(p, {}));
    int osc = 0;
    for (const auto& r : rows)
        osc += r.kind == MappingRow::Kind::Osc ? 1 : 0;
    CHECK(osc == 3);
}

TEST_CASE("ws114d proj: setParam, setBypass and setMute bindings keep their targets and the range",
          "[ws114][ws114d][projection]")
{
    auto doc = fixture();
    auto& map = doc["control"]["map"];
    map["bindingOrder"] = json::array({"bd1", "bd2", "bd3", "bd4"});
    map["bindings"] = {
        {"bd1",
         {{"label", "Gain"},
          {"source", "cc:1:7"},
          {"action",
           {{"kind", "setParam"},
            {"node", "pl3"},
            {"param", "1001"},
            {"min", 0.25},
            {"max", 0.75},
            {"inverted", true}}}}},
        {"bd2", {{"label", "Byp"}, {"source", "note:10:40"}, {"action", {{"kind", "setBypass"}, {"node", "pl4"}}}}},
        {"bd3", {{"label", "Mute"}, {"source", "cc:*:8"}, {"action", {{"kind", "setMute"}, {"channel", "ch2"}}}}},
        {"bd4",
         {{"label", "Sin rango"},
          {"source", "cc:1:9"},
          {"action", {{"kind", "setParam"}, {"node", "pl3"}, {"param", "5"}}}}}};
    const auto p = project(doc);
    REQUIRE(p.control.bindings.size() == 4);
    const auto& gain = p.control.bindings[0].action;
    CHECK(gain.kind == ControlActionKind::SetParam);
    CHECK(gain.param.plugin == PluginId{3});
    CHECK(gain.param.param == ParamId{1001});
    CHECK(gain.min == 0.25f);
    CHECK(gain.max == 0.75f);
    CHECK(gain.inverted);
    CHECK(p.control.bindings[1].action.plugin == PluginId{4});
    CHECK(p.control.bindings[2].action.channel == ChannelId{2});
    CHECK(p.control.bindings[2].source.channel == 0);
    // Sin `min`, `max` ni `inverted` valen los de siempre
    const auto& plain = p.control.bindings[3].action;
    CHECK(plain.min == 0.0f);
    CHECK(plain.max == 1.0f);
    CHECK_FALSE(plain.inverted);
    CHECK(plain.param.param == ParamId{5});
}
