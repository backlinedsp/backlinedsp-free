// WS-188: el tope de las ganancias de host por el camino real del motor: AudioHost (rol motor) con el dispositivo
// simulado en modo manual. Las órdenes con +1000 dB o no finitas se rechazan y el audio no cambia ni una muestra; una
// sesión guardada con ganancias absurdas (canal, envío y snapshot) se lee con parseSession, carga saturada a +6 dB y
// la salida es finita, también tras recuperar el snapshot. Sin hardware ni ventanas. Nombres de TEST_CASE en ASCII.

#include "Ws056Support.h"
#include "backlinedsp/session/SessionIo.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using Catch::Approx;

namespace
{
constexpr std::size_t kSettledFrom = 640; // 10 bloques de 64: la rampa de 10 ms (480 muestras) ya terminó

std::function<float(int, std::int64_t)> constant(float value)
{
    return [value](int, std::int64_t) { return value; };
}

NodeId sendNode()
{
    return makeNodeId(NodeSpace::Host, 1);
}

/// ch1 (entrada 1 -> salida 1) con el envío nd1 post-fader al bus ch2 (mono, salida 2).
void channelWithSend(HostRig& rig)
{
    auto ch1 = channel(1, {1}, {1});
    ch1.sends.push_back(SendModel{sendNode(), ChannelId{2}, PluginId{}, false, 0.0f, false});
    auto bus = channel(2, {}, {2});
    bus.kind = ChannelKind::Bus;
    bus.busWidth = 1;
    rig.session.channels = {ch1, bus};
    rig.session.nextId = {3, 1, 1, 2};
}

std::size_t nonFiniteCount(const std::vector<float>& signal)
{
    std::size_t count = 0;
    for (const float x : signal)
        count += std::isfinite(x) ? 0u : 1u;
    return count;
}

float gainOf(float db)
{
    return static_cast<float>(std::pow(10.0, static_cast<double>(db) / 20.0));
}
} // namespace

TEST_CASE("ws188 host: orders above the maximum are rejected and the audio does not change", "[ws188][host]")
{
    RigOptions options;
    options.input = constant(0.25f);
    HostRig rig(options);
    channelWithSend(rig);
    REQUIRE(rig.start());
    rig.renderAll(10);
    const auto generation = rig.generation();

    for (const float absurd : {1000.0f, 6.5f, std::numeric_limits<float>::infinity()})
    {
        INFO("gainDb = " << absurd);
        ChannelSet fader;
        fader.channelId = ChannelId{1};
        fader.gainDb = absurd;
        const auto rejected = rig.apply(fader);
        REQUIRE(rejected.error.has_value());
        CHECK(rejected.error->code == ErrorCode::ProtocolBadMessage);
        SendSet send;
        send.channelId = ChannelId{1};
        send.nodeId = sendNode();
        send.gainDb = absurd;
        const auto rejectedSend = rig.apply(send);
        REQUIRE(rejectedSend.error.has_value());
        CHECK(rejectedSend.error->code == ErrorCode::ProtocolBadMessage);
        CHECK(rig.session.channels[0].gainDb == 0.0f);
        CHECK(rig.session.channels[0].sends[0].gainDb == 0.0f);

        const auto out = rig.renderAll(20);
        for (const auto& lane : out)
        {
            CHECK(nonFiniteCount(lane) == 0);
            for (std::size_t i = 0; i < lane.size(); ++i)
                if (lane[i] != 0.25f) // 0 dB: la entrada bit a bit, en el canal y en el bus
                {
                    FAIL_CHECK("muestra " << i << " = " << lane[i]);
                    break;
                }
        }
    }
    CHECK(rig.generation() == generation);

    // El máximo sí entra: +6 dB.
    ChannelSet top;
    top.channelId = ChannelId{1};
    top.gainDb = 6.0f;
    REQUIRE(rig.apply(top).ok());
    const auto out = rig.renderAll(30);
    CHECK(out[0].back() == Approx(0.25f * gainOf(6.0f)).epsilon(1e-5));
    CHECK(out[1].back() == Approx(0.25f * gainOf(6.0f)).epsilon(1e-5)); // el envío post-fader sigue al fader
}

TEST_CASE("ws188 host: a session saved with absurd gains loads saturated and the output stays finite",
          "[ws188][host][session]")
{
    RigOptions options;
    options.input = constant(0.25f);
    HostRig rig(options);
    channelWithSend(rig);
    Snapshot cue;
    cue.id = SnapshotId{1};
    cue.name = "Cue absurdo";
    cue.channels = {{ChannelId{1}, 0.0f, false}, {ChannelId{2}, 0.0f, false}};
    cue.sends = {{sendNode(), 0.0f, false}};
    rig.session.snapshots = {cue};
    rig.session.nextId = {3, 1, 2, 2};

    // La sesión como la escribiría alguien a mano: +1000 dB en el fader, 1e30 en el envío y +1000 / 1e300 (cabe en un
    // double, no en un float) en el snapshot. El resto, el archivo que escribe el motor.
    auto document = nlohmann::ordered_json::parse(serializeSession(rig.session));
    document["channels"][0]["gainDb"] = 1000.0;
    document["channels"][0]["sends"][0]["gainDb"] = 1.0e30;
    document["snapshots"][0]["channels"]["ch1"]["gainDb"] = 1000.0;
    document["snapshots"][0]["sends"]["nd1"]["gainDb"] = 1.0e300;
    const auto parsed = parseSession(document.dump());
    REQUIRE(parsed.session.has_value());
    int warnings = 0;
    for (const auto& issue : parsed.issues)
        warnings += issue.code == "session.gainOutOfRange" ? 1 : 0;
    CHECK(warnings == 4);
    rig.session = *parsed.session;
    CHECK(rig.session.channels[0].gainDb == 6.0f);
    CHECK(rig.session.channels[0].sends[0].gainDb == 6.0f);

    REQUIRE(rig.start());
    auto out = rig.renderAll(30);
    const float fader = 0.25f * gainOf(6.0f);
    CHECK(nonFiniteCount(out[0]) == 0);
    CHECK(nonFiniteCount(out[1]) == 0);
    CHECK(out[0].back() == Approx(fader).epsilon(1e-5));
    CHECK(out[1].back() == Approx(fader * gainOf(6.0f)).epsilon(1e-5)); // envío a +6 tras el fader a +6

    // Bajar el fader y recuperar el snapshot (guardado con +1000 y +inf): vuelve a +6, finito.
    ChannelSet down;
    down.channelId = ChannelId{1};
    down.gainDb = -12.0f;
    REQUIRE(rig.apply(down).ok());
    rig.renderAll(30);
    REQUIRE(rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    CHECK(rig.session.channels[0].gainDb == 6.0f);
    CHECK(rig.session.channels[0].sends[0].gainDb == 6.0f);
    out = rig.renderAll(30);
    for (const auto& lane : out)
        CHECK(nonFiniteCount(lane) == 0);
    CHECK(out[0][kSettledFrom] == Approx(fader).epsilon(1e-5));
    CHECK(out[0].back() == Approx(fader).epsilon(1e-5));
    CHECK(out[1].back() == Approx(fader * gainOf(6.0f)).epsilon(1e-5));
}
