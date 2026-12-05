// WS-050 (a): el botón de pánico con el AudioHost real (dispositivo simulado en modo manual, TestPlugin y FakePlugin):
// AudioHost::setPanic deja en seco todos los inserts de la sesión sin recompilar, y un snapshot.recall durante el
// pánico se aplica por debajo (parámetros incluidos) y suena al salir. Sin hardware. Nombres ASCII.

#include "Ws056Support.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using Catch::Approx;

TEST_CASE("ws050 host: panic bypasses every insert and a recall applies underneath", "[ws050][host][panic]")
{
    RigOptions options;
    options.input = [](int, std::int64_t) { return 0.5f; };
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1}), channel(2, {2}, {2}, {2})};
    rig.session.plugins = {pluginModel(1, testPluginRef()), pluginModel(2, fakeRef(kFakeDelay64))};
    Snapshot snapshot;
    snapshot.id = SnapshotId{1};
    snapshot.name = "A";
    snapshot.plugins = {{PluginId{1}, false, {{ParamId{1001}, testGainNormalized(-6.0f)}}}};
    rig.session.snapshots = {snapshot};
    rig.session.nextId = {3, 3, 2, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
    REQUIRE(rig.host->instanceStatus(PluginId{2}) == InstanceStatus::Ready);
    REQUIRE(rig.apply(ParamSet{PluginId{1}, ParamId{1001}, testGainNormalized(-12.0f)}).ok());
    auto out = rig.renderAll(10);
    CHECK(out[0].back() == Approx(0.5f * std::pow(10.0f, -12.0f / 20.0f)).margin(1e-4));
    CHECK(out[1].back() == Approx(0.5f));
    const auto generation = rig.generation();

    rig.host->setPanic(true);
    CHECK(rig.graphImpl().panic());
    out = rig.renderAll(10);
    CHECK(out[0].back() == 0.5f); // seco exacto
    CHECK(out[1].back() == 0.5f);
    CHECK(rig.generation() == generation); // sin recompilar

    REQUIRE(rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    out = rig.renderAll(10);
    CHECK(rig.graphImpl().panic()); // el recall no lo quita
    CHECK(out[0].back() == 0.5f);   // y el plugin sigue en seco

    rig.host->setPanic(false);
    out = rig.renderAll(10);
    CHECK(out[0].back() == Approx(0.5f * std::pow(10.0f, -6.0f / 20.0f)).margin(1e-4)); // el recall, al salir
    CHECK(out[1].back() == Approx(0.5f));
    CHECK(rig.generation() == generation);
    CHECK_FALSE(rig.session.plugins[0].bypass); // la sesión no cambió por el pánico
}
