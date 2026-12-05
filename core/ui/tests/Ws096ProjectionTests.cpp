// WS-096: la proyección del documento de estado lleva los flags `boolean` y `discrete` a ParamView y el mini-panel
// estricto no elige el interruptor de un plugin con los parámetros que publica el motor para TestPlugin (Gain
// continuo, Mode de 3 valores, Enabled interruptor, Bypass del host). Sin red ni motor: el documento reproduce lo que
// escribe StateDocument. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/KeyParamsLogic.h"
#include "backlinedsp/ui/rack/PluginDetail.h"
#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using json = nlohmann::json;

namespace
{
json document()
{
    return json::parse(R"({
      "engine": {"audio": {"state": "running", "backend": "ASIO", "deviceName": "Volt", "sampleRate": 48000,
                           "bufferSize": 64}, "showLocked": false},
      "limits": {"channels": {"used": 1, "max": 4}, "pluginInstances": {"used": 1, "max": 5},
                 "remoteClients": {"used": 0, "max": null}},
      "session": {"id": "s96", "name": "P", "path": null, "dirty": false, "readOnly": false},
      "channelOrder": ["ch1"],
      "channels": {
        "ch1": {"name": "Voz", "color": "", "kind": "input", "busWidth": null, "in": [1], "out": [1], "gainDb": 0.0,
                "mute": false, "active": true, "chain": ["pl1"], "latencySamples": 0,
                "sends": [], "nodes": [], "routing": [], "shape": "linear"}
      },
      "plugins": {
        "pl1": {"label": "Test", "bypass": false, "active": true, "missing": false, "hasEditor": false,
                "latencySamples": 0, "instance": "ready", "nonFiniteBlocks": 0, "thumbnail": null,
                "ref": {"format": "VST3", "uid": "u1", "name": "Test", "vendor": "V", "version": "1"},
                "paramOrder": [1004, 1003, 1002, 1001],
                "params": {
                  "1004": {"name": "Bypass", "value": 0.0, "text": "Off", "unit": "", "default": 0.0, "steps": 2,
                           "flags": ["automatable", "discrete", "boolean", "bypass"], "gesture": null},
                  "1003": {"name": "Enabled", "value": 1.0, "text": "On", "unit": "", "default": 1.0, "steps": 2,
                           "flags": ["automatable", "discrete", "boolean"], "gesture": null},
                  "1002": {"name": "Mode", "value": 0.0, "text": "Clean", "unit": "", "default": 0.0, "steps": 3,
                           "flags": ["automatable", "discrete"], "gesture": null},
                  "1001": {"name": "Gain", "value": 0.5, "text": "0.0 dB", "unit": "dB", "default": 0.5, "steps": 0,
                           "flags": ["automatable"], "gesture": null}
                }}
      },
      "snapshotOrder": [], "snapshots": {}, "activeSnapshot": null,
      "editors": {}, "scanner": {"running": false}, "clients": [], "control": {}
    })");
}

ProjectedState project(const json& doc)
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{10, doc.dump()}));
    return mirror.project(kReferenceLimits);
}

const ParamView* find(const PluginDetail& detail, const char* name)
{
    for (const auto& p : detail.params)
        if (p.name == name)
            return &p;
    return nullptr;
}
} // namespace

TEST_CASE("ws096 projection: los flags boolean y discrete llegan a ParamView", "[ws096][projection]")
{
    const auto projected = project(document());
    const auto it = projected.details.find(1);
    REQUIRE(it != projected.details.end());
    const auto* enabled = find(it->second, "Enabled");
    const auto* mode = find(it->second, "Mode");
    const auto* gain = find(it->second, "Gain");
    REQUIRE(enabled != nullptr);
    REQUIRE(mode != nullptr);
    REQUIRE(gain != nullptr);
    CHECK(enabled->boolean);
    CHECK(enabled->discrete);
    CHECK(enabled->steps == 2);
    CHECK(paramIsBoolean(*enabled));
    CHECK_FALSE(mode->boolean);
    CHECK(mode->discrete);
    CHECK_FALSE(paramIsBoolean(*mode));
    CHECK_FALSE(paramIsDiscrete(*gain));
}

TEST_CASE("ws096 projection: el mini-panel estricto no elige el interruptor del plugin", "[ws096][projection]")
{
    const auto projected = project(document());
    const auto it = projected.details.find(1);
    REQUIRE(it != projected.details.end());
    const auto ids = chooseKeyParams(it->second.params);
    // Gain y Mode; el Bypass del host nunca; Enabled sólo entraría por el mínimo de dos si faltara otro.
    REQUIRE(ids.size() == 2);
    for (const auto id : ids)
    {
        const ParamView* chosen = nullptr;
        for (const auto& q : it->second.params)
            if (q.id == id)
                chosen = &q;
        REQUIRE(chosen != nullptr);
        CHECK_FALSE(paramIsBoolean(*chosen));
    }
}
