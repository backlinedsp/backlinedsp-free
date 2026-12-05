// WS-186: el mínimo de las ganancias de host es silencio. El fader (trim) de canal y el nivel de un envío llegan al
// grafo en dB; con `kSilentGainDb` (-60 dB, el fondo del fader que la interfaz rotula «−∞») o menos la ganancia lineal
// es 0 en lugar de 10^(-60/20) = 0,001. La conversión es de main (linearGain al publicar la palabra de control); el
// audio sigue con la rampa de host de siempre (kHostControlRampMs) y, en reposo a 0, limpia las lanes (silencio
// exacto). Fakes y DeviceBlock sintéticos, sin dispositivo ni ventanas. Nombres de TEST_CASE en ASCII.

#include "../plugins/AllocationCounter.h"
#include "GraphHost.h"
#include "graph/HostControls.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <limits>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;
using Catch::Approx;

namespace
{
constexpr float kFloorDb = graph_detail::kSilentGainDb;
constexpr float kJustAboveDb = -59.9f;

float gainOf(float db)
{
    return static_cast<float>(std::pow(10.0, static_cast<double>(db) / 20.0));
}

/// Canal 1 (entrada 1 -> salida 1) con un envío nd1 al bus 3 (mono, salida 3), post-fader salvo `preFader`.
RackLayout channelWithSend(bool preFader = false)
{
    ChannelStrip ch1 = linearChannel(1, {1}, {1}, {});
    ch1.sends = {sendToBus(1, 3, preFader)};
    return {{ch1, busChannel(3, 1, {3}, {})}};
}

/// Muestras distintas de 0,0f de `signal` en [begin, end) (comparación de coma flotante: -0,0f cuenta como cero).
std::size_t nonZeroCount(const std::vector<float>& signal, std::size_t begin, std::size_t end)
{
    std::size_t count = 0;
    for (std::size_t i = begin; i < std::min(end, signal.size()); ++i)
        if (signal[i] != 0.0f)
            ++count;
    return count;
}

float peakOf(const std::vector<float>& signal, std::size_t begin, std::size_t end)
{
    float peak = 0.0f;
    for (std::size_t i = begin; i < std::min(end, signal.size()); ++i)
        peak = std::max(peak, std::fabs(signal[i]));
    return peak;
}

/// Primera muestra desde `from` a partir de la cual `signal` es 0,0f hasta el final (o signal.size() si no la hay).
std::size_t silentFrom(const std::vector<float>& signal, std::size_t from)
{
    std::size_t first = signal.size();
    for (std::size_t i = signal.size(); i > from; --i)
    {
        if (signal[i - 1] != 0.0f)
            break;
        first = i - 1;
    }
    return first;
}

using SetGain = void (*)(GraphHost&, float);

void setFader(GraphHost& host, float db)
{
    host.graph.setChannelControl({ChannelId{1}, db, false});
}

void setSend(GraphHost& host, float db)
{
    host.graph.setSendControl({ndNode(1), db, false});
}

/// Salida que mide cada control: el fader en la salida del canal (1) y el envío en la del bus (3).
int outputFor(SetGain set)
{
    return set == &setFader ? 1 : 3;
}
} // namespace

TEST_CASE("ws186 linearGain maps the floor and anything below it to exact zero", "[ws186][graph]")
{
    using graph_detail::linearGain;
    CHECK(kFloorDb == -60.0f); // el fondo del fader y de los envíos en la interfaz (ui::kMinDb) y en el remoto
    CHECK(linearGain(kFloorDb, false) == 0.0f);
    CHECK(linearGain(-60.0001f, false) == 0.0f);
    CHECK(linearGain(-80.0f, false) == 0.0f);
    CHECK(linearGain(-1000000.0f, false) == 0.0f);
    CHECK(linearGain(-std::numeric_limits<float>::infinity(), false) == 0.0f);
    CHECK(linearGain(std::numeric_limits<float>::quiet_NaN(), false) == 0.0f); // nunca NaN hacia el audio

    // Justo por encima del mínimo sigue siendo la ley de siempre, 10^(dB/20).
    CHECK(linearGain(kJustAboveDb, false) > 0.0f);
    CHECK(linearGain(kJustAboveDb, false) == Approx(gainOf(kJustAboveDb)).epsilon(1e-6));
    CHECK(linearGain(-59.999f, false) > 0.0f);
    CHECK(linearGain(-12.0f, false) == Approx(gainOf(-12.0f)).epsilon(1e-6));
    CHECK(linearGain(0.0f, false) == 1.0f);
    CHECK(linearGain(6.0f, false) == Approx(gainOf(6.0f)).epsilon(1e-6));

    // El mute sigue mandando por encima de todo.
    CHECK(linearGain(0.0f, true) == 0.0f);
    CHECK(linearGain(kJustAboveDb, true) == 0.0f);
    CHECK(linearGain(kFloorDb, true) == 0.0f);
}

TEST_CASE("ws186 channel fader at the floor renders exact silence", "[ws186][graph][fader]")
{
    GraphHost host(64, 1, 3);
    REQUIRE(host.commitRack(channelWithSend()).ok());
    host.start();
    const InputFn input = sine(440.0, 0.5f);
    host.render(8, input);
    CHECK(peakOf(host.out(1), 256, 512) == Approx(0.5f).margin(1e-3));
    const auto generation = host.graph.committer().generation();

    SECTION("at -60 dB the channel and its post-fader send are silent")
    {
        setFader(host, kFloorDb);
        host.render(10, input); // más que la rampa (480 muestras)
        const auto from = static_cast<std::size_t>(host.position());
        host.render(32, input);
        const auto to = static_cast<std::size_t>(host.position());
        CHECK(nonZeroCount(host.out(1), from, to) == 0);
        CHECK(nonZeroCount(host.out(3), from, to) == 0); // el envío post-fader sigue al fader
    }
    SECTION("below -60 dB too")
    {
        for (const float db : {-60.5f, -80.0f, -144.0f})
        {
            setFader(host, db);
            host.render(10, input);
            const auto from = static_cast<std::size_t>(host.position());
            host.render(8, input);
            CHECK(nonZeroCount(host.out(1), from, static_cast<std::size_t>(host.position())) == 0);
        }
    }
    SECTION("at -59.9 dB the channel still sounds, 59.9 dB down")
    {
        setFader(host, kJustAboveDb);
        host.render(10, input);
        const auto from = static_cast<std::size_t>(host.position());
        host.render(32, input);
        const auto to = static_cast<std::size_t>(host.position());
        const float expected = 0.5f * gainOf(kJustAboveDb); // ~5,06e-4
        CHECK(peakOf(host.out(1), from, to) == Approx(expected).epsilon(1e-3));
        CHECK(peakOf(host.out(3), from, to) == Approx(expected).epsilon(1e-3));
        CHECK(nonZeroCount(host.out(1), from, to) > (to - from) * 9 / 10);
    }
    CHECK(host.graph.committer().generation() == generation); // un control: sin recompilar
    CHECK(host.graph.transitionBlocks() == 0);
}

TEST_CASE("ws186 send level at the floor renders exact silence on the bus", "[ws186][graph][send]")
{
    const bool preFader = GENERATE(false, true);
    INFO("envio " << (preFader ? "pre" : "post") << "-fader");
    GraphHost host(64, 1, 3);
    REQUIRE(host.commitRack(channelWithSend(preFader)).ok());
    host.start();
    const InputFn input = sine(440.0, 0.5f);
    host.render(8, input);
    CHECK(peakOf(host.out(3), 256, 512) == Approx(0.5f).margin(1e-3));

    setSend(host, kFloorDb);
    host.render(10, input);
    auto from = static_cast<std::size_t>(host.position());
    host.render(32, input);
    auto to = static_cast<std::size_t>(host.position());
    CHECK(nonZeroCount(host.out(3), from, to) == 0);
    // El canal no se entera: su salida sigue siendo la entrada bit a bit (fader a 0 dB).
    std::size_t differences = 0;
    for (std::size_t i = from; i < to; ++i)
        differences += host.out(1)[i] != host.in(1)[i] ? 1u : 0u;
    CHECK(differences == 0);

    setSend(host, kJustAboveDb);
    host.render(10, input);
    from = static_cast<std::size_t>(host.position());
    host.render(32, input);
    to = static_cast<std::size_t>(host.position());
    CHECK(peakOf(host.out(3), from, to) == Approx(0.5f * gainOf(kJustAboveDb)).epsilon(1e-3));

    setSend(host, -90.0f);
    host.render(10, input);
    from = static_cast<std::size_t>(host.position());
    host.render(8, input);
    CHECK(nonZeroCount(host.out(3), from, static_cast<std::size_t>(host.position())) == 0);
}

TEST_CASE("ws186 snapshot recall to the floor silences fader and send", "[ws186][graph][recall]")
{
    GraphHost host(64, 1, 3);
    REQUIRE(host.commitRack(channelWithSend(true)).ok()); // pre-fader: el envío no depende del fader
    host.start();
    const InputFn input = sine(440.0, 0.5f);
    host.render(8, input);

    auto plan = std::make_unique<RecallPlan>();
    plan->channels = {{ChannelId{1}, kFloorDb, false}};
    plan->sends = {{ndNode(1), kFloorDb, false}};
    host.graph.submitRecall(std::move(plan));
    host.render(10, input);
    const auto from = static_cast<std::size_t>(host.position());
    host.render(32, input);
    const auto to = static_cast<std::size_t>(host.position());
    CHECK(host.graph.recallsApplied() >= 1);
    CHECK(nonZeroCount(host.out(1), from, to) == 0);
    CHECK(nonZeroCount(host.out(3), from, to) == 0);
    // La vista de main conserva el valor en dB tal cual (lo que se publica y se guarda): -60, no "silencio".
    const HostControls controls = host.graph.controls();
    REQUIRE_FALSE(controls.channels.empty());
    CHECK(controls.channels[0].gainDb == kFloorDb);
    REQUIRE_FALSE(controls.sends.empty());
    CHECK(controls.sends[0].gainDb == kFloorDb);
}

TEST_CASE("ws186 entering and leaving the floor ramps like any other gain change", "[ws186][graph][ramp]")
{
    // Dos hosts idénticos con la misma señal: uno va 0 dB -> mínimo -> 0 dB y el otro, de referencia, 0 dB -> -40 dB
    // -> 0 dB (un cambio de casi la misma amplitud, 0,99 frente a 1,0, con el suavizado de siempre). La derivada
    // máxima en las transiciones al mínimo no supera la de la referencia (más el 1 % de diferencia de amplitud) ni la
    // cota del salto repartido en la rampa, y el silencio exacto llega en la última muestra de la rampa.
    const SetGain set = GENERATE(as<SetGain>{}, &setFader, &setSend);
    const int output = outputFor(set);
    INFO((set == &setFader ? "fader" : "envio") << " -> salida " << output);
    const InputFn input = dcWithSlowSine(); // 0,4 + 0,1 sin(2 pi 50 t): |x| <= 0,5
    GraphHost floorHost(64, 1, 3);
    GraphHost refHost(64, 1, 3);
    for (GraphHost* h : {&floorHost, &refHost})
    {
        REQUIRE(h->commitRack(channelWithSend()).ok());
        h->start();
        h->render(8, input);
    }
    const auto ramp = static_cast<std::size_t>(rampSamples());
    REQUIRE(ramp == 480u);
    const auto enterAt = static_cast<std::size_t>(floorHost.position());
    const float natural = maxStep(floorHost.out(output), 256, enterAt); // derivada propia de la señal a 0 dB

    set(floorHost, kFloorDb);
    set(refHost, -40.0f);
    floorHost.render(16, input);
    refHost.render(16, input);
    const auto leaveAt = static_cast<std::size_t>(floorHost.position());
    set(floorHost, 0.0f);
    set(refHost, 0.0f);
    floorHost.render(16, input);
    refHost.render(16, input);

    const auto& out = floorHost.out(output);
    const auto& ref = refHost.out(output);
    const float enter = maxStep(out, enterAt - 1, enterAt + ramp + 1);
    const float leave = maxStep(out, leaveAt - 1, leaveAt + ramp + 1);
    const float refEnter = maxStep(ref, enterAt - 1, enterAt + ramp + 1);
    const float refLeave = maxStep(ref, leaveAt - 1, leaveAt + ramp + 1);
    const float jump = 0.5f; // |1 - 0| * max|x|: el clic de un cambio duro al mínimo
    const float bound = natural + jump / static_cast<float>(ramp) + 1e-5f;
    std::printf("WS-186 continuidad (derivada maxima por muestra, 48 kHz, bloque 64, rampa %zu muestras, %s)\n", ramp,
                set == &setFader ? "fader" : "envio");
    std::printf("  senal sin cambios:            %.6f\n", static_cast<double>(natural));
    std::printf("  cambio duro 0 dB -> silencio: %.6f\n", static_cast<double>(jump));
    std::printf("  entrar al minimo:  %.6f  (referencia 0 -> -40 dB: %.6f; cota %.6f)\n", static_cast<double>(enter),
                static_cast<double>(refEnter), static_cast<double>(bound));
    std::printf("  salir del minimo:  %.6f  (referencia -40 -> 0 dB: %.6f; cota %.6f)\n", static_cast<double>(leave),
                static_cast<double>(refLeave), static_cast<double>(bound));
    CHECK(enter <= bound);
    CHECK(leave <= bound);
    CHECK(enter <= refEnter * 1.0102f + 1e-6f); // 1,0 / 0,99 de amplitud del cambio
    CHECK(leave <= refLeave * 1.0102f + 1e-6f);
    CHECK(enter < jump / 50.0f); // hay rampa: nada parecido a un cambio duro
    CHECK(leave < jump / 50.0f);

    // El silencio exacto empieza en la última muestra de la rampa y dura hasta que el control sale del mínimo; la
    // muestra anterior aún suena (la rampa no se acortó).
    CHECK(out[enterAt + ramp - 2] != 0.0f);
    CHECK(out[enterAt + ramp - 1] == 0.0f);
    CHECK(nonZeroCount(out, enterAt + ramp - 1, leaveAt) == 0);
    // Al salir, la primera muestra es pequeña (1/480 del nivel) y la rampa llega a la señal completa.
    CHECK(std::fabs(out[leaveAt]) <= jump / static_cast<float>(ramp) + 1e-6f);
    float settled = 0.0f; // tras la rampa de salida, la señal completa (0 dB): la entrada tal cual
    for (std::size_t t = leaveAt + ramp; t < out.size(); ++t)
        settled = std::max(settled, std::fabs(out[t] - floorHost.in(1)[t]));
    CHECK(settled <= 1e-6f);
}

TEST_CASE("ws186 moving around the floor edge stays continuous", "[ws186][graph][ramp]")
{
    // -59,9 dB -> mínimo -> -59,9 dB: el cambio de ganancia es de 0,00101; la derivada no puede pasar de la de la señal
    // a -59,9 dB más ese cambio repartido en la rampa.
    const SetGain set = GENERATE(as<SetGain>{}, &setFader, &setSend);
    const int output = outputFor(set);
    INFO((set == &setFader ? "fader" : "envio") << " -> salida " << output);
    const InputFn input = dcWithSlowSine();
    GraphHost host(64, 1, 3);
    REQUIRE(host.commitRack(channelWithSend()).ok());
    host.start();
    set(host, kJustAboveDb);
    host.render(16, input);
    const auto enterAt = static_cast<std::size_t>(host.position());
    const float natural = maxStep(host.out(output), 600, enterAt);
    set(host, kFloorDb);
    host.render(16, input);
    const auto leaveAt = static_cast<std::size_t>(host.position());
    set(host, kJustAboveDb);
    host.render(16, input);
    const auto& out = host.out(output);
    const auto ramp = static_cast<std::size_t>(rampSamples());
    const float bound = natural + 0.5f * gainOf(kJustAboveDb) / static_cast<float>(ramp) + 1e-7f;
    CHECK(maxStep(out, enterAt - 1, enterAt + ramp + 1) <= bound);
    CHECK(maxStep(out, leaveAt - 1, leaveAt + ramp + 1) <= bound);
    CHECK(out[enterAt + ramp - 2] != 0.0f);
    CHECK(nonZeroCount(out, enterAt + ramp - 1, leaveAt) == 0);
    const float g = gainOf(kJustAboveDb); // tras la rampa de salida, la entrada por 10^(-59,9/20)
    float settled = 0.0f;
    for (std::size_t t = leaveAt + ramp; t < out.size(); ++t)
        settled = std::max(settled, std::fabs(out[t] - host.in(1)[t] * g));
    CHECK(settled <= 1e-9f);
    CHECK(peakOf(out, leaveAt + ramp, out.size()) > 0.3f * g); // y suena
}

TEST_CASE("ws186 floor toggles do not allocate in the audio thread", "[ws186][graph][rt]")
{
    // 8 canales con envío post-fader a un bus; el hilo de audio renderiza 4000 bloques con el contador de asignaciones
    // armado mientras main lleva faders y envíos a -60, por debajo, justo por encima, a 0 dB y a mute.
    constexpr int kBlock = 64;
    constexpr int kChannels = 8;
    constexpr int kBlocks = 4000;
    GraphHost host(kBlock, kChannels, kChannels + 1);
    RackLayout rack;
    for (std::uint32_t c = 1; c <= kChannels; ++c)
    {
        ChannelStrip strip = linearChannel(c, {static_cast<int>(c)}, {static_cast<int>(c)}, {});
        strip.sends = {sendToBus(c, kChannels + 1)};
        rack.channels.push_back(strip);
    }
    rack.channels.push_back(busChannel(kChannels + 1, 1, {kChannels + 1}, {}));
    REQUIRE(host.commitRack(rack).ok());
    host.start();

    std::vector<std::vector<float>> ins(kChannels, std::vector<float>(kBlock));
    std::vector<std::vector<float>> outs(kChannels + 1, std::vector<float>(kBlock, 0.0f));
    std::vector<const float*> inPtrs;
    std::vector<float*> outPtrs;
    for (std::size_t c = 0; c < ins.size(); ++c)
    {
        for (int i = 0; i < kBlock; ++i)
            ins[c][static_cast<std::size_t>(i)] = 0.25f * std::sin(0.05f * static_cast<float>(i + 7 * c));
        inPtrs.push_back(ins[c].data());
    }
    for (auto& v : outs)
        outPtrs.push_back(v.data());

    std::atomic<bool> done{false};
    std::uint64_t allocations = 0;
    std::uint64_t deallocations = 0;
    bool finite = true;
    std::thread audio(
        [&]
        {
            const ScopedAllocationCounter counter;
            auto next = std::chrono::steady_clock::now();
            for (int b = 0; b < kBlocks; ++b)
            {
                next += std::chrono::microseconds(250); // espera activa, sin asignar: main intercala sus cambios
                while (std::chrono::steady_clock::now() < next)
                {
                }
                for (float* out : outPtrs)
                    std::fill_n(out, kBlock, 0.0f);
                const DeviceBlock device{
                    inPtrs.data(), kChannels, outPtrs.data(), kChannels + 1, kBlock, static_cast<std::uint64_t>(b), 0};
                host.graph.render(device);
                for (float* out : outPtrs)
                    finite = finite && std::isfinite(out[0]) && std::isfinite(out[kBlock - 1]);
            }
            allocations = counter.allocations();
            deallocations = counter.deallocations();
            done.store(true, std::memory_order_release);
        });

    constexpr float kLevels[] = {kFloorDb, -75.0f, kJustAboveDb, 0.0f, kFloorDb, -12.0f};
    int round = 0;
    while (!done.load(std::memory_order_acquire))
    {
        const auto c = static_cast<std::uint32_t>(1 + round % kChannels);
        const float db = kLevels[static_cast<std::size_t>(round) % std::size(kLevels)];
        host.graph.setChannelControl({ChannelId{c}, db, round % 13 == 0});
        host.graph.setSendControl(
            {ndNode(c), kLevels[static_cast<std::size_t>(round + 3) % std::size(kLevels)], false});
        ++round;
        // ~300 µs entre cambios (cada uno lo ve algún bloque). Con yield y no con sleep_for: en Windows sleep_for de
        // 500 µs duerme ~15 ms (resolución del temporizador) y main sólo daría ~66 rondas en el segundo de audio.
        const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(300);
        while (std::chrono::steady_clock::now() < until && !done.load(std::memory_order_acquire))
            std::this_thread::yield();
    }
    audio.join();
    host.graph.runMaintenance();

    INFO("rondas de main: " << round);
    CHECK(round > 100);
    CHECK(allocations == 0);
    CHECK(deallocations == 0);
    CHECK(finite);
    CHECK(host.graph.transitionBlocks() == 0);
    CHECK(host.graph.oversizeBlocks() == 0);
}
