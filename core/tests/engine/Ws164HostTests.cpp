// Tests de WS-164 en el motor (ADR-0013 dec. 6 y 8, D2 y D4): controles que main publica cuando un envío toma de un
// punto intermedio y sigue al fader (ganancia combinada, mute y solo, también en el recall) y solo efectivo de un
// grupo por la salida a bus. Funciones puras de RoutingControls.h y el camino real del motor: AudioHost (rol motor) con
// el dispositivo simulado en modo manual y las órdenes tal como llegan del protocolo. Sin hardware ni ventanas.
// Nombres de TEST_CASE en ASCII.

#include "Ws056Support.h"
#include "backlinedsp/session/RoutingControls.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <optional>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using Catch::Approx;

namespace
{
std::function<float(int, std::int64_t)> constant(float value)
{
    return [value](int, std::int64_t) { return value; };
}

float gainOf(float db)
{
    return static_cast<float>(std::pow(10.0, static_cast<double>(db) / 20.0));
}

NodeId sendNode()
{
    return makeNodeId(NodeSpace::Host, 1);
}

constexpr Endpoint kIn{EndpointKind::In, 0};

/// ch1 (entrada 1 -> salida 1) con el envío nd1 a -6 dB tomado de su ENTRADA (post: sigue al fader) hacia el bus
/// mono ch2 (salida 2).
void tapToBus(HostRig& rig, bool pre = false)
{
    auto ch1 = channel(1, {1}, {1});
    ch1.sends.push_back(SendModel{sendNode(), ChannelId{2}, PluginId{}, pre, -6.0f, false, kIn});
    auto bus = channel(2, {}, {2});
    bus.kind = ChannelKind::Bus;
    bus.busWidth = 1;
    rig.session.channels = {ch1, bus};
    rig.session.nextId = {3, 1, 1, 2};
}

std::optional<SendControl> publishedSend(HostRig& rig, NodeId id)
{
    for (const auto& send : rig.graphImpl().controls().sends)
        if (send.send == id)
            return send;
    return std::nullopt;
}

/// Primera muestra desde `from` que se aparta más de 1e-7 del valor de `from`.
std::size_t firstChange(const std::vector<float>& signal, std::size_t from = 0)
{
    for (std::size_t i = from; i < signal.size(); ++i)
        if (std::fabs(signal[i] - signal[from]) > 1e-7f)
            return i;
    return signal.size();
}
} // namespace

TEST_CASE("controls: post tap send follows channel gain and mute", "[ws164][host][controls]")
{
    SECTION("pure: effectiveSendControl")
    {
        SendModel send{sendNode(), ChannelId{2}, PluginId{}, false, -6.0f, false, kIn};
        CHECK(hasIntermediateTap(send));
        CHECK(followsChannelFader(send));
        auto control = effectiveSendControl(send, ChannelControl{ChannelId{1}, -3.0f, false});
        CHECK(control.send == sendNode());
        CHECK(control.gainDb == Approx(-9.0f));
        CHECK_FALSE(control.mute);
        CHECK(control.followsChannel); // el grafo le pone el tope de dos controles en serie (corrección tras el QA)
        send.gainDb = 6.0f;
        CHECK(effectiveSendControl(send, ChannelControl{ChannelId{1}, 6.0f, false}).gainDb == Approx(12.0f));
        send.gainDb = -6.0f;
        CHECK(effectiveSendControl(send, ChannelControl{ChannelId{1}, 0.0f, true}).mute); // mute (o solo) del canal
        send.mute = true;
        CHECK(effectiveSendControl(send, ChannelControl{ChannelId{1}, 0.0f, false}).mute);
        send.mute = false;
        // Fondo: cualquiera de las dos en -60 dB (o NaN) es silencio, aunque la otra suba.
        send.gainDb = -60.0f;
        CHECK(effectiveSendControl(send, ChannelControl{ChannelId{1}, 6.0f, false}).gainDb == -60.0f);
        send.gainDb = 0.0f;
        CHECK(effectiveSendControl(send, ChannelControl{ChannelId{1}, -60.0f, false}).gainDb == -60.0f);
        CHECK(effectiveSendControl(send, ChannelControl{ChannelId{1}, std::numeric_limits<float>::quiet_NaN(), false})
                  .gainDb == -60.0f);
        // Pre-fader, toma clásica o «pre»/«trim» como toma: sólo el nivel propio del envío.
        send.gainDb = -6.0f;
        send.pre = true;
        CHECK_FALSE(followsChannelFader(send));
        control = effectiveSendControl(send, ChannelControl{ChannelId{1}, -12.0f, true});
        CHECK(control.gainDb == -6.0f);
        CHECK_FALSE(control.mute);
        CHECK_FALSE(control.followsChannel); // un control normal: tope de +6 dB (WS-188)
        send.pre = false;
        for (const std::optional<Endpoint> classic :
             {std::optional<Endpoint>{}, std::optional<Endpoint>{Endpoint{EndpointKind::Pre, 0}},
              std::optional<Endpoint>{Endpoint{EndpointKind::Trim, 0}}})
        {
            send.from = classic;
            CHECK_FALSE(hasIntermediateTap(send));
            CHECK(effectiveSendControl(send, ChannelControl{ChannelId{1}, -12.0f, true}).gainDb == -6.0f);
        }
        send.from = Endpoint{EndpointKind::Plugin, 3};
        CHECK(followsChannelFader(send));
        send.from = Endpoint{EndpointKind::Node, 5};
        CHECK(followsChannelFader(send));
    }

    SECTION("host: the bus follows the channel fader through the tap")
    {
        RigOptions options;
        options.input = constant(0.5f);
        HostRig rig(options);
        tapToBus(rig);
        REQUIRE(rig.start());
        auto out = rig.renderAll(12);
        CHECK(out[0].back() == Approx(0.5f));
        CHECK(out[1].back() == Approx(0.5f * gainOf(-6.0f)));

        ChannelSet fader;
        fader.channelId = ChannelId{1};
        fader.gainDb = -12.0f;
        REQUIRE(rig.apply(fader).ok());
        out = rig.renderAll(12);
        CHECK(out[0].back() == Approx(0.5f * gainOf(-12.0f)));
        CHECK(out[1].back() == Approx(0.5f * gainOf(-18.0f))); // envío + canal
        const auto published = publishedSend(rig, sendNode());
        REQUIRE(published.has_value());
        CHECK(published->gainDb == Approx(-18.0f));
        CHECK(rig.session.channels[0].sends[0].gainDb == -6.0f); // la sesión (y los cues) guardan el del envío

        ChannelSet mute;
        mute.channelId = ChannelId{1};
        mute.mute = true;
        REQUIRE(rig.apply(mute).ok());
        out = rig.renderAll(12);
        CHECK(out[0].back() == 0.0f);
        CHECK(out[1].back() == 0.0f); // el mute del canal también calla el envío
        mute.mute = false;
        REQUIRE(rig.apply(mute).ok());

        // Pre-fader con la misma toma: independiente del fader del canal.
        SendSet pre;
        pre.channelId = ChannelId{1};
        pre.nodeId = sendNode();
        pre.pre = true;
        REQUIRE(rig.apply(pre).ok());
        out = rig.renderAll(12);
        CHECK(out[0].back() == Approx(0.5f * gainOf(-12.0f)));
        CHECK(out[1].back() == Approx(0.5f * gainOf(-6.0f)));
        CHECK(publishedSend(rig, sendNode())->gainDb == Approx(-6.0f));
    }
}

TEST_CASE("controls: tap post send sounds like a classic post send", "[ws164][host][controls]")
{
    // Corrección tras el QA (decisión del proyecto): ch1 envía al bus ch3 (salida 1) con toma en su entrada,
    // post-fader; ch2, con la misma señal, envía al bus ch4 (salida 2) con el envío clásico post (desde su trim). Con
    // los mismos mandos de fader y envío, los dos buses suenan igual (≤ 0,1 dB), también por encima de +6 dB
    // combinados.
    RigOptions options;
    options.input = constant(0.1f);
    HostRig rig(options);
    auto tapped = channel(1, {1}, {});
    tapped.sends.push_back(
        SendModel{makeNodeId(NodeSpace::Host, 1), ChannelId{3}, PluginId{}, false, 0.0f, false, kIn});
    auto classic = channel(2, {2}, {});
    classic.sends.push_back(
        SendModel{makeNodeId(NodeSpace::Host, 2), ChannelId{4}, PluginId{}, false, 0.0f, false, std::nullopt});
    auto tapBus = channel(3, {}, {1});
    tapBus.kind = ChannelKind::Bus;
    tapBus.busWidth = 1;
    auto classicBus = channel(4, {}, {2});
    classicBus.kind = ChannelKind::Bus;
    classicBus.busWidth = 1;
    rig.session.channels = {tapped, classic, tapBus, classicBus};
    rig.session.nextId = {5, 1, 1, 3};
    REQUIRE(rig.start());

    struct Case
    {
        float faderDb;
        float sendDb;
        bool sendMute;
    };
    for (const Case c : {Case{6.0f, 6.0f, false}, Case{6.0f, 0.0f, false}, Case{0.0f, 6.0f, false},
                         Case{-12.0f, -12.0f, false}, Case{6.0f, 6.0f, true}})
    {
        INFO("fader " << c.faderDb << " dB, envío " << c.sendDb << " dB, mute " << c.sendMute);
        for (std::uint32_t ch : {1u, 2u})
        {
            ChannelSet fader;
            fader.channelId = ChannelId{ch};
            fader.gainDb = c.faderDb;
            REQUIRE(rig.apply(fader).ok());
            SendSet send;
            send.channelId = ChannelId{ch};
            send.nodeId = makeNodeId(NodeSpace::Host, ch);
            send.gainDb = c.sendDb;
            send.mute = c.sendMute;
            REQUIRE(rig.apply(send).ok());
        }
        const auto out = rig.renderAll(12);
        const float tap = out[0].back();
        const float post = out[1].back();
        if (c.sendMute)
        {
            CHECK(tap == 0.0f);
            CHECK(post == 0.0f);
            continue;
        }
        REQUIRE(tap > 0.0f);
        REQUIRE(post > 0.0f);
        CHECK(std::fabs(20.0f * std::log10(tap / post)) <= 0.1f);
        CHECK(post == Approx(0.1f * gainOf(c.faderDb + c.sendDb)).epsilon(1e-3));
    }
}

TEST_CASE("controls: recall applies combined send gain", "[ws164][host][controls][recall]")
{
    RigOptions options;
    options.input = constant(0.5f);
    HostRig rig(options);
    tapToBus(rig);
    REQUIRE(rig.start());
    rig.renderAll(12);
    REQUIRE(rig.apply(SnapshotSave{"A"}).ok()); // canal 0 dB, envío -6 dB
    const SnapshotId cue = rig.session.snapshots.back().id;

    ChannelSet fader;
    fader.channelId = ChannelId{1};
    fader.gainDb = -12.0f;
    REQUIRE(rig.apply(fader).ok());
    auto out = rig.renderAll(12);
    CHECK(out[1].back() == Approx(0.5f * gainOf(-18.0f)));

    // Recall con canal y envío guardados: el envío vuelve a -6 + 0.
    REQUIRE(rig.apply(SnapshotRecall{cue}).ok());
    out = rig.renderAll(12);
    CHECK(out[0].back() == Approx(0.5f));
    CHECK(out[1].back() == Approx(0.5f * gainOf(-6.0f)));
    CHECK(publishedSend(rig, sendNode())->gainDb == Approx(-6.0f));

    // Un cue que guarda el canal pero no el envío: el recall mueve igualmente el envío que sigue al canal, en el mismo
    // plan que el canal (empiezan a moverse en la misma muestra).
    rig.session.snapshots.back().sends.clear();
    REQUIRE(rig.apply(fader).ok());
    rig.renderAll(12);
    REQUIRE(rig.apply(SnapshotRecall{cue}).ok());
    out = rig.renderAll(12);
    CHECK(out[0].back() == Approx(0.5f));
    CHECK(out[1].back() == Approx(0.5f * gainOf(-6.0f)));
    CHECK(publishedSend(rig, sendNode())->gainDb == Approx(-6.0f));
    CHECK(firstChange(out[0]) == firstChange(out[1]));
    CHECK(firstChange(out[0]) < out[0].size());

    // Con otro canal en solo, el recall publica el envío con el mute por solo de su canal (el solo es de ch2: el bus
    // nunca se calla por solo, pero ch1 sí, y el envío lo sigue).
    rig.soloed = {ChannelId{2}};
    REQUIRE(rig.apply(SnapshotRecall{cue}).ok());
    const auto muted = publishedSend(rig, sendNode());
    REQUIRE(muted.has_value());
    CHECK(muted->mute);
    out = rig.renderAll(12);
    CHECK(out[0].back() == 0.0f);
    CHECK(out[1].back() == 0.0f);
}

TEST_CASE("solo: soloed bus keeps its out bus sources", "[ws164][host][solo]")
{
    // ch1 (Bombo) sale al grupo ch3 (Batería) sin salida propia; ch3 sale al grupo ch4 (Máster, salida 1); ch2 (Voz)
    // sale directo por la salida 2.
    const auto build = [](SessionModel& session)
    {
        auto kick = channel(1, {1}, {});
        kick.outBus = ChannelId{3};
        auto voice = channel(2, {2}, {2});
        auto drums = channel(3, {}, {});
        drums.kind = ChannelKind::Bus;
        drums.busWidth = 1;
        drums.busRole = BusRole::Group;
        drums.outBus = ChannelId{4};
        auto master = channel(4, {}, {1});
        master.kind = ChannelKind::Bus;
        master.busWidth = 1;
        master.busRole = BusRole::Group;
        session.channels = {kick, voice, drums, master};
        session.nextId = {5, 1, 1, 1};
    };

    SECTION("pure: effectiveSolo follows out bus in chain")
    {
        SessionModel session;
        build(session);
        const std::vector<ChannelId> master{ChannelId{4}};
        CHECK(effectiveSolo(session, master) ==
              std::vector<ChannelId>{ChannelId{1}, ChannelId{3}, ChannelId{4}}); // Bombo -> Batería -> Máster
        const std::vector<ChannelId> drums{ChannelId{3}};
        CHECK(effectiveSolo(session, drums) == std::vector<ChannelId>{ChannelId{1}, ChannelId{3}});
        const std::vector<ChannelId> voice{ChannelId{2}};
        CHECK(effectiveSolo(session, voice) == voice);
        CHECK(effectiveSolo(session, std::vector<ChannelId>{}).empty());
        // Un bucle Batería <-> Máster (sesión dañada que no pasó por la carga) no cuelga: Bombo, que entra en el bucle,
        // no llega a ningún canal en solo.
        session.channels[3].outBus = ChannelId{3};
        CHECK(effectiveSolo(session, voice) == voice);
    }

    SECTION("host: the group in solo is heard with its sources")
    {
        RigOptions options;
        options.input = constant(0.5f);
        HostRig rig(options);
        build(rig.session);
        REQUIRE(rig.start());
        auto out = rig.renderAll(12);
        CHECK(out[0].back() == Approx(0.5f));
        CHECK(out[1].back() == Approx(0.5f));

        rig.soloed = {ChannelId{4}}; // solo del Máster
        rig.host->syncControls(rig.session, rig.soloed);
        out = rig.renderAll(12);
        CHECK(out[0].back() == Approx(0.5f)); // Bombo se oye por Batería -> Máster
        CHECK(out[1].back() == 0.0f);         // Voz, no
        rig.soloed = {ChannelId{1}};          // solo de Bombo: los grupos por los que sale no se callan
        rig.host->syncControls(rig.session, rig.soloed);
        out = rig.renderAll(12);
        CHECK(out[0].back() == Approx(0.5f));
        CHECK(out[1].back() == 0.0f);
        rig.soloed.clear();
        rig.tick(); // el mantenimiento también converge
        out = rig.renderAll(12);
        CHECK(out[1].back() == Approx(0.5f));
    }
}
