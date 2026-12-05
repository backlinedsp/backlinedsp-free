// WS-186: el mínimo de fader y envío es silencio por el camino real del motor: AudioHost (rol motor) con el dispositivo
// simulado en modo manual y las órdenes tal como llegan del protocolo (ChannelSet, SendSet, SnapshotRecall). A -60 dB
// (lo que manda el fader abajo del todo y la interfaz rotula «−∞») la salida es 0 exacto; a -59,9 dB sigue sonando; la
// sesión guarda -60 tal cual (sin cambio de formato). Sin hardware ni ventanas. Nombres de TEST_CASE en ASCII.

#include "Ws056Support.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <functional>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using Catch::Approx;

namespace
{
constexpr float kFloorDb = -60.0f;
constexpr float kJustAboveDb = -59.9f;
constexpr std::size_t kSettledFrom = 640; // 10 bloques de 64: la rampa de 10 ms (480 muestras) ya terminó

std::function<float(int, std::int64_t)> constant(float value)
{
    return [value](int, std::int64_t) { return value; };
}

/// Muestras distintas de 0,0f desde `from`.
std::size_t nonZeroFrom(const std::vector<float>& signal, std::size_t from)
{
    std::size_t count = 0;
    for (std::size_t i = from; i < signal.size(); ++i)
        if (signal[i] != 0.0f)
            ++count;
    return count;
}

NodeId sendNode()
{
    return makeNodeId(NodeSpace::Host, 1);
}

/// ch1 (entrada 1 -> salida 1) con el envío nd1 al bus ch2 (mono, salida 2).
void channelWithSend(HostRig& rig, bool preFader)
{
    auto ch1 = channel(1, {1}, {1});
    ch1.sends.push_back(SendModel{sendNode(), ChannelId{2}, PluginId{}, preFader, 0.0f, false});
    auto bus = channel(2, {}, {2});
    bus.kind = ChannelKind::Bus;
    bus.busWidth = 1;
    rig.session.channels = {ch1, bus};
    rig.session.nextId = {3, 1, 1, 2};
}

float gainOf(float db)
{
    return static_cast<float>(std::pow(10.0, static_cast<double>(db) / 20.0));
}
} // namespace

TEST_CASE("ws186 host: channel.set at the floor silences the channel and keeps -60 in the session", "[ws186][host]")
{
    RigOptions options;
    options.input = constant(0.5f);
    HostRig rig(options);
    channelWithSend(rig, false);
    REQUIRE(rig.start());
    auto out = rig.renderAll(10);
    CHECK(out[0].back() == Approx(0.5f));
    CHECK(out[1].back() == Approx(0.5f));
    const auto generation = rig.generation();

    ChannelSet floor;
    floor.channelId = ChannelId{1};
    floor.gainDb = kFloorDb;
    REQUIRE(rig.apply(floor).ok());
    CHECK(rig.session.channels[0].gainDb == kFloorDb); // el valor guardado y publicado no cambia: -60
    out = rig.renderAll(30);
    CHECK(nonZeroFrom(out[0], kSettledFrom) == 0);
    CHECK(nonZeroFrom(out[1], kSettledFrom) == 0); // el envío post-fader sigue al fader
    CHECK(rig.generation() == generation);         // un control: sin recompilar

    ChannelSet above = floor;
    above.gainDb = kJustAboveDb;
    REQUIRE(rig.apply(above).ok());
    out = rig.renderAll(30);
    CHECK(out[0].back() == Approx(0.5f * gainOf(kJustAboveDb)).epsilon(1e-4));
    CHECK(out[1].back() == Approx(0.5f * gainOf(kJustAboveDb)).epsilon(1e-4));
    CHECK(nonZeroFrom(out[0], kSettledFrom) == out[0].size() - kSettledFrom);
}

TEST_CASE("ws186 host: send.set at the floor silences the bus and leaves the channel alone", "[ws186][host]")
{
    RigOptions options;
    options.input = constant(0.5f);
    HostRig rig(options);
    channelWithSend(rig, false);
    REQUIRE(rig.start());
    rig.renderAll(10);

    SendSet floor;
    floor.channelId = ChannelId{1};
    floor.nodeId = sendNode();
    floor.gainDb = kFloorDb;
    REQUIRE(rig.apply(floor).ok());
    CHECK(rig.session.channels[0].sends[0].gainDb == kFloorDb);
    auto out = rig.renderAll(30);
    CHECK(nonZeroFrom(out[1], kSettledFrom) == 0);
    CHECK(out[0].back() == 0.5f); // el canal, a 0 dB, no cambia (bit a bit)

    SendSet above = floor;
    above.gainDb = kJustAboveDb;
    REQUIRE(rig.apply(above).ok());
    out = rig.renderAll(30);
    CHECK(out[1].back() == Approx(0.5f * gainOf(kJustAboveDb)).epsilon(1e-4));
    CHECK(nonZeroFrom(out[1], kSettledFrom) == out[1].size() - kSettledFrom);
}

TEST_CASE("ws186 host: snapshot recall to the floor silences channel and send", "[ws186][host][recall]")
{
    RigOptions options;
    options.input = constant(0.5f);
    HostRig rig(options);
    channelWithSend(rig, true); // pre-fader: el envío sólo depende de su propio nivel
    Snapshot closed;
    closed.id = SnapshotId{1};
    closed.name = "Cerrado";
    closed.channels = {{ChannelId{1}, kFloorDb, false}, {ChannelId{2}, 0.0f, false}};
    closed.sends = {{sendNode(), kFloorDb, false}};
    rig.session.snapshots = {closed};
    rig.session.nextId = {3, 1, 2, 2};
    REQUIRE(rig.start());
    auto out = rig.renderAll(10);
    CHECK(out[0].back() == Approx(0.5f));
    CHECK(out[1].back() == Approx(0.5f));

    REQUIRE(rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    CHECK(rig.session.channels[0].gainDb == kFloorDb);
    CHECK(rig.session.channels[0].sends[0].gainDb == kFloorDb);
    out = rig.renderAll(30);
    CHECK(nonZeroFrom(out[0], kSettledFrom) == 0);
    CHECK(nonZeroFrom(out[1], kSettledFrom) == 0);
}
