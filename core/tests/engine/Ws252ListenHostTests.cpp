// WS-252 (parte a1) · Bus de escucha en AudioHost con el dispositivo SIMULADO (HostRig de WS-056: SimulatedAudioEngine
// en modo manual, FakePlugin y TestPlugin; sin hardware ni ventanas). CA-a1: PFL/AFL por las salidas de escucha con su
// nivel y la PA idéntica muestra a muestra a la misma sesión sin solos (dos bancos iguales, comparación con ==, también
// en los bloques en que se pone y se quita un solo). CA-a2: suma de solos, un bus en solo manda su mezcla, mono y par.
// CA-a3: sin escucha (o sin escucha disponible) el solo es el de siempre y sin solos la descripción del grafo es la de
// hoy. CA-a7: medidor del nivel de escucha. Rampa de apertura de la toma, pánico y recall con solos por la escucha, y 0
// asignaciones en el callback. La demostración [.][ws252a-demo] es el 08-funcionamiento de a1. Nombres en ASCII.

#include "Ws056Support.h"

#include "../plugins/AllocationCounter.h"
#include "../support/ScopedTestThread.h"
#include "graph/HostControls.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using Catch::Approx;

namespace
{
/// Rampa determinista proporcional al canal (ch2 = 2 x ch1, ch3 = 3 x ch1...): la suma de dos canales nunca se anula.
float scaledRamp(int channel, std::int64_t sample)
{
    return static_cast<float>(sample % 997 + 1) * 0.0004f * static_cast<float>(channel);
}

std::function<float(int, std::int64_t)> constants(std::vector<float> values)
{
    return [values](int channel, std::int64_t)
    {
        const auto index = static_cast<std::size_t>(channel - 1);
        return index < values.size() ? values[index] : 0.0f;
    };
}

ListenConfig listenOn(std::vector<int> outputs, ListenPoint point = ListenPoint::Pfl, float levelDb = -10.0f)
{
    ListenConfig config;
    config.outputs = std::move(outputs);
    config.point = point;
    config.levelDb = levelDb;
    return config;
}

float gainOf(float db)
{
    return graph_detail::linearGain(db, false);
}

/// Crea el host, designa la escucha ANTES de arrancar (sus salidas se abren con el dispositivo) y arranca.
bool startWithListen(HostRig& rig, const ListenConfig& listen)
{
    rig.create();
    if (listen.designated())
        rig.host->setListen(listen);
    if (!rig.start())
        return false;
    rig.pump(); // la disponibilidad se evalúa con el dispositivo ya abierto
    return true;
}

bool hasListenNodes(const GraphDescription& desc)
{
    return std::any_of(desc.nodes.begin(), desc.nodes.end(), [](const NodeDesc& n) { return isListenNodeId(n.id); });
}

void append(std::vector<std::vector<float>>& all, const std::vector<std::vector<float>>& part)
{
    if (all.empty())
        all.resize(part.size());
    for (std::size_t c = 0; c < part.size(); ++c)
        all[c].insert(all[c].end(), part[c].begin(), part[c].end());
}

float peakOf(const std::vector<float>& signal, std::size_t from = 0)
{
    float peak = 0.0f;
    for (std::size_t i = from; i < signal.size(); ++i)
        peak = std::max(peak, std::fabs(signal[i]));
    return peak;
}

/// Muestras de [from, end) que no valen `expected(i)` (margen absoluto).
std::size_t offBy(const std::vector<float>& signal, std::size_t from, const std::function<float(std::size_t)>& expected,
                  float margin = 1e-6f)
{
    std::size_t bad = 0;
    for (std::size_t i = from; i < signal.size(); ++i)
        if (std::fabs(signal[i] - expected(i)) > margin)
            ++bad;
    return bad;
}

const MeterReading* readingOf(const MetersFrame& frame, MeterPoint point, std::uint32_t owner, std::uint16_t lane)
{
    for (const auto& r : frame.readings)
        if (r.key.point == point && r.key.owner == owner && r.key.lane == lane)
            return &r;
    return nullptr;
}

/// pump() con el reloj avanzado hasta que salga un cuadro de medidores (cada ~33 ms).
std::optional<MetersFrame> nextMeters(HostRig& rig)
{
    for (int i = 0; i < 5; ++i)
        if (auto result = rig.tick(20); result.meters)
            return result.meters;
    return std::nullopt;
}
} // namespace

TEST_CASE("ws252a host: pfl solo reaches the listen outputs and main is bit identical", "[ws252a][host][listen]")
{
    // ch1: entrada 1 -> pl1 (retardo puro de 64) -> salida 1, fader a -20 dB; ch2: entrada 2 -> salida 2. Escucha PFL
    // en 3-4 a -10 dB. Dos bancos idénticos con la misma escucha designada: sólo el segundo pone solos (ch1; ch1 y ch2;
    // ninguno). Las salidas de la PA (1 y 2) son iguales con == en todas las muestras, también en las transiciones.
    RigOptions options;
    options.outputs = 4;
    options.input = scaledRamp;
    HostRig reference(options);
    HostRig rig(options);
    for (HostRig* r : {&reference, &rig})
    {
        r->session.channels = {channel(1, {1}, {1}, {1}), channel(2, {2}, {2})};
        r->session.channels[0].gainDb = -20.0f;
        r->session.plugins = {pluginModel(1, fakeRef(kFakeDelay64))};
        r->session.nextId = {3, 2, 1, 1};
        REQUIRE(startWithListen(*r, listenOn({3, 4})));
    }
    REQUIRE(rig.host->listenStatus().state == ListenState::Ok);
    CHECK(rig.host->soloRouting() == SoloRouting::Listen);
    REQUIRE(rig.sim->samplePosition() == reference.sim->samplePosition());
    const auto generation = reference.generation();
    const float level = gainOf(-10.0f);

    std::vector<std::vector<float>> expectedAll;
    std::vector<std::vector<float>> gotAll;
    struct Window
    {
        std::int64_t start = 0;
        std::vector<std::vector<float>> out;
    };
    const auto window = [&](std::vector<ChannelId> soloed, int blocks)
    {
        rig.soloed = std::move(soloed);
        reference.tick();
        rig.tick();
        Window w;
        w.start = rig.sim->samplePosition();
        const auto expected = reference.renderAll(blocks);
        w.out = rig.renderAll(blocks);
        append(expectedAll, expected);
        append(gotAll, w.out);
        return w;
    };

    (void)window({}, 10);
    const Window solo = window({ChannelId{1}}, 40);
    CHECK(rig.generation() != generation); // commit sólo de la escucha
    const Window both = window({ChannelId{1}, ChannelId{2}}, 40);
    const Window off = window({}, 40);
    const std::int64_t soloStart = solo.start;
    const std::int64_t bothStart = both.start;

    // La PA: idéntica muestra a muestra, de principio a fin.
    for (std::size_t c = 0; c < 2; ++c)
    {
        REQUIRE(gotAll[c].size() == expectedAll[c].size());
        std::size_t mismatches = 0;
        for (std::size_t i = 0; i < gotAll[c].size(); ++i)
            mismatches += gotAll[c][i] != expectedAll[c][i] ? 1 : 0;
        INFO("salida de la PA " << c + 1);
        CHECK(mismatches == 0);
    }
    CHECK(reference.generation() == generation); // la referencia nunca recompiló
    CHECK(peakOf(expectedAll[2]) == 0.0f);       // y su escucha nunca sonó
    CHECK(peakOf(expectedAll[3]) == 0.0f);

    // PFL de ch1: antes del fader (sin los -20 dB), con su latencia (64) y el nivel de escucha, en las dos salidas.
    const std::size_t settled = 20 * 64; // pasada la rampa de host de la toma (10 ms)
    const auto pfl1 = [&](std::size_t i)
    { return scaledRamp(1, soloStart + static_cast<std::int64_t>(i) - 64) * level; };
    CHECK(offBy(solo.out[2], settled, pfl1) == 0);
    CHECK(offBy(solo.out[3], settled, pfl1) == 0);
    // ch1 y ch2: se suman, alineados (ch2 no tiene latencia: llega a la escucha retrasado 64, como ch1).
    const auto pfl12 = [&](std::size_t i)
    {
        const auto t = bothStart + static_cast<std::int64_t>(i) - 64;
        return (scaledRamp(1, t) + scaledRamp(2, t)) * level;
    };
    CHECK(offBy(both.out[2], settled, pfl12, 2e-6f) == 0);
    // Sin solos: silencio en la escucha (P2).
    CHECK(peakOf(off.out[2], 10 * 64) == 0.0f);
    CHECK(peakOf(off.out[3], 10 * 64) == 0.0f);

    // Lo publicado no lleva la escucha: ni nodos ni canal en `latency`.
    rig.soloed = {ChannelId{1}};
    rig.tick();
    const auto rt = rig.host->runtime();
    CHECK(std::none_of(rt.latency.nodes.begin(), rt.latency.nodes.end(),
                       [](const NodeLatency& n) { return isListenNodeId(n.node); }));
    CHECK(std::none_of(rt.latency.channels.begin(), rt.latency.channels.end(),
                       [](const PathLatency& p) { return p.channel == kListenChannelId; }));
    CHECK(std::none_of(rt.latency.delays.begin(), rt.latency.delays.end(), [](const ConnectionDelay& d)
                       { return isListenNodeId(d.connection.from) || isListenNodeId(d.connection.to); }));
    CHECK(rt.latency.maxOutputSamples == reference.host->runtime().latency.maxOutputSamples);
}

TEST_CASE("ws252a host: afl solo follows fader and mute and pfl does not", "[ws252a][host][listen]")
{
    RigOptions options;
    options.outputs = 4;
    options.input = constants({0.5f, 0.25f});
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}), channel(2, {2}, {2})};
    rig.session.channels[0].gainDb = -6.0f;
    rig.session.nextId = {3, 1, 1, 1};
    REQUIRE(startWithListen(rig, listenOn({3, 4}, ListenPoint::Afl, -10.0f)));
    rig.soloed = {ChannelId{1}};
    rig.tick();
    auto out = rig.renderAll(30);
    CHECK(out[2].back() == Approx(0.5f * gainOf(-6.0f) * gainOf(-10.0f)).margin(1e-6));
    CHECK(out[3].back() == Approx(0.5f * gainOf(-6.0f) * gainOf(-10.0f)).margin(1e-6));
    CHECK(out[1].back() == 0.25f); // ch2 sigue en la PA: el solo no calla a nadie

    // Mute de ch1: el AFL calla (y la PA de ch1, como siempre).
    ChannelSet mute;
    mute.channelId = ChannelId{1};
    mute.mute = true;
    REQUIRE(rig.apply(mute).ok());
    out = rig.renderAll(30);
    CHECK(out[2].back() == 0.0f);
    CHECK(out[0].back() == 0.0f);

    // Punto PFL (sin cambiar las salidas): la toma pasa al pre y se oye aunque el canal esté en mute y a -6 dB.
    rig.host->setListen(listenOn({3, 4}, ListenPoint::Pfl, -10.0f));
    rig.tick();
    out = rig.renderAll(30);
    CHECK(out[2].back() == Approx(0.5f * gainOf(-10.0f)).margin(1e-6));
    CHECK(out[0].back() == 0.0f);

    // Nivel: un control (sin recompilar), con rampa.
    const auto generation = rig.generation();
    rig.host->setListen(listenOn({3, 4}, ListenPoint::Pfl, -20.0f));
    rig.tick();
    out = rig.renderAll(30);
    CHECK(rig.generation() == generation);
    CHECK(out[2].back() == Approx(0.5f * gainOf(-20.0f)).margin(1e-6));
}

TEST_CASE("ws252a host: several solos sum and a soloed bus sends its mix", "[ws252a][host][listen]")
{
    // ch1 (0,25) y ch2 (0,125) salen por 1 y 2; ch3 es un bus estéreo de efecto (salida 1-2) que recibe un envío pre de
    // ch1 a -6 dB y uno pre de ch2 a 0 dB. Escucha PFL en 3-4 a 0 dB.
    RigOptions options;
    options.outputs = 4;
    options.input = constants({0.25f, 0.125f});
    HostRig rig(options);
    auto ch1 = channel(1, {1}, {1});
    ch1.sends.push_back(SendModel{makeNodeId(NodeSpace::Host, 1), ChannelId{3}, PluginId{}, true, -6.0f, false});
    auto ch2 = channel(2, {2}, {2});
    ch2.sends.push_back(SendModel{makeNodeId(NodeSpace::Host, 2), ChannelId{3}, PluginId{}, true, 0.0f, false});
    auto bus = channel(3, {}, {1, 2});
    bus.kind = ChannelKind::Bus;
    rig.session.channels = {ch1, ch2, bus};
    rig.session.nextId = {4, 1, 3, 1};
    REQUIRE(startWithListen(rig, listenOn({3, 4}, ListenPoint::Pfl, 0.0f)));
    auto out = rig.renderAll(20);
    const float main1 = out[0].back();
    const float main2 = out[1].back();
    const float busMix = 0.25f * gainOf(-6.0f) + 0.125f;
    CHECK(main1 == Approx(0.25f + busMix).margin(1e-6));

    // Dos canales en solo: se suman en la escucha; la PA no cambia.
    rig.soloed = {ChannelId{1}, ChannelId{2}};
    rig.tick();
    out = rig.renderAll(30);
    CHECK(out[2].back() == Approx(0.375f).margin(1e-6));
    CHECK(out[3].back() == Approx(0.375f).margin(1e-6));
    CHECK(out[0].back() == main1);
    CHECK(out[1].back() == main2);

    // El bus en solo: su mezcla (lo que le mandan los dos canales), y nadie deja de mandarle.
    rig.soloed = {ChannelId{3}};
    rig.tick();
    out = rig.renderAll(30);
    CHECK(out[2].back() == Approx(busMix).margin(1e-6));
    CHECK(out[3].back() == Approx(busMix).margin(1e-6));
    CHECK(out[0].back() == main1);
    CHECK(out[1].back() == main2);
}

TEST_CASE("ws252a host: mono listen output averages a stereo channel", "[ws252a][host][listen]")
{
    RigOptions options;
    options.outputs = 4;
    options.input = constants({0.5f, 0.25f});
    HostRig rig(options);
    rig.session.channels = {channel(1, {1, 2}, {1, 2})}; // estéreo
    rig.session.nextId = {2, 1, 1, 1};
    REQUIRE(startWithListen(rig, listenOn({3}, ListenPoint::Pfl, 0.0f)));
    rig.soloed = {ChannelId{1}};
    rig.tick();
    const auto out = rig.renderAll(30);
    CHECK(out[2].back() == Approx(0.375f).margin(1e-6)); // (L + R) / 2
    CHECK(peakOf(out[3]) == 0.0f);                       // la 4 no es de nadie (ni se abre)
    CHECK(out[0].back() == 0.5f);
    CHECK(out[1].back() == 0.25f);
}

TEST_CASE("ws252a host: without listen the solo stays in place as today", "[ws252a][host][listen]")
{
    RigOptions options;
    options.outputs = 4;
    options.input = constants({0.5f, 0.5f});

    SECTION("not designated")
    {
        HostRig rig(options);
        rig.session.channels = {channel(1, {1}, {1}), channel(2, {2}, {2})};
        rig.session.nextId = {3, 1, 1, 1};
        REQUIRE(startWithListen(rig, ListenConfig{}));
        CHECK(rig.host->listenStatus().state == ListenState::None);
        CHECK(rig.host->soloRouting() == SoloRouting::InPlace);
        const auto generation = rig.generation();
        rig.soloed = {ChannelId{1}};
        rig.tick();
        const auto out = rig.renderAll(20);
        CHECK(out[0].back() == 0.5f);
        CHECK(out[1].back() == 0.0f); // calla en la PA, como siempre
        CHECK(rig.generation() == generation);
        CHECK_FALSE(hasListenNodes(rig.host->graph().description()));
    }
    SECTION("designated but overlapping a channel output")
    {
        HostRig rig(options);
        rig.session.channels = {channel(1, {1}, {1}), channel(2, {2}, {2})};
        rig.session.nextId = {3, 1, 1, 1};
        REQUIRE(startWithListen(rig, listenOn({2})));
        const auto status = rig.host->listenStatus();
        CHECK(status.state == ListenState::Overlap);
        CHECK(status.overlapping == std::vector<ChannelId>{ChannelId{2}});
        CHECK(rig.host->soloRouting() == SoloRouting::InPlace);
        const auto generation = rig.generation();
        rig.soloed = {ChannelId{1}};
        rig.tick();
        const auto out = rig.renderAll(20);
        CHECK(out[0].back() == 0.5f);
        CHECK(out[1].back() == 0.0f);
        CHECK(rig.generation() == generation);
        CHECK_FALSE(hasListenNodes(rig.host->graph().description())); // nunca se compila solapada
    }
    SECTION("designated without solos: the description of today")
    {
        HostRig plain(options);
        HostRig withListen(options);
        for (HostRig* r : {&plain, &withListen})
        {
            r->session.channels = {channel(1, {1}, {1}), channel(2, {2}, {2})};
            r->session.nextId = {3, 1, 1, 1};
        }
        REQUIRE(startWithListen(plain, ListenConfig{}));
        REQUIRE(startWithListen(withListen, listenOn({3, 4})));
        CHECK(withListen.host->listenStatus().state == ListenState::Ok);
        CHECK(withListen.host->graph().description() == plain.host->graph().description());
        // Un solo y vuelta: la misma descripción otra vez. a2: la toma se cierra con su rampa (sigue descrita mientras
        // baja, kListenTapClose = 20 ms de main) y el commit que la quita llega en el pump siguiente.
        withListen.soloed = {ChannelId{2}};
        withListen.tick();
        CHECK(hasListenNodes(withListen.host->graph().description()));
        withListen.soloed.clear();
        withListen.tick();
        CHECK(hasListenNodes(withListen.host->graph().description())); // cerrándose con la rampa
        withListen.renderAll(10);
        withListen.tick();
        CHECK(withListen.host->graph().description() == plain.host->graph().description());
    }
}

TEST_CASE("ws252a host: listen level meter is published", "[ws252a][host][listen][meters]")
{
    RigOptions options;
    options.outputs = 4;
    options.input = constants({0.5f, 0.25f});
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}), channel(2, {2}, {2})};
    rig.session.nextId = {3, 1, 1, 1};
    REQUIRE(startWithListen(rig, listenOn({3, 4}, ListenPoint::Pfl, -10.0f)));

    // Designada sin solos: el medidor sale, en silencio, con sus dos lanes.
    rig.renderAll(10);
    auto frame = nextMeters(rig);
    REQUIRE(frame.has_value());
    for (std::uint16_t lane = 0; lane < 2; ++lane)
    {
        const MeterReading* r = readingOf(*frame, MeterPoint::ChannelPost, kListenChannelId.value, lane);
        REQUIRE(r != nullptr);
        CHECK(r->peak == 0.0f);
    }

    // Con un solo: el nivel que sale por la escucha.
    rig.soloed = {ChannelId{1}};
    rig.tick();
    rig.renderAll(30);
    (void)nextMeters(rig); // descarta el cuadro que lleva la rampa
    rig.renderAll(10);
    frame = nextMeters(rig);
    REQUIRE(frame.has_value());
    const MeterReading* r = readingOf(*frame, MeterPoint::ChannelPost, kListenChannelId.value, 0);
    REQUIRE(r != nullptr);
    CHECK(r->peak == Approx(0.5f * gainOf(-10.0f)).margin(1e-5));
    // La entrada del bus de escucha no se publica como canal.
    CHECK(readingOf(*frame, MeterPoint::ChannelInput, kListenChannelId.value, 0) == nullptr);

    // Sin escucha designada, no hay medidor de escucha.
    rig.soloed.clear();
    rig.host->setListen(ListenConfig{});
    rig.tick();
    rig.renderAll(10);
    frame = nextMeters(rig);
    REQUIRE(frame.has_value());
    CHECK(readingOf(*frame, MeterPoint::ChannelPost, kListenChannelId.value, 0) == nullptr);
}

namespace
{
/// Una rampa en una señal constante a tramos: de la primera muestra que deja de valer `from` a la primera que vale
/// `to`, con su mayor salto entre muestras en total y a partir de `skip` muestras de su comienzo.
struct RampShape
{
    bool found = false;
    std::size_t begin = 0;
    std::size_t length = 0;
    float maxStep = 0.0f;
    float maxStepAfterSkip = 0.0f;
};

RampShape rampShape(const std::vector<float>& x, float from, float to, std::size_t skip)
{
    RampShape r;
    std::size_t i = 0;
    while (i < x.size() && x[i] == from)
        ++i;
    if (i == x.size())
        return r;
    r.begin = i;
    std::size_t j = i;
    while (j < x.size() && x[j] != to)
        ++j;
    if (j == x.size())
        return r;
    r.found = true;
    r.length = j - i;
    for (std::size_t k = std::max<std::size_t>(i, 1); k <= j; ++k)
    {
        const float step = std::fabs(x[k] - x[k - 1]);
        r.maxStep = std::max(r.maxStep, step);
        if (k >= i + skip)
            r.maxStepAfterSkip = std::max(r.maxStepAfterSkip, step);
    }
    return r;
}
} // namespace

TEST_CASE("ws252a host: taps open and close with the 10 ms host ramp like the solo of today",
          "[ws252a][host][listen][ramp]")
{
    // C2 de la QA de a1. La toma nace callada y, al publicarse el grafo que la describe, sube con la rampa de host de
    // 10 ms (480 muestras a 48 kHz); al quitar el solo baja con la misma rampa ANTES del commit que la quita (a2). En
    // la subida su primer tramo se multiplica además por el fundido de entrada de la conexión nueva (pre -> toma, 64
    // muestras, ADR-0006 §5): g(t) = (t/64)(t/480) para t < 64, cuya pendiente máxima es (2·63+1)/(64·480) ≈ 1/240 en
    // la muestra 64. Por eso la a1 midió A/240: la rampa dura 480 muestras (10 ms) y desde la muestra 64 su pendiente
    // es A/480. Con una rampa de 5 ms durarían 240 muestras con pendiente A/240 todo el tiempo.
    constexpr float kA = 0.5f;
    const int hostRamp = graph_detail::hostRampSamples(48000.0);
    REQUIRE(hostRamp == 480);
    const float slope10ms = kA / static_cast<float>(hostRamp);
    const auto within = [&](const RampShape& r)
    {
        return r.found && r.length + 4 >= static_cast<std::size_t>(hostRamp) &&
               r.length <= static_cast<std::size_t>(hostRamp) + 4;
    };

    RigOptions options;
    options.outputs = 4;
    options.input = constants({kA, kA});
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}), channel(2, {2}, {2})};
    rig.session.nextId = {3, 1, 1, 1};
    REQUIRE(startWithListen(rig, listenOn({3, 4}, ListenPoint::Pfl, 0.0f)));
    rig.renderAll(10);

    // Apertura.
    rig.soloed = {ChannelId{1}};
    rig.tick();
    auto out = rig.renderAll(20);
    const RampShape open = rampShape(out[2], 0.0f, kA, 64);
    CHECK(within(open));
    CHECK(open.maxStepAfterSkip <= slope10ms * 1.01f);             // la rampa de 10 ms
    CHECK(open.maxStep <= kA * 127.0f / (64.0f * 480.0f) * 1.01f); // por el fundido de la conexión nueva, ≈ A/240
    CHECK(out[2].back() == kA);

    // Cierre (a2): baja con la rampa, sin fundido (la toma sigue descrita hasta que acaba).
    rig.soloed.clear();
    rig.tick();
    out = rig.renderAll(20);
    const RampShape close = rampShape(out[2], kA, 0.0f, 0);
    CHECK(within(close));
    CHECK(close.maxStep <= slope10ms * 1.01f);
    CHECK(out[2].back() == 0.0f);

    // El solo de hoy (sin escucha: calla ch2 en la PA) con la misma medida: 480 muestras, pendiente A/480.
    HostRig today(options);
    today.session.channels = {channel(1, {1}, {1}), channel(2, {2}, {2})};
    today.session.nextId = {3, 1, 1, 1};
    REQUIRE(startWithListen(today, ListenConfig{}));
    today.renderAll(10);
    today.soloed = {ChannelId{1}};
    today.tick();
    out = today.renderAll(20);
    const RampShape todayIn = rampShape(out[1], kA, 0.0f, 0);
    CHECK(within(todayIn));
    CHECK(todayIn.maxStep <= slope10ms * 1.01f);
    today.soloed.clear();
    today.tick();
    out = today.renderAll(20);
    const RampShape todayOut = rampShape(out[1], 0.0f, kA, 0);
    CHECK(within(todayOut));

    std::printf("[ws252a] rampa de host = %d muestras a 48 kHz (A/480 = %.6f)\n", hostRamp, slope10ms);
    std::printf("[ws252a] toma, apertura: %zu muestras, mayor salto %.6f (desde la muestra 64: %.6f)\n", open.length,
                open.maxStep, open.maxStepAfterSkip);
    std::printf("[ws252a] toma, cierre:   %zu muestras, mayor salto %.6f\n", close.length, close.maxStep);
    std::printf("[ws252a] solo de hoy (en la PA): entrar %zu muestras, mayor salto %.6f; salir %zu muestras\n",
                todayIn.length, todayIn.maxStep, todayOut.length);
}

TEST_CASE("ws252a host: panic and recall with listen solos", "[ws252a][host][listen][panic]")
{
    // ch1: entrada 1 (0,25) -> TestPlugin a -12 dB -> salida 1; ch2: entrada 2 (0,25) -> salida 2. Solo de ch1 por la
    // escucha (PFL, 0 dB).
    RigOptions options;
    options.outputs = 4;
    options.input = constants({0.25f, 0.25f});
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1}), channel(2, {2}, {2})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    Snapshot snapshot;
    snapshot.id = SnapshotId{1};
    snapshot.channels = {{ChannelId{2}, -6.0f, false}};
    rig.session.snapshots = {snapshot};
    rig.session.nextId = {3, 2, 1, 2};
    REQUIRE(startWithListen(rig, listenOn({3, 4}, ListenPoint::Pfl, 0.0f)));
    REQUIRE(rig.apply(ParamSet{PluginId{1}, ParamId{1001}, testGainNormalized(-12.0f)}).ok());
    rig.soloed = {ChannelId{1}};
    rig.tick();
    auto out = rig.renderAll(30);
    const float processed = 0.25f * std::pow(10.0f, -12.0f / 20.0f);
    CHECK(out[2].back() == Approx(processed).margin(1e-4));
    CHECK(out[1].back() == 0.25f);

    // PÁNICO (P1): la PA pasa al seco y la escucha sigue sonando, también en seco (la toma sale tras el cruce del pre).
    rig.host->setPanic(true);
    out = rig.renderAll(30);
    CHECK(out[0].back() == 0.25f);
    CHECK(out[2].back() == 0.25f);
    CHECK(out[1].back() == 0.25f);
    rig.host->setPanic(false);
    out = rig.renderAll(30);
    CHECK(out[2].back() == Approx(processed).margin(1e-4));

    // Recall con un solo por la escucha: el plan no calla a nadie (ch2 a -6 dB, sonando).
    REQUIRE(rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    out = rig.renderAll(30);
    CHECK(out[1].back() == Approx(0.25f * gainOf(-6.0f)).margin(1e-6));
    CHECK(out[2].back() == Approx(processed).margin(1e-4));
}

TEST_CASE("ws252a host: solo toggles do not allocate in the audio callback", "[ws252a][host][listen][rt]")
{
    RigOptions options;
    options.outputs = 4;
    options.input = [](int channel, std::int64_t sample)
    { return 0.25f * std::sin(0.01f * static_cast<float>(sample) * static_cast<float>(channel)); };
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1}), channel(2, {2}, {2})};
    rig.session.plugins = {pluginModel(1, fakeRef(kFakeDelay64))};
    rig.session.nextId = {3, 2, 1, 1};
    REQUIRE(startWithListen(rig, listenOn({3, 4})));

    std::atomic<bool> stop{false};
    std::atomic<std::uint64_t> allocations{0};
    std::atomic<std::uint64_t> blocks{0};
    test::ScopedTestThread audio(
        [&]
        {
            const test::ScopedAllocationCounter counter;
            while (!stop.load())
                blocks += rig.sim->renderBlocks(1);
            allocations = counter.allocations();
        },
        [&] { stop = true; });
    const std::vector<std::vector<ChannelId>> sets = {
        {ChannelId{1}}, {ChannelId{1}, ChannelId{2}}, {}, {ChannelId{2}}, {}};
    for (int round = 0; round < 60; ++round)
    {
        rig.soloed = sets[static_cast<std::size_t>(round) % sets.size()];
        if (round % 7 == 3) // cambio de punto: otro commit de la escucha
            rig.host->setListen(listenOn({3, 4}, round % 2 == 0 ? ListenPoint::Pfl : ListenPoint::Afl));
        if (round % 5 == 1) // nivel: control
            rig.host->setListen(
                listenOn(rig.host->listen().outputs, rig.host->listen().point, -10.0f - static_cast<float>(round % 3)));
        if (round % 11 == 6) // a2: otras salidas (par <-> mono): candado, cierres con rampa y tomas aplazadas
            rig.host->setListen(
                listenOn(rig.host->listen().outputs.size() == 2 ? std::vector<int>{3} : std::vector<int>{3, 4},
                         rig.host->listen().point));
        // commit de la escucha, cierres con rampa, mantenimiento, medidores y retiro; como EngineImpl, los solos se
        // vacían al recibir soloCleared
        if (rig.tick(17).soloCleared)
            rig.soloed.clear();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    audio.join();
    CHECK(blocks.load() > 100);
    CHECK(allocations.load() == 0);
    std::cout << "[ws252a] callback: " << blocks.load()
              << " bloques con 60 cambios de solo, punto, nivel y salidas (candado y cierres con rampa), "
              << allocations.load() << " asignaciones en el hilo de audio" << std::endl;
}

TEST_CASE("ws252a host: demo of the listen bus for 08-funcionamiento", "[.][ws252a-demo]")
{
    // 08-funcionamiento de a1: el AudioHost real en proceso con el dispositivo SIMULADO (4 salidas). Tres canales mono
    // con señal constante (ch1 0,1 con su fader a -6 dB; ch2 0,2; ch3 0,4) salen por la PA (1-2). Escucha a -10 dB en
    // el par 3-4 o en la 3 sola (mono). Para 0, 1 y 3 solos, en PFL y en AFL: pico de cada salida en los últimos 10
    // bloques.
    const auto run = [](const std::vector<int>& outputs, const char* label)
    {
        RigOptions options;
        options.inputs = 3;
        options.outputs = 4;
        options.input = constants({0.1f, 0.2f, 0.4f});
        HostRig rig(options);
        rig.session.channels = {channel(1, {1}, {1, 2}), channel(2, {2}, {1, 2}), channel(3, {3}, {1, 2})};
        rig.session.channels[0].gainDb = -6.0f;
        rig.session.nextId = {4, 1, 1, 1};
        REQUIRE(startWithListen(rig, listenOn(outputs, ListenPoint::Pfl, -10.0f)));
        std::printf("\n[08] escucha %s: estado %s, solos por %s\n", label, toString(rig.host->listenStatus().state),
                    toString(rig.host->soloRouting()));
        std::printf("[08] %-4s %-18s %9s %9s %9s %9s  %s\n", "punto", "solos", "Sal 1", "Sal 2", "Sal 3", "Sal 4",
                    "PA igual que sin solos");
        float main1 = -1.0f;
        float main2 = -1.0f;
        for (const ListenPoint point : {ListenPoint::Pfl, ListenPoint::Afl})
        {
            rig.host->setListen(listenOn(outputs, point, -10.0f));
            const std::vector<std::pair<const char*, std::vector<ChannelId>>> cases = {
                {"0", {}},
                {"1 (ch1)", {ChannelId{1}}},
                {"3 (ch1 ch2 ch3)", {ChannelId{1}, ChannelId{2}, ChannelId{3}}}};
            for (const auto& [name, soloed] : cases)
            {
                rig.soloed = soloed;
                rig.tick();
                rig.renderAll(30);
                const auto out = rig.renderAll(10);
                if (main1 < 0.0f)
                {
                    main1 = out[0].back();
                    main2 = out[1].back();
                }
                const bool same = std::all_of(out[0].begin(), out[0].end(), [&](float v) { return v == main1; }) &&
                                  std::all_of(out[1].begin(), out[1].end(), [&](float v) { return v == main2; });
                std::printf("[08] %-4s %-18s %9.6f %9.6f %9.6f %9.6f  %s\n", point == ListenPoint::Pfl ? "PFL" : "AFL",
                            name, peakOf(out[0]), peakOf(out[1]), peakOf(out[2]), peakOf(out[3]),
                            same ? "sí (==)" : "NO");
                CHECK(same);
            }
        }
        rig.soloed.clear();
        rig.tick();
        std::printf("[08] valores esperados: -6 dB = x%.6f, -10 dB = x%.6f; PFL ch1 = 0,1 x -10 dB = %.6f, AFL ch1 = "
                    "0,1 x -6 dB x -10 dB = %.6f\n",
                    gainOf(-6.0f), gainOf(-10.0f), 0.1f * gainOf(-10.0f), 0.1f * gainOf(-6.0f) * gainOf(-10.0f));
    };
    run({3, 4}, "en par (Sal 3-4)");
    run({3}, "mono (Sal 3)");

    // Sin escucha: el solo de siempre, en la PA.
    RigOptions options;
    options.inputs = 3;
    options.outputs = 4;
    options.input = constants({0.1f, 0.2f, 0.4f});
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1, 2}), channel(2, {2}, {1, 2}), channel(3, {3}, {1, 2})};
    rig.session.channels[0].gainDb = -6.0f;
    rig.session.nextId = {4, 1, 1, 1};
    REQUIRE(startWithListen(rig, ListenConfig{}));
    rig.soloed = {ChannelId{1}};
    rig.tick();
    rig.renderAll(30);
    const auto out = rig.renderAll(10);
    std::printf(
        "\n[08] sin escucha (estado %s, solos por %s), solo de ch1: Sal 1 %.6f, Sal 3 %.6f (en la PA, como hoy)\n",
        toString(rig.host->listenStatus().state), toString(rig.host->soloRouting()), peakOf(out[0]), peakOf(out[2]));
    std::fflush(stdout);
}
