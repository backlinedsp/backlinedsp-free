// Tests de WS-202 con el AudioHost y el dispositivo simulado: `plugin.load {place}` es un solo cambio de grafo, un
// fallo no toca ni sesion ni audio, y quitar una rama no suma un camino seco (nivel de salida medido). Sin hardware ni
// ventanas. ASCII en los nombres (ctest en Windows).

#include "Ws056Support.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <cmath>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using Catch::Approx;

namespace
{
const Endpoint kPl1{EndpointKind::Plugin, 1};

PluginLoad parallelLoad(std::uint32_t anchor)
{
    PluginLoad command;
    command.channelId = ChannelId{1};
    command.ref = testPluginRef();
    command.place = PluginPlace{PluginPlace::Kind::ParallelWith, {EndpointKind::Plugin, anchor}};
    return command;
}

/// Renderiza hasta que cualquier transicion de grafo acabo y devuelve la ultima muestra de la salida 1.
float settledLevel(HostRig& rig)
{
    for (int i = 0; i < 6; ++i)
    {
        rig.render(8);
        rig.tick();
    }
    return rig.render(8).back();
}
} // namespace

TEST_CASE("engine: plugin load with place is one graph change", "[ws202][host]")
{
    RigOptions options;
    options.input = [](int, std::int64_t) { return 0.5f; };
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
    // pl1 a -6 dB: asi la rama procesada (0,25) y la seca (0,5) se distinguen en el nivel de salida.
    REQUIRE(rig.apply(ParamSet{PluginId{1}, ParamId{1001}, testGainNormalized(-6.0f)}).ok());
    const float level = 0.5f * std::pow(10.0f, -6.0f / 20.0f);
    CHECK(settledLevel(rig) == Approx(level).margin(1e-4));

    const auto generation = rig.generation();
    const auto added = rig.apply(parallelLoad(1));
    REQUIRE(added.ok());
    const auto data = nlohmann::json::parse(added.data);
    CHECK(data.at("nodeId") == "pl2");
    CHECK(data.at("joinId") == "pre"); // pl1 es el ultimo: la rama nueva sale a pre; annotatePluginLoad lo conserva
    CHECK(data.contains("latencySamples"));
    CHECK(rig.generation() == generation + 1); // una orden = un cambio de grafo
    CHECK(rig.session.channels[0].nodes.empty());
    CHECK(rig.host->instanceStatus(PluginId{2}) == InstanceStatus::Ready);

    // Dos ramas: la procesada a -6 dB mas la nueva a 0 dB (L + 0,5).
    CHECK(settledLevel(rig) == Approx(level + 0.5f).margin(1e-3));

    // Quitar la rama nueva vuelve a L: no queda un camino seco sumado a la otra rama.
    const auto removeGeneration = rig.generation();
    REQUIRE(rig.apply(PluginRemove{PluginId{2}}).ok());
    CHECK(rig.generation() == removeGeneration + 1);
    CHECK(rig.session.channels[0].nodes.empty());
    CHECK(rig.session.channels[0].routing.size() == 2);
    CHECK(settledLevel(rig) == Approx(level).margin(1e-4));
}

TEST_CASE("engine: failed place keeps graph session and instances", "[ws202][host]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    rig.render(4);
    const auto channels = rig.session.channels;
    const auto plugins = rig.session.plugins.size();
    const auto generation = rig.generation();
    const auto instances = test::TestPlugin::liveInstances();

    const auto failed = rig.apply(parallelLoad(99));
    REQUIRE_FALSE(failed.ok());
    CHECK(failed.error->code == ErrorCode::NotFoundNode);
    CHECK(rig.session.channels == channels);
    CHECK(rig.session.plugins.size() == plugins);
    CHECK(rig.session.nextId.pl == 2);
    CHECK(rig.session.nextId.nd == 1);
    CHECK(rig.generation() == generation);
    CHECK(test::TestPlugin::liveInstances() == instances);
}

TEST_CASE("engine: removing the only plugin of a branch into pre keeps the channel sounding", "[ws202][host]")
{
    RigOptions options;
    options.input = [](int, std::int64_t) { return 0.5f; };
    HostRig rig(options);
    auto ch1 = channel(1, {1}, {1}, {1});
    ch1.routing = {{{EndpointKind::In, 0}, kPl1, InputPort::Main},
                   {kPl1, {EndpointKind::Pre, 0}, InputPort::Main},
                   {{EndpointKind::OtherIn, 2}, {EndpointKind::Pre, 0}, InputPort::Main}};
    rig.session.channels = {ch1, channel(2, {2}, {2})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {3, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.apply(ParamSet{PluginId{1}, ParamId{1001}, testGainNormalized(-6.0f)}).ok());
    const float processed = 0.5f * std::pow(10.0f, -6.0f / 20.0f);
    CHECK(settledLevel(rig) == Approx(processed + 0.5f).margin(1e-3)); // rama procesada + la entrada de ch2

    REQUIRE(rig.apply(PluginRemove{PluginId{1}}).ok());
    CHECK(settledLevel(rig) == Approx(1.0f).margin(1e-3)); // entrada de ch1 puenteada + la de ch2: sigue sonando
}
