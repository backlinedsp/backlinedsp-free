// WS-073: la proyección del documento de estado lleva a cada slot el fabricante, el estado de la instancia, los bloques
// saneados y los metadatos de la miniatura, y la sesión da su id a la UI. Sin red ni motor. Nombres de TEST_CASE sólo
// ASCII (ctest en Windows).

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
      "limits": {"channels": {"used": 1, "max": 4}, "pluginInstances": {"used": 5, "max": 5},
                 "remoteClients": {"used": 0, "max": null}},
      "session": {"id": "sesion-73", "name": "Prueba", "path": null, "dirty": false, "readOnly": false},
      "channelOrder": ["ch1"],
      "channels": {
        "ch1": {"name": "Voz", "color": "", "kind": "input", "busWidth": null, "in": [1], "out": [1], "gainDb": 0.0,
                "mute": false, "active": true, "chain": ["pl1", "pl2", "pl3", "pl4", "pl5"], "latencySamples": 0,
                "sends": [], "nodes": [], "routing": [], "shape": "linear"}
      },
      "plugins": {
        "pl1": {"label": "EQ", "bypass": false, "active": true, "missing": false, "hasEditor": true,
                "latencySamples": 48, "instance": "ready", "nonFiniteBlocks": 0,
                "thumbnail": {"revision": 1761751200123, "width": 640, "height": 462, "source": "live"},
                "ref": {"format": "VST3", "uid": "u1", "name": "EQ", "vendor": "Tokyo Dawn Labs", "version": "1"},
                "paramOrder": [], "params": {}},
        "pl2": {"label": "AU lento", "bypass": false, "active": true, "missing": false, "hasEditor": false,
                "latencySamples": 0, "instance": "loading", "nonFiniteBlocks": 0, "thumbnail": null,
                "ref": {"format": "AU", "uid": "u2", "name": "AU lento", "vendor": "V", "version": "1"},
                "paramOrder": [], "params": {}},
        "pl3": {"label": "Roto", "bypass": false, "active": true, "missing": false, "hasEditor": false,
                "latencySamples": 0, "instance": "loadFailed", "nonFiniteBlocks": 0, "thumbnail": null,
                "ref": {"format": "CLAP", "uid": "u3", "name": "Roto", "vendor": "V", "version": "1"},
                "paramOrder": [], "params": {}},
        "pl4": {"label": "Satura", "bypass": true, "active": true, "missing": false, "hasEditor": true,
                "latencySamples": 0, "instance": "ready", "nonFiniteBlocks": 12,
                "thumbnail": {"revision": 5, "width": 320, "height": 240, "source": "catalog"},
                "ref": {"format": "CLAP", "uid": "u4", "name": "Satura", "vendor": "Calor", "version": "1"},
                "paramOrder": [], "params": {}},
        "pl5": {"label": "Sin instancia", "bypass": false, "active": false, "missing": false, "hasEditor": false,
                "latencySamples": 0, "instance": "none", "nonFiniteBlocks": 0, "thumbnail": null,
                "ref": {"format": "VST3", "uid": "u5", "name": "Sin instancia", "vendor": "V", "version": "1"},
                "paramOrder": [], "params": {}}
      },
      "snapshotOrder": [], "snapshots": {}, "activeSnapshot": null,
      "editors": {}, "scanner": {"running": false}, "clients": [], "control": {}
    })");
}

RackState rackOf(const json& doc)
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{10, doc.dump()}));
    const auto projected = mirror.project(kReferenceLimits);
    return projectRackState(projected, {});
}
} // namespace

TEST_CASE("ws073 projection: slots carry vendor, instance, sanitized blocks and thumbnail metadata",
          "[ws073][projection]")
{
    const auto rack = rackOf(document());
    CHECK(rack.sessionId == "sesion-73");
    REQUIRE(rack.channels.size() == 1);
    const auto& slots = rack.channels[0].slots;
    REQUIRE(slots.size() == 5);

    CHECK(slots[0].vendor == "Tokyo Dawn Labs");
    CHECK(slots[0].instance == SlotInstance::Ready);
    CHECK(slots[0].thumbnail.present());
    CHECK(slots[0].thumbnail.revision == 1761751200123ULL);
    CHECK(slots[0].thumbnail.width == 640);
    CHECK(slots[0].thumbnail.height == 462);
    CHECK(slots[0].thumbnail.live);

    CHECK(slots[1].instance == SlotInstance::Loading);
    CHECK_FALSE(slots[1].thumbnail.present());
    CHECK(slots[2].instance == SlotInstance::LoadFailed);

    CHECK(slots[3].nonFiniteBlocks == 12);
    CHECK(slots[3].bypass);
    CHECK(slots[3].thumbnail.present());
    CHECK_FALSE(slots[3].thumbnail.live); // `source: catalog`
    CHECK(slots[4].instance == SlotInstance::None);
    CHECK_FALSE(slots[4].pinned); // los fijados son de la UI, no del motor
}

TEST_CASE("ws073 projection: odd thumbnail and instance values fall back to no thumbnail and ready",
          "[ws073][projection]")
{
    auto doc = document();
    doc["plugins"]["pl1"]["thumbnail"] = {{"revision", 0}, {"width", 10}, {"height", 10}, {"source", "live"}};
    doc["plugins"]["pl2"]["instance"] = "algoNuevo";
    doc["plugins"]["pl3"].erase("instance");
    doc["plugins"]["pl4"]["nonFiniteBlocks"] = -3;
    const auto rack = rackOf(doc);
    const auto& slots = rack.channels[0].slots;
    CHECK_FALSE(slots[0].thumbnail.present());
    CHECK(slots[1].instance == SlotInstance::Ready);
    CHECK(slots[2].instance == SlotInstance::Ready);
    CHECK(slots[3].nonFiniteBlocks == 0);
}

TEST_CASE("ws073 projection: a thumbnail delta is a Rack change and moves the slot revision", "[ws073][projection]")
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{10, document().dump()}));
    Delta delta;
    delta.revision = 11;
    delta.ops = {{DeltaOpKind::Replace, "/plugins/pl1/thumbnail",
                  R"({"revision": 1761751200999, "width": 640, "height": 462, "source": "live"})"}};
    const auto applied = mirror.applyDelta(delta);
    CHECK(applied.kind == DeltaApplied::Kind::Applied);
    CHECK(applied.relevant); // el Rack debe repintar la tarjeta y pedir la imagen nueva
    const auto rack = projectRackState(mirror.project(kReferenceLimits), {});
    CHECK(rack.channels[0].slots[0].thumbnail.revision == 1761751200999ULL);

    delta.revision = 12;
    delta.ops = {{DeltaOpKind::Replace, "/plugins/pl1/thumbnail", "null"}};
    REQUIRE(mirror.applyDelta(delta).kind == DeltaApplied::Kind::Applied);
    CHECK_FALSE(projectRackState(mirror.project(kReferenceLimits), {}).channels[0].slots[0].thumbnail.present());
}
