// WS-196: el motor con un canal cuyo patch apunta a una entrada o una salida que el dispositivo no tiene (la sesión del
// usuario: dispositivo de 2 entradas y 2 salidas, ch3 con in [3] y out [3]). El grafo compila (avisa
// MissingPhysicalChannel y no rechaza el canal), el hilo de audio lee silencio por la entrada ausente y no escribe en
// la salida ausente (PlanExecutor: readPhysicalInputs/writePhysicalOutputs comprueban el canal contra
// numInputs/numOutputs), los demás canales siguen bit a bit y re-patchear o quitar el canal funciona. Dispositivo
// simulado 2x2 en modo manual (HostRig de WS-056), sin hardware ni ventanas. Nombres de TEST_CASE sólo ASCII (ctest en
// Windows).

#include "Ws056Support.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

using namespace backlinedsp;
using namespace backlinedsp::ws056;

namespace
{
std::size_t mismatchesFrom(const std::vector<float>& out, int channel, std::int64_t start)
{
    std::size_t bad = 0;
    for (std::size_t i = 0; i < out.size(); ++i)
        if (out[i] != rampInput(channel, start + static_cast<std::int64_t>(i)))
            ++bad;
    return bad;
}

bool allZero(const std::vector<float>& v)
{
    return std::all_of(v.begin(), v.end(), [](float x) { return x == 0.0f; });
}

bool allFinite(const std::vector<std::vector<float>>& outs)
{
    for (const auto& v : outs)
        if (!std::all_of(v.begin(), v.end(), [](float x) { return std::isfinite(x); }))
            return false;
    return true;
}
} // namespace

TEST_CASE("ws196 host: the owner session with ch3 on input 3 and output 3 of a 2x2 device renders silence",
          "[ws196][host][render]")
{
    HostRig rig; // dispositivo simulado de 2 entradas y 2 salidas (RigOptions por defecto)
    REQUIRE(rig.rigOptions().inputs == 2);
    REQUIRE(rig.rigOptions().outputs == 2);
    rig.session.channels = {channel(1, {}, {1}), channel(2, {}, {2}), channel(3, {3}, {3})};
    rig.session.nextId.ch = 4;
    REQUIRE(rig.start());
    CHECK_FALSE(rig.hasNotice("audio.channelRejected")); // un puerto ausente no es un canal inválido

    const auto out = rig.renderAll(32);
    REQUIRE(out.size() == 2);
    CHECK(allFinite(out));
    CHECK(allZero(out[0])); // ch1 y ch2 no tienen entrada; ch3 lee la entrada 3, que no existe: silencio
    CHECK(allZero(out[1]));
}

TEST_CASE("ws196 host: a channel on missing ports does not disturb the others and can be repatched and removed",
          "[ws196][host][render]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1}), channel(2, {2}, {2}), channel(3, {3}, {3})};
    rig.session.plugins = {pluginModel(1, fakeRef(kFakeDelay64))};
    rig.session.channels[2].chain.push_back(PluginId{1}); // con un plugin en la cadena del canal sin puertos
    rig.session.nextId = {4, 2, 1, 1};
    REQUIRE(rig.start());
    CHECK_FALSE(rig.hasNotice("audio.channelRejected"));

    // ch1 y ch2 suenan bit a bit (entrada n -> salida n); ch3 no suma nada.
    rig.render(4);
    auto start = rig.sim->samplePosition();
    auto out = rig.renderAll(16);
    CHECK(allFinite(out));
    CHECK(mismatchesFrom(out[0], 1, start) == 0);
    CHECK(mismatchesFrom(out[1], 2, start) == 0);

    // Re-patchear ch3 a una entrada y una salida que existen: suena (entrada 2 a la salida 1, con su retardo de 64).
    ChannelSet repatch;
    repatch.channelId = ChannelId{3};
    repatch.in = std::vector<int>{2};
    repatch.out = std::vector<int>{1};
    REQUIRE(rig.apply(repatch).ok());
    for (int i = 0; i < 8; ++i)
    {
        rig.render(2);
        rig.tick();
    }
    start = rig.sim->samplePosition();
    out = rig.renderAll(16);
    CHECK(allFinite(out));
    CHECK(mismatchesFrom(out[0], 1, start) > 0); // la salida 1 lleva ahora ch1 + ch3
    CHECK(mismatchesFrom(out[1], 2, start) == 0);

    // Volver a puertos ausentes (como al desenchufar un ampliador): silencio otra vez, sin excepciones.
    ChannelSet missing;
    missing.channelId = ChannelId{3};
    missing.in = std::vector<int>{3};
    missing.out = std::vector<int>{4};
    REQUIRE(rig.apply(missing).ok());
    for (int i = 0; i < 8; ++i)
    {
        rig.render(2);
        rig.tick();
    }
    start = rig.sim->samplePosition();
    out = rig.renderAll(16);
    CHECK(allFinite(out));
    CHECK(mismatchesFrom(out[0], 1, start) == 0);
    CHECK(mismatchesFrom(out[1], 2, start) == 0);

    // Quitar el canal: el resto sigue igual.
    REQUIRE(rig.apply(ChannelRemove{ChannelId{3}}).ok());
    for (int i = 0; i < 8; ++i)
    {
        rig.render(2);
        rig.tick();
    }
    start = rig.sim->samplePosition();
    out = rig.renderAll(16);
    CHECK(rig.session.channels.size() == 2);
    CHECK(mismatchesFrom(out[0], 1, start) == 0);
    CHECK(mismatchesFrom(out[1], 2, start) == 0);
}

TEST_CASE("ws196 host: a device with more channels makes the missing ports play without touching the session",
          "[ws196][host][render]")
{
    RigOptions options;
    options.inputs = 4;
    options.outputs = 4;
    HostRig rig(options); // «al volver el dispositivo con más canales, funciona sin tocar nada»
    rig.session.channels = {channel(3, {3}, {3})};
    rig.session.nextId.ch = 4;
    REQUIRE(rig.start());
    rig.render(4);
    const auto start = rig.sim->samplePosition();
    const auto out = rig.renderAll(16);
    REQUIRE(out.size() == 4);
    CHECK(mismatchesFrom(out[2], 3, start) == 0); // entrada 3 -> salida 3, bit a bit
    CHECK(allZero(out[0]));
    CHECK(allZero(out[1]));
    CHECK(allZero(out[3]));
}
