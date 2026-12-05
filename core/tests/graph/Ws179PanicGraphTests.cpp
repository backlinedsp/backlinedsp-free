// WS-179 (c): pánico urgente en el grafo. UrgentPanic (peticiones y confirmaciones) y su lectura en
// AudioGraphImpl::render(), una vez por bloque: una petición sin confirmar suena como el pánico, con la misma rampa de
// 5 ms y sin que main toque el grafo; un `off` de main no la quita; confirmada, vuelve a mandar el estado de main; sin
// asignar en 1000 conmutaciones; sobrevive a un commit y a prepareToRender(). Fakes de retardo puro con polaridad
// invertida (procesado -x, seco +x: cualquier fuga del procesado se ve como valor negativo). Nombres ASCII.

#include "../plugins/AllocationCounter.h"
#include "GraphHost.h"
#include "backlinedsp/audio/UrgentPanic.h"
#include "graph/HostControls.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;
using Catch::Approx;

namespace
{
float dcHalf(int, std::int64_t)
{
    return 0.5f;
}

int panicRamp48k()
{
    return graph_detail::panicRampSamples(48000.0);
}

std::unique_ptr<GraphHost> makeHost(const std::shared_ptr<UrgentPanic>& urgent, int block = 64, int inputs = 1,
                                    int outputs = 1)
{
    return std::make_unique<GraphHost>(block, inputs, outputs, 48000.0, kGraphRetireQueueCapacity, true, urgent);
}

float minFrom(const std::vector<float>& signal, std::size_t begin)
{
    float result = 1.0e9f;
    for (std::size_t i = begin; i < signal.size(); ++i)
        result = std::min(result, signal[i]);
    return result;
}

float maxFrom(const std::vector<float>& signal, std::size_t begin)
{
    float result = -1.0e9f;
    for (std::size_t i = begin; i < signal.size(); ++i)
        result = std::max(result, signal[i]);
    return result;
}
} // namespace

TEST_CASE("ws179 urgent: requests force panic until main acknowledges each one", "[ws179][urgent]")
{
    UrgentPanic urgent;
    CHECK_FALSE(urgent.forced());
    urgent.request();
    urgent.request();
    CHECK(urgent.forced());
    urgent.acknowledge();
    CHECK(urgent.forced()); // la segunda sigue sin confirmar
    urgent.acknowledge();
    CHECK_FALSE(urgent.forced());
    CHECK(urgent.requested() == 2);
    CHECK(urgent.acknowledged() == 2);

    // Un descuadre (confirmar de más) no oculta la petición siguiente: las confirmaciones nunca pasan de las
    // peticiones.
    urgent.acknowledge(5);
    CHECK(urgent.acknowledged() == 2);
    urgent.request();
    CHECK(urgent.forced());
    urgent.acknowledge(3);
    CHECK_FALSE(urgent.forced());
    CHECK(urgent.acknowledged() == urgent.requested());

    CHECK_FALSE(urgent.applied());
    urgent.setApplied(true);
    CHECK(urgent.applied());
}

TEST_CASE("ws179 urgent: concurrent requests are never lost", "[ws179][urgent]")
{
    // Cuatro hilos piden mientras "main" confirma lo que ya vio: al final todo está confirmado y nada sobra.
    UrgentPanic urgent;
    constexpr int kThreads = 4;
    constexpr int kPerThread = 20000;
    std::atomic<bool> go{false};
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t)
        threads.emplace_back(
            [&]
            {
                while (!go)
                    std::this_thread::yield();
                for (int i = 0; i < kPerThread; ++i)
                    urgent.request();
            });
    go = true;
    std::uint64_t acknowledged = 0;
    while (acknowledged < static_cast<std::uint64_t>(kThreads * kPerThread))
    {
        const auto seen = urgent.requested();
        if (seen > acknowledged)
        {
            urgent.acknowledge(seen - acknowledged);
            acknowledged = seen;
        }
    }
    for (auto& thread : threads)
        thread.join();
    CHECK(urgent.requested() == static_cast<std::uint64_t>(kThreads * kPerThread));
    CHECK(urgent.acknowledged() == urgent.requested());
    CHECK_FALSE(urgent.forced());
}

TEST_CASE("ws179 graph: an urgent request crossfades to dry in the next block without main", "[ws179][graph][panic]")
{
    auto urgent = std::make_shared<UrgentPanic>();
    auto host = makeHost(urgent);
    FakePlugin& pl1 = host->addPlugin(1, 1, lat(0, -1.0f));
    REQUIRE(host->commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    host->start();
    host->render(4, dcHalf);
    REQUIRE(host->out(1).back() == -0.5f); // procesado (polaridad invertida)
    const auto processed = pl1.processCount();

    // El hilo de red (o el pedal) pide el pánico: main no llama a setPanic ni bombea.
    const auto at = static_cast<std::size_t>(host->position());
    urgent->request();
    host->render(1, dcHalf, false);
    const auto ramp = static_cast<std::size_t>(panicRamp48k());
    REQUIRE(ramp == 240u);
    // Primer bloque tras la petición: la rampa de 5 ms ya va por 64 de 240 muestras.
    CHECK(host->out(1).back() == Approx(-0.5f + 64.0f / 240.0f).margin(0.01));
    host->render(3, dcHalf, false);     // 4 bloques = 256 muestras > rampa
    CHECK(host->out(1).back() == 0.5f); // seco exacto, en el segundo bloque ya más de la mitad
    CHECK(host->out(1)[at + 2 * 64 - 1] > 0.0f);
    CHECK_FALSE(host->graph.panic());      // el estado de main no cambió
    CHECK(pl1.processCount() > processed); // el plugin sigue procesando detrás del cruce
    // Sin clic: la misma pendiente que el pánico de main (un salto de 1,0 repartido en la rampa).
    CHECK(maxStep(host->out(1), at, at + ramp + 2) <= 1.0f / static_cast<float>(ramp) + 1e-5f);

    // Main aplica la orden y después la confirma: ningún bloque sale del seco.
    host->graph.setPanic(true);
    urgent->acknowledge();
    const auto applied = static_cast<std::size_t>(host->position());
    host->render(6, dcHalf);
    CHECK(minFrom(host->out(1), applied) == 0.5f);

    // Desde ahí manda main: al apagarlo vuelve al procesado con la rampa.
    host->graph.setPanic(false);
    host->render(6, dcHalf);
    CHECK(host->out(1).back() == -0.5f);
}

TEST_CASE("ws179 graph: an off from main never removes a pending urgent request", "[ws179][graph][panic]")
{
    auto urgent = std::make_shared<UrgentPanic>();
    auto host = makeHost(urgent);
    host->addPlugin(1, 1, lat(0, -1.0f));
    REQUIRE(host->commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    host->start();
    host->render(4, dcHalf);

    // Llega `on` urgente mientras main despacha un `on` y un `off` anteriores: el audio sigue en pánico.
    urgent->request();
    host->graph.setPanic(true);
    host->graph.setPanic(false);
    host->render(6, dcHalf);
    const auto held = static_cast<std::size_t>(host->position()) - 2 * 64;
    CHECK(minFrom(host->out(1), held) == 0.5f);

    // Main despacha la orden urgente (on) y la confirma: sigue en seco; un `off` posterior lo apaga.
    host->graph.setPanic(true);
    urgent->acknowledge();
    host->render(6, dcHalf);
    CHECK(host->out(1).back() == 0.5f);
    host->graph.setPanic(false);
    host->render(6, dcHalf);
    CHECK(host->out(1).back() == -0.5f);

    // Una orden urgente que main descarta (confirmada sin aplicarla) deja mandar a main: vuelve al procesado.
    urgent->request();
    host->render(6, dcHalf);
    CHECK(host->out(1).back() == 0.5f);
    urgent->acknowledge();
    host->render(6, dcHalf);
    CHECK(host->out(1).back() == -0.5f);
}

TEST_CASE("ws179 graph: urgent panic does not allocate during 1000 blocks of requests and acknowledgements",
          "[ws179][graph][panic][rt]")
{
    constexpr int kBlock = 64;
    constexpr int kChannels = 8;
    auto urgent = std::make_shared<UrgentPanic>();
    auto host = makeHost(urgent, kBlock, kChannels, kChannels + 2);
    RackLayout rack;
    for (std::uint32_t c = 1; c <= kChannels; ++c)
    {
        host->addPlugin(c, 1, lat(c % 2 == 0 ? 0 : 32 * static_cast<int>(c), -1.0f));
        ChannelStrip strip = linearChannel(c, {static_cast<int>(c)}, {static_cast<int>(c)}, {c});
        strip.sends = {sendToBus(c, kChannels + 1)};
        rack.channels.push_back(strip);
    }
    host->addPlugin(100, 2, lat(16));
    rack.channels.push_back(busChannel(kChannels + 1, 2, {kChannels + 1, kChannels + 2}, {100}));
    REQUIRE(host->commitRack(rack).ok());
    host->start();

    std::vector<std::vector<float>> ins(kChannels, std::vector<float>(kBlock));
    std::vector<std::vector<float>> outs(kChannels + 2, std::vector<float>(kBlock, 0.0f));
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

    // Una petición en los bloques pares y su confirmación en los impares, en el mismo hilo que hace de audio (el
    // contador cuenta las asignaciones de este hilo): el audio ve cada conmutación.
    std::uint64_t allocations = 0;
    std::uint64_t deallocations = 0;
    bool finite = true;
    {
        const ScopedAllocationCounter counter;
        for (int b = 0; b < 1000; ++b)
        {
            if (b % 2 == 0)
                urgent->request();
            else
                urgent->acknowledge();
            for (float* out : outPtrs)
                std::fill_n(out, kBlock, 0.0f);
            const DeviceBlock device{
                inPtrs.data(), kChannels, outPtrs.data(), kChannels + 2, kBlock, static_cast<std::uint64_t>(b), 0};
            host->graph.render(device);
            finite = finite && std::isfinite(outPtrs[0][kBlock - 1]) && std::isfinite(outPtrs[kChannels][0]);
        }
        allocations = counter.allocations();
        deallocations = counter.deallocations();
    }
    CHECK(allocations == 0);
    CHECK(deallocations == 0);
    CHECK(finite);
    CHECK_FALSE(urgent->forced());
    CHECK(host->graph.transitionBlocks() == 0);
}

TEST_CASE("ws179 graph: urgent panic survives a commit and a device restart", "[ws179][graph][panic]")
{
    auto urgent = std::make_shared<UrgentPanic>();
    auto host = makeHost(urgent);
    host->addPlugin(1, 1, lat(0, -1.0f));
    host->addPlugin(2, 1, lat(16, 0.25f));
    REQUIRE(host->commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    host->start();
    host->render(4, dcHalf);
    urgent->request();
    host->render(8, dcHalf);
    REQUIRE(host->out(1).back() == 0.5f);

    // Commit con la petición sin confirmar (main termina una carga): el canal sigue en su seco; no se oye nada del
    // procesado (sería negativo), sólo el hueco del retardo nuevo del seco (0 -> 16) fundido.
    const auto commitAt = static_cast<std::size_t>(host->position());
    REQUIRE(host->commitRack({{linearChannel(1, {1}, {1}, {1, 2})}}).ok());
    host->render(12, dcHalf);
    CHECK(host->out(1).back() == 0.5f);
    CHECK(minFrom(host->out(1), commitAt) >= 0.0f);
    CHECK_FALSE(host->graph.panic());

    // Reapertura del dispositivo (prepareToRender) con la petición aún sin confirmar: los bloques arrancan ya en el
    // pánico pedido (ronda 2, M3: main lee la petición al reiniciar). Sin fuga: ni una muestra del procesado, que sería
    // negativo (antes de M3, hasta una rampa por encima de -0,125).
    host->start(128);
    const auto restartAt = static_cast<std::size_t>(host->position());
    host->render(4, dcHalf);
    CHECK(host->out(1).back() == 0.5f);
    CHECK(minFrom(host->out(1), restartAt) >= 0.0f);

    // Main lo aplica y lo confirma; después lo apaga: vuelve el procesado.
    host->graph.setPanic(true);
    urgent->acknowledge();
    host->render(4, dcHalf);
    CHECK(host->out(1).back() == 0.5f);
    host->graph.setPanic(false);
    host->render(4, dcHalf);
    CHECK(host->out(1).back() == Approx(-0.125f).margin(1e-6));
    CHECK(maxFrom(host->out(1), host->out(1).size() - 128) < 0.0f);
}

TEST_CASE("ws179 graph: a channel that enters the graph while the panic is only requested is born dry",
          "[ws179][graph][panic]")
{
    // Ronda 2, M3: un canal (y su cruce de pánico) que entra con la petición sin confirmar nace ya cruzado: ni una
    // muestra de su procesado (negativo). Antes nacía en el estado de main y cruzaba en los 5 ms de la rampa.
    auto urgent = std::make_shared<UrgentPanic>();
    auto host = makeHost(urgent, 64, 2, 2);
    host->addPlugin(1, 1, lat(0, -1.0f));
    host->addPlugin(2, 1, lat(0, -1.0f));
    REQUIRE(host->commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    host->start();
    host->render(4, dcHalf);
    urgent->request();
    host->render(6, dcHalf);
    REQUIRE(host->out(1).back() == 0.5f);

    const auto commitAt = static_cast<std::size_t>(host->position());
    REQUIRE(host->commitRack({{linearChannel(1, {1}, {1}, {1}), linearChannel(2, {2}, {2}, {2})}}).ok());
    host->render(8, dcHalf);
    CHECK(minFrom(host->out(2), commitAt) >= 0.0f); // el canal nuevo nunca suena procesado
    CHECK(host->out(2).back() == 0.5f);
    CHECK(minFrom(host->out(1), commitAt) > 0.4999f);

    // Main aplica y confirma; después apaga: los dos canales vuelven al procesado.
    host->graph.setPanic(true);
    urgent->acknowledge();
    host->graph.setPanic(false);
    host->render(8, dcHalf);
    CHECK(host->out(1).back() == -0.5f);
    CHECK(host->out(2).back() == -0.5f);
}

TEST_CASE("ws179 graph: with the callback stopped an off from main keeps the requested panic", "[ws179][graph][panic]")
{
    // M3: setPanic(false) con el callback parado pone los bloques en su destino en el acto; con una petición sin
    // confirmar, ese destino sigue siendo el pánico.
    auto urgent = std::make_shared<UrgentPanic>();
    auto host = makeHost(urgent);
    host->addPlugin(1, 1, lat(0, -1.0f));
    REQUIRE(host->commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    urgent->request();
    host->graph.setPanic(true);
    host->graph.setPanic(false); // un `off` anterior a la petición, con el dispositivo aún cerrado
    host->start();
    host->render(2, dcHalf);
    CHECK(minFrom(host->out(1), 0) >= 0.0f);
    CHECK(host->out(1).back() == 0.5f);
    urgent->acknowledge();
    host->render(6, dcHalf);
    CHECK(host->out(1).back() == -0.5f);
}
