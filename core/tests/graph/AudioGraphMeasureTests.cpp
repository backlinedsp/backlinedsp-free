// WS-011 (b): medidas del render completo de AudioGraph (fundidos, controles con rampa, bypass, medidores y recall) en
// el escenario 64x8+8 del anexo F, y medida del fundido de 1 bloque con buffers de 32 ("verificar en WS-011", ADR-0006
// §5 y anexo I). Tests ocultos (etiqueta [.][measure]): no corren en ctest; se lanzan a mano en Release para
// el informe de WS-011 (b). T32 completo es de WS-011(c).

#include "../support/ScopedTestThread.h"
#include "GraphHost.h"
#include "graph/GraphCompiler.h"
#include "graph/HostControls.h"
#include "graph/Transition.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <numbers>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;

namespace
{
using Clock = std::chrono::steady_clock;

/// WS-211: ¿variable de entorno `name` = "1"? (sin getenv, que MSVC marca como inseguro). Para elegir la variante de
/// una medida sin otro binario.
bool envFlag(const char* name)
{
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t length = 0;
    const bool set = _dupenv_s(&value, &length, name) == 0 && value != nullptr && value[0] == '1';
    std::free(value);
    return set;
#else
    const char* value = std::getenv(name);
    return value != nullptr && value[0] == '1';
#endif
}

double msOf(Clock::duration d)
{
    return std::chrono::duration<double, std::milli>(d).count();
}

double percentile(std::vector<double> v, double p)
{
    std::sort(v.begin(), v.end());
    const auto at = static_cast<std::size_t>(p * static_cast<double>(v.size()));
    return v[std::min(v.size() - 1, at)];
}

double kib(std::size_t bytes)
{
    return static_cast<double>(bytes) / 1024.0;
}

constexpr std::uint32_t kSpare = 1001;

/// Bloques de render directos sobre el grafo (sin el historial de GraphHost), con buffers preparados una vez.
class DirectRender
{
public:
    DirectRender(GraphHost& host) : host_(host)
    {
        ins_.assign(static_cast<std::size_t>(host.numInputs),
                    std::vector<float>(static_cast<std::size_t>(host.maxBlock)));
        outs_.assign(static_cast<std::size_t>(host.numOutputs),
                     std::vector<float>(static_cast<std::size_t>(host.maxBlock)));
        for (std::size_t c = 0; c < ins_.size(); ++c)
        {
            for (std::size_t i = 0; i < ins_[c].size(); ++i)
                ins_[c][i] = 0.25f * std::sin(0.05f * static_cast<float>(i + 7 * c));
            inPtrs_.push_back(ins_[c].data());
        }
        for (auto& v : outs_)
            outPtrs_.push_back(v.data());
    }

    /// Un bloque; devuelve su duración en ms (sólo render()).
    double block()
    {
        for (float* out : outPtrs_)
            std::fill_n(out, host_.maxBlock, 0.0f);
        const DeviceBlock device{
            inPtrs_.data(), host_.numInputs, outPtrs_.data(), host_.numOutputs, host_.maxBlock, count_++, 0};
        const auto start = Clock::now();
        host_.graph.render(device);
        return msOf(Clock::now() - start);
    }

private:
    GraphHost& host_;
    std::vector<std::vector<float>> ins_;
    std::vector<std::vector<float>> outs_;
    std::vector<const float*> inPtrs_;
    std::vector<float*> outPtrs_;
    std::uint64_t count_ = 0;
};

/// Conexiones con algún bit de fundido en los dos planes de una transición before -> after (con markTransition()).
std::pair<int, int> fadedEdges(const GraphDescription& before, const GraphDescription& after,
                               std::span<const graph_detail::PluginSlot> slots, int maxBlock)
{
    graph_detail::DelayLinePool pool;
    graph_detail::CompileRequest request;
    request.plugins = slots;
    request.maxBlockSize = maxBlock;
    request.description = &before;
    auto a = graph_detail::compileGraph(request, pool);
    request.description = &after;
    auto b = graph_detail::compileGraph(request, pool);
    graph_detail::markTransition(*a.graph, *b.graph);
    const auto count = [](const CompiledGraph& g)
    {
        return static_cast<int>(
            std::count_if(g.edgeFade.begin(), g.edgeFade.end(), [](std::uint8_t f) { return f != 0; }));
    };
    return {count(*a.graph), count(*b.graph)};
}

// --- Medida espectral del fundido ----------------------------------------------------------------------------------

void fft(std::vector<std::complex<double>>& a)
{
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i)
    {
        std::size_t bit = n >> 1;
        for (; (j & bit) != 0; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(a[i], a[j]);
    }
    for (std::size_t len = 2; len <= n; len <<= 1)
    {
        const double angle = -2.0 * std::numbers::pi / static_cast<double>(len);
        const std::complex<double> wlen(std::cos(angle), std::sin(angle));
        for (std::size_t i = 0; i < n; i += len)
        {
            std::complex<double> w(1.0);
            for (std::size_t j = 0; j < len / 2; ++j)
            {
                const auto u = a[i + j];
                const auto v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }
}

constexpr double kFs = 48000.0;
constexpr std::size_t kWindow = 8192;

/// Energía a más de `offsetHz` por encima del tono, relativa a la energía del tono (+-8 bins), en dB, en una ventana
/// Blackman-Harris de 8192 muestras centrada en `center`. Las fugas del propio tono quedan por debajo de -92 dB.
double splatterDb(const std::vector<float>& y, std::size_t center, double toneHz, double offsetHz)
{
    std::vector<std::complex<double>> a(kWindow);
    for (std::size_t i = 0; i < kWindow; ++i)
    {
        const double t = static_cast<double>(i) / static_cast<double>(kWindow - 1);
        const double w = 0.35875 - 0.48829 * std::cos(2 * std::numbers::pi * t) +
                         0.14128 * std::cos(4 * std::numbers::pi * t) - 0.01168 * std::cos(6 * std::numbers::pi * t);
        a[i] = w * static_cast<double>(y[center - kWindow / 2 + i]);
    }
    fft(a);
    const double binHz = kFs / static_cast<double>(kWindow);
    const auto toneBin = static_cast<std::size_t>(std::lround(toneHz / binHz));
    double tone = 0.0;
    for (std::size_t k = toneBin - 8; k <= toneBin + 8; ++k)
        tone += std::norm(a[k]);
    double splatter = 0.0;
    const auto firstBin = static_cast<std::size_t>(std::ceil((toneHz + offsetHz) / binHz));
    for (std::size_t k = firstBin; k < kWindow / 2; ++k)
        splatter += std::norm(a[k]);
    return 10.0 * std::log10(std::max(splatter, 1e-30) / tone);
}

double tone(double hz, std::int64_t n)
{
    return 0.5 * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(n) / kFs + 0.3);
}

/// Señal sintética de una transición en la muestra `at`: el contenido viejo (tono) se funde de salida en `fade`
/// muestras y el nuevo (el tono retrasado `delay`) de entrada en las `fade` siguientes, tras `gap` muestras de
/// silencio, como el anexo A. Un plugin nuevo con latencia funde su entrada, así que su salida sube `gap` = latencia
/// muestras más tarde. fade = 0: cambio duro sin fundido (el clic de referencia).
std::vector<float> synthetic(double hz, int fade, int delay, int gap, std::size_t length, std::size_t at)
{
    std::vector<float> y(length);
    for (std::size_t i = 0; i < length; ++i)
    {
        const auto n = static_cast<std::int64_t>(i);
        const double oldValue = tone(hz, n);
        const double newValue = tone(hz, n - delay);
        double value = 0.0;
        if (fade == 0)
            value = i < at ? oldValue : newValue;
        else if (i < at)
            value = oldValue;
        else if (i < at + static_cast<std::size_t>(fade))
            value = oldValue * fadeOutGain(static_cast<int>(i - at), fade);
        else if (i < at + static_cast<std::size_t>(fade + gap))
            value = 0.0;
        else if (i < at + static_cast<std::size_t>(2 * fade + gap))
            value = newValue * fadeInGain(static_cast<int>(i - at) - fade - gap, fade);
        else
            value = newValue;
        y[i] = static_cast<float>(value);
    }
    return y;
}

/// La misma transición producida por AudioGraph: ch1 in -> out y se inserta un plugin de latencia `delay` (delay 0:
/// el mismo contenido, sólo el hueco del fundido). Devuelve la salida y la muestra del bloque k.
std::pair<std::vector<float>, std::size_t> fromGraph(double hz, int block, int delay)
{
    GraphHost host(block, 1, 1);
    host.addPlugin(1, 1, lat(delay));
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {})}}).ok());
    host.start();
    const InputFn input = [hz](int, std::int64_t n) { return static_cast<float>(tone(hz, n)); };
    const int warmBlocks = static_cast<int>(kWindow) / block;
    host.render(warmBlocks, input);
    REQUIRE(host.commitRack({{linearChannel(1, {1}, {1}, {1})}}).ok());
    const auto at = static_cast<std::size_t>(host.position());
    host.render(warmBlocks, input);
    return {host.out(1), at};
}
} // namespace

TEST_CASE("measure: transition fade length versus block size (32 samples)", "[.][measure]")
{
    std::printf(
        "\n=== WS-011 (b): fundido de transición frente al tamaño de bloque (48 kHz, tono de amplitud 0,5) ===\n");
    std::printf("Energía a más de 2 kHz por encima del tono, relativa al tono (dB), ventana Blackman-Harris de 8192\n");
    std::printf("centrada en la transición. 'hueco': mismo contenido (insertar un plugin de latencia 0). 'cambio':\n");
    std::printf("el contenido nuevo es el viejo retrasado 37 muestras, sin silencio entre medias (peor caso de un\n");
    std::printf("cambio de contenido). 'sin fundido' = cambio duro: el clic de referencia.\n\n");
    const std::size_t length = 2 * kWindow;
    const std::size_t at = kWindow - 32;
    std::printf("%-8s %-7s %10s %10s %10s %10s %10s %10s\n", "tono", "caso", "sin fundido", "L=32", "L=64", "L=128",
                "L=256", "L=480");
    for (double hz : {100.0, 1000.0, 5000.0})
        for (int delay : {0, 37})
        {
            std::printf("%-8.0f %-7s", hz, delay == 0 ? "hueco" : "cambio");
            const double hard =
                delay == 0 ? -999.0 : splatterDb(synthetic(hz, 0, delay, 0, length, at), at, hz, 2000.0);
            if (delay == 0)
                std::printf(" %10s", "-");
            else
                std::printf(" %10.1f", hard);
            for (int fade : {32, 64, 128, 256, 480})
                std::printf(" %10.1f", splatterDb(synthetic(hz, fade, delay, 0, length, at),
                                                  at + static_cast<std::size_t>(fade), hz, 2000.0));
            std::printf("\n");
        }

    // Comprobación del modelo con la salida real de AudioGraph. Desde WS-011 (c) el fundido dura K = ⌈64/N⌉ bloques
    // (fundido mínimo de 64 muestras, anexo I punto 5): con N = 32 la salida real debe coincidir con el modelo de
    // L = 64 y no con el de L = 32. Con N = 64, K = 1 y L = N, como en (b).
    std::printf("\nAudioGraph real frente al modelo sintético con L = K N (K = ⌈64/N⌉, WS-011 c). En 'cambio' el\n");
    std::printf(
        "plugin insertado (latencia 37) funde su entrada: la señal nueva sube 37 muestras después del hueco.\n");
    std::printf("%-8s %-7s %-4s %-4s %12s %12s %12s %16s\n", "tono", "caso", "N", "L", "AudioGraph", "modelo L",
                "dif. máx.", "modelo L = N (b)");
    for (double hz : {100.0, 1000.0})
        for (int delay : {0, 37})
            for (int block : {32, 64})
            {
                const int fade = static_cast<int>(graph_detail::transitionFadeBlocks(block)) * block;
                const auto [out, k] = fromGraph(hz, block, delay);
                const std::size_t center = k + static_cast<std::size_t>(fade);
                const double real = splatterDb(out, center, hz, 2000.0);
                const auto model = synthetic(hz, fade, delay, delay, out.size(), k);
                const auto oneBlock = synthetic(hz, block, delay, delay, out.size(), k);
                double maxDiff = 0.0;
                for (std::size_t i = k - kWindow / 4; i < k + kWindow / 4; ++i)
                    maxDiff = std::max(maxDiff, std::fabs(static_cast<double>(out[i]) - model[i]));
                std::printf("%-8.0f %-7s %-4d %-4d %12.1f %12.1f %12.2e %16.1f\n", hz, delay == 0 ? "hueco" : "cambio",
                            block, fade, real, splatterDb(model, center, hz, 2000.0), maxDiff,
                            splatterDb(oneBlock, k + static_cast<std::size_t>(block), hz, 2000.0));
            }

    // Pendiente máxima de la rampa (A/L por muestra) y duración del hueco.
    std::printf("\nPendiente del fundido A/L (A = 0,5) y hueco total (2 L):\n");
    for (int fade : {32, 64, 128})
        std::printf("  L = %3d: %.4f por muestra; hueco %.2f ms\n", fade, 0.5 / fade, 2.0 * fade * 1000.0 / kFs);
}

TEST_CASE("measure: audio graph render of the 64x8+8 scenario (b)", "[.][measure]")
{
    std::printf("\n=== WS-011 (b): render completo de AudioGraph, escenario 64x8+8 (fakes de coste nulo) ===\n");
    // WS-211: con BACKLINEDSP_MEASURE_STAGE_METERS=1 la medición de las etapas va encendida (por defecto, apagada).
    const bool stageMeters = envFlag("BACKLINEDSP_MEASURE_STAGE_METERS");
    std::printf("WS-211: medición de las etapas %s\n", stageMeters ? "ENCENDIDA" : "apagada (por defecto)");
    // WS-211: con BACKLINEDSP_MEASURE_STAGE_GAIN=1, ch1 lleva +0,5 dB de entrada (una ganancia distinta de 0 dB en un
    // canal).
    const bool stageGainOne = envFlag("BACKLINEDSP_MEASURE_STAGE_GAIN");
    if (stageGainOne)
        std::printf("WS-211: ch1 con +0,5 dB de entrada\n");
    // WS-219 (b1-CA8): con BACKLINEDSP_MEASURE_LISTEN=1, «Escuchar entrada» en ch1..ch8 (sus pre cruzan al seco; los
    // plugins siguen procesando). Un binario anterior a WS-219 la ignora.
    const bool listenEight = envFlag("BACKLINEDSP_MEASURE_LISTEN");
    if (listenEight)
        std::printf("WS-219: escucha de la entrada en ch1..ch8\n");
    for (const auto& [block, worst] : {std::pair{64, false}, std::pair{64, true}, std::pair{512, false}})
    {
        GraphHost host(block, 128, 144);
        RackLayout rack = buildScenario([&host](std::uint32_t id, const FakePlugin::Config& config)
                                        { host.addPlugin(id, 2, config); }, worst, true);
        FakePlugin::Config spareConfig = lat(32);
        spareConfig.zeroCost = true;
        host.addPlugin(kSpare, 2, spareConfig);
        RackLayout withSpare = rack;
        withSpare.channels[1].chain.insert(withSpare.channels[1].chain.begin() + 3, PluginId{kSpare});

        // commit() con el callback parado (primera compilación, reserva líneas) y después en marcha.
        auto start = Clock::now();
        REQUIRE(host.commitRack(rack).ok());
        const double firstCommit = msOf(Clock::now() - start);
        host.start();
        host.graph.setStageMeters(stageMeters); // WS-211
        if (stageGainOne)
            host.graph.setChannelStageControl({ChannelId{1}, 0.5f}); // WS-211: la rampa acaba en el calentamiento
        if (listenEight)
            for (std::uint32_t c = 1; c <= 8; ++c)
                host.graph.setInputListen(ChannelId{c}, true); // WS-219: la rampa (5 ms) acaba en el calentamiento
        const std::size_t pdcLinesAtStart = host.graph.committer().delayLines().lineCount();
        const std::size_t pdcBytesAtStart = host.graph.committer().delayLines().memoryBytes();
        const std::size_t bypassBytesAtStart = host.graph.bypassLines().memoryBytes();
        DirectRender render(host);
        for (int i = 0; i < 50; ++i)
            render.block();

        std::vector<double> commitMs;
        std::vector<double> stagingMs;
        std::vector<double> adoptMs;
        for (int i = 0; i < 20; ++i)
        {
            start = Clock::now();
            REQUIRE(host.commitRack(i % 2 == 0 ? withSpare : rack).ok());
            commitMs.push_back(msOf(Clock::now() - start));
            stagingMs.push_back(render.block()); // bloque k: markTransition + fundido de salida
            adoptMs.push_back(render.block());   // bloque k+1: adopción + fundido de entrada
            for (int j = 0; j < 8; ++j)
                render.block();
            host.graph.runMaintenance();
        }
        // Latencia en caliente de pl1 (o de pl2 si no es el peor perfil): retardos que cambian en todo un grupo.
        std::vector<double> hotStaging;
        std::vector<double> hotAdopt;
        for (int i = 0; i < 20; ++i)
        {
            host.plugin(2).setLatency(i % 2 == 0 ? 600 : 0);
            REQUIRE(host.commitRack(rack).ok());
            hotStaging.push_back(render.block());
            hotAdopt.push_back(render.block());
            for (int j = 0; j < 8; ++j)
                render.block();
            host.graph.runMaintenance();
        }
        host.plugin(2).setLatency(0);
        REQUIRE(host.commitRack(rack).ok());
        for (int j = 0; j < 10; ++j)
            render.block();
        host.graph.runMaintenance();

        // Lo mismo con main en otro hilo, como en el motor: la compilación no ensucia la caché del hilo de audio. El
        // audio va a 0,25 ms por bloque como mínimo y clasifica cada bloque por el contador de transiciones.
        struct Timed
        {
            double ms = 0.0;
            int kind = 0;   ///< 0 normal, 1 bloque k (escenifica), 2 bloque k+1 (adopta)
            int change = 0; ///< 0 insertar plugin, 1 latencia en caliente
        };
        std::vector<Timed> timed;
        timed.reserve(200000);
        std::atomic<bool> stop{false};
        std::atomic<int> change{0};
        // WS-065: si un REQUIRE de main lanza, se para y se une al salir en vez de terminar el proceso.
        test::ScopedTestThread audio(
            [&]
            {
                auto next = Clock::now();
                std::uint64_t seen = host.graph.transitionBlocks();
                bool adoptNext = false;
                while (!stop.load(std::memory_order_acquire))
                {
                    next += std::chrono::microseconds(250);
                    while (Clock::now() < next)
                    {
                    }
                    const double t = render.block();
                    const std::uint64_t now = host.graph.transitionBlocks();
                    const int kind = now != seen ? 1 : (adoptNext ? 2 : 0);
                    adoptNext = now != seen;
                    seen = now;
                    if (timed.size() < timed.capacity())
                        timed.push_back({t, kind, change.load(std::memory_order_relaxed)});
                }
            },
            [&] { stop.store(true, std::memory_order_release); });
        for (int i = 0; i < 40; ++i)
        {
            change.store(i < 20 ? 0 : 1, std::memory_order_relaxed);
            if (i < 20)
                REQUIRE(host.commitRack(i % 2 == 0 ? withSpare : rack).ok());
            else
            {
                host.plugin(2).setLatency(i % 2 == 0 ? 600 : 0);
                REQUIRE(host.commitRack(rack).ok());
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
            host.graph.runMaintenance();
        }
        audio.join();
        host.plugin(2).setLatency(0);
        REQUIRE(host.commitRack(rack).ok());
        for (int j = 0; j < 10; ++j)
            render.block();
        host.graph.runMaintenance();
        const auto pick = [&timed](int kind, int which)
        {
            std::vector<double> v;
            for (const Timed& t : timed)
                if (t.kind == kind && (kind == 0 || t.change == which))
                    v.push_back(t.ms);
            return v.empty() ? std::vector<double>{0.0} : v;
        };
        const std::vector<double> threadedSteady = pick(0, 0);
        const std::vector<double> threadedInsertK = pick(1, 0);
        const std::vector<double> threadedInsertK1 = pick(2, 0);
        const std::vector<double> threadedHotK = pick(1, 1);
        const std::vector<double> threadedHotK1 = pick(2, 1);

        // Bloques estables, sin y con rampas activas en los 64 trims y los 512 envíos.
        std::vector<double> steady;
        for (int i = 0; i < 2000; ++i)
            steady.push_back(render.block());
        std::vector<double> ramping;
        for (int round = 0; round < 20; ++round)
        {
            for (std::uint32_t c = 1; c <= 72; ++c)
                host.graph.setChannelControl({ChannelId{c}, round % 2 == 0 ? -6.0f : 0.0f, false});
            for (std::uint32_t s = 1; s <= 512; ++s)
                host.graph.setSendControl({ndNode(s), round % 2 == 0 ? -3.0f : 0.0f, false});
            for (int i = 0; i < 3; ++i)
                ramping.push_back(render.block());
            for (int i = 0; i < 10; ++i)
                render.block();
        }
        std::vector<double> bypassing;
        for (int round = 0; round < 20; ++round)
        {
            for (std::uint32_t p = 1; p <= 520; p += 3)
                host.graph.setPluginControl({PluginId{p}, round % 2 == 0});
            for (int i = 0; i < 3; ++i)
                bypassing.push_back(render.block());
            for (int i = 0; i < 10; ++i)
                render.block();
        }
        // WS-211: rampas en las 72 etapas (ganancia de entrada; WS-215 retiró la de salida de la cadena). Va después de
        // todo lo anterior para que las líneas de siempre se comparen igual con un binario anterior a WS-211.
        std::vector<double> stageRamping;
        for (int round = 0; round < 20; ++round)
        {
            for (std::uint32_t c = 1; c <= 72; ++c)
                host.graph.setChannelStageControl({ChannelId{c}, round % 2 == 0 ? 6.0f : 0.0f});
            for (int i = 0; i < 3; ++i)
                stageRamping.push_back(render.block());
            for (int i = 0; i < 10; ++i)
                render.block();
        }

        const double period = 1000.0 * block / 48000.0;
        const auto pct = [period](double v) { return 100.0 * v / period; };
        std::printf("\n-- N = %d, perfil %s --\n", block, worst ? "peor (1074 en ch1)" : "típico");
        std::printf("commit() primero (callback parado, reserva líneas): %.2f ms\n", firstCommit);
        std::printf("commit() en marcha (insertar/quitar un plugin en ch2): mediana %.2f ms, máx %.2f ms\n",
                    percentile(commitMs, 0.5), percentile(commitMs, 1.0));
        std::printf("bloque estable: mediana %.3f ms (%.1f %% del periodo de %.2f ms), p99 %.3f ms, máx %.3f ms\n",
                    percentile(steady, 0.5), pct(percentile(steady, 0.5)), period, percentile(steady, 0.99),
                    percentile(steady, 1.0));
        std::printf(
            "Transiciones con main en el mismo hilo (la compilación acaba de ensuciar la caché: cota superior):\n");
        std::printf("bloque k (escenifica, funde de salida), insertar plugin: mediana %.3f ms (%.1f %%), máx %.3f ms\n",
                    percentile(stagingMs, 0.5), pct(percentile(stagingMs, 0.5)), percentile(stagingMs, 1.0));
        std::printf("bloque k+1 (adopta, funde de entrada), insertar plugin: mediana %.3f ms (%.1f %%), máx %.3f ms\n",
                    percentile(adoptMs, 0.5), pct(percentile(adoptMs, 0.5)), percentile(adoptMs, 1.0));
        std::printf("bloque k, latencia en caliente de pl2 (0 <-> 600): mediana %.3f ms (%.1f %%), máx %.3f ms\n",
                    percentile(hotStaging, 0.5), pct(percentile(hotStaging, 0.5)), percentile(hotStaging, 1.0));
        std::printf("bloque k+1, latencia en caliente: mediana %.3f ms (%.1f %%), máx %.3f ms\n",
                    percentile(hotAdopt, 0.5), pct(percentile(hotAdopt, 0.5)), percentile(hotAdopt, 1.0));
        std::printf("Transiciones con main en otro hilo (como en el motor; %zu bloques medidos):\n", timed.size());
        std::printf("  bloque normal: mediana %.3f ms (%.1f %%), p99 %.3f ms\n", percentile(threadedSteady, 0.5),
                    pct(percentile(threadedSteady, 0.5)), percentile(threadedSteady, 0.99));
        std::printf("  insertar plugin: bloque k mediana %.3f ms (%.1f %%), máx %.3f; bloque k+1 mediana %.3f ms "
                    "(%.1f %%), máx %.3f (%zu transiciones)\n",
                    percentile(threadedInsertK, 0.5), pct(percentile(threadedInsertK, 0.5)),
                    percentile(threadedInsertK, 1.0), percentile(threadedInsertK1, 0.5),
                    pct(percentile(threadedInsertK1, 0.5)), percentile(threadedInsertK1, 1.0), threadedInsertK.size());
        std::printf("  latencia en caliente: bloque k mediana %.3f ms (%.1f %%), máx %.3f; bloque k+1 mediana %.3f ms "
                    "(%.1f %%), máx %.3f (%zu transiciones)\n",
                    percentile(threadedHotK, 0.5), pct(percentile(threadedHotK, 0.5)), percentile(threadedHotK, 1.0),
                    percentile(threadedHotK1, 0.5), pct(percentile(threadedHotK1, 0.5)), percentile(threadedHotK1, 1.0),
                    threadedHotK.size());
        std::printf("bloque con rampas en 72 trims y 512 envíos: mediana %.3f ms (%.1f %%), máx %.3f ms\n",
                    percentile(ramping, 0.5), pct(percentile(ramping, 0.5)), percentile(ramping, 1.0));
        std::printf("bloque con rampas de bypass en 174 plugins: mediana %.3f ms (%.1f %%), máx %.3f ms\n",
                    percentile(bypassing, 0.5), pct(percentile(bypassing, 0.5)), percentile(bypassing, 1.0));
        std::printf(
            "WS-211: bloque con rampas en las 72 etapas (entrada y salida): mediana %.3f ms (%.1f %%), máx %.3f "
            "ms\n",
            percentile(stageRamping, 0.5), pct(percentile(stageRamping, 0.5)), percentile(stageRamping, 1.0));
        std::printf("transiciones contadas: %llu bloques k\n",
                    static_cast<unsigned long long>(host.graph.transitionBlocks()));

        // Memoria de los recursos estables de AudioGraph: tras prepareToRender (comparable con el anexo F) y al final,
        // después de las transiciones (una línea que crece con la latencia en caliente se reutiliza al bajar).
        std::printf("líneas tras prepareToRender: PDC %zu, %.0f KiB; bypass %.0f KiB\n", pdcLinesAtStart,
                    kib(pdcBytesAtStart), kib(bypassBytesAtStart));
        std::printf(
            "líneas al final (tras la latencia en caliente de pl2 a 600): PDC %zu, %.0f KiB; bypass %zu, %.0f KiB\n",
            host.graph.committer().delayLines().lineCount(), kib(host.graph.committer().delayLines().memoryBytes()),
            host.graph.bypassLines().lineCount(), kib(host.graph.bypassLines().memoryBytes()));
        // WS-050 (c): seco del pánico en la entrada de cada canal con cruce (una línea y un bloque por canal).
        std::printf("líneas del seco del pánico: %zu, %.0f KiB; bloques de cruce %zu (%zu B)\n",
                    host.graph.panicLines().lineCount(), kib(host.graph.panicLines().memoryBytes()),
                    host.graph.panicBlockCount(), sizeof(graph_detail::ChannelPanicBlock));
        std::printf("bloques de control: %zu (trim/envío %zu B, plugin %zu B): %.0f KiB\n",
                    host.graph.controlBlockCount(), sizeof(graph_detail::GainControlBlock),
                    sizeof(graph_detail::PluginControlBlock),
                    kib(72 * sizeof(graph_detail::GainControlBlock) + 512 * sizeof(graph_detail::GainControlBlock) +
                        521 * sizeof(graph_detail::PluginControlBlock)));
        std::printf("medidores: %zu puntos-lane\n", host.graph.meters().meterCount());

        // Conexiones que funde cada transición con la identidad local (anexo I).
        std::vector<graph_detail::PluginSlot> slots;
        for (std::uint32_t id = 1; id <= 520; ++id)
            slots.push_back({PluginId{id}, host.graph.findPlugin(PluginId{id}), 2, 0, 0});
        slots.push_back({PluginId{kSpare}, host.graph.findPlugin(PluginId{kSpare}), 2, 0, 0});
        const GraphDescription base = describeRack(rack);
        const auto [insertOut, insertIn] = fadedEdges(base, describeRack(withSpare), slots, block);
        RackLayout noSend = rack;
        noSend.channels[0].sends.erase(noSend.channels[0].sends.begin());
        const auto [sendOut, sendIn] = fadedEdges(base, describeRack(noSend), slots, block);
        std::printf("conexiones fundidas (salida / entrada): insertar un plugin en ch2 %d / %d; quitar un envío de "
                    "ch1 %d / %d (con la identidad recursiva de (a): 562 al cambiar un envío)\n",
                    insertOut, insertIn, sendOut, sendIn);
    }
}

TEST_CASE("measure: ws211 stage gains cost interleaved in the annex F scenario", "[.][measure][ws211a-measure]")
{
    // WS-211 (a): coste de las ganancias de etapa en el MISMO proceso, con cinco grafos iguales del anexo F (fakes de
    // coste nulo) procesados por turnos en tandas de 24 bloques (se descartan los 4 primeros de cada tanda: caché), así
    // la deriva del portátil afecta a todos por igual:
    //   base   = sin ganancias de etapa enlazadas (AudioGraphOptions::stageGains = false: el plan de antes de WS-211);
    //   off    = con ellas a 0 dB y la medición de etapas apagada (lo que sale por defecto);
    //   off+g  = como off, con todas las etapas a +0,5 dB en reposo (se ve el coste de la multiplicación que a 0 dB se
    //            salta: applyRampedGain no toca la señal con la rampa en reposo y ganancia 1);
    //   on     = con la medición de etapas encendida (a 0 dB);
    //   on+g   = encendida y a +0,5 dB.
    std::printf(
        "\n=== WS-211 (a): coste de las ganancias de etapa, anexo F, grafos intercalados en el mismo proceso ===\n");
    for (const int block : {64, 512})
    {
        constexpr int kVariants = 5;
        const char* names[kVariants] = {"base (sin etapas)", "off (0 dB)", "off (+0,5 dB)", "on (0 dB)",
                                        "on (+0,5 dB)"};
        std::vector<std::unique_ptr<GraphHost>> hosts;
        std::vector<std::unique_ptr<DirectRender>> renders;
        for (int v = 0; v < kVariants; ++v)
        {
            hosts.push_back(std::make_unique<GraphHost>(block, 128, 144, 48000.0, kGraphRetireQueueCapacity, true,
                                                        nullptr, v != 0));
            GraphHost& host = *hosts.back();
            const RackLayout rack = buildScenario([&host](std::uint32_t id, const FakePlugin::Config& config)
                                                  { host.addPlugin(id, 2, config); }, false, true);
            REQUIRE(host.commitRack(rack).ok());
            host.start();
            host.graph.setStageMeters(v >= 3);
            if (v == 2 || v == 4)
                for (std::uint32_t c = 1; c <= 72; ++c)
                    host.graph.setChannelStageControl({ChannelId{c}, 0.5f});
            renders.push_back(std::make_unique<DirectRender>(host));
            for (int i = 0; i < 200; ++i) // rampas acabadas, fundidos de arranque hechos, caché caliente
                renders.back()->block();
        }
        const int rounds = block == 64 ? 400 : 120;
        std::vector<std::vector<double>> times(kVariants);
        for (int round = 0; round < rounds; ++round)
            for (int k = 0; k < kVariants; ++k)
            {
                const int v = (round + k) % kVariants; // el orden rota en cada ronda
                for (int i = 0; i < 24; ++i)
                {
                    const double ms = renders[static_cast<std::size_t>(v)]->block();
                    if (i >= 4)
                        times[static_cast<std::size_t>(v)].push_back(ms);
                }
            }
        const double base = percentile(times[0], 0.5);
        std::printf("\n-- N = %d, perfil típico, %zu bloques medidos por variante --\n", block, times[0].size());
        for (int v = 0; v < kVariants; ++v)
        {
            const auto& t = times[static_cast<std::size_t>(v)];
            const double median = percentile(t, 0.5);
            std::printf("  %-18s mediana %8.2f µs  p10 %8.2f µs  p90 %8.2f µs  -> %+6.2f %% (%+6.2f µs) sobre base\n",
                        names[v], 1000.0 * median, 1000.0 * percentile(t, 0.1), 1000.0 * percentile(t, 0.9),
                        100.0 * (median - base) / base, 1000.0 * (median - base));
        }
        std::printf("  medidores (puntos-lane) base %zu, con etapas %zu\n", hosts[0]->graph.meters().meterCount(),
                    hosts[1]->graph.meters().meterCount());
    }
}

namespace
{
/// Medidor con un solo acumulador (la versión anterior de MeterLane::write), para comparar.
float singleChainMeter(const float* samples, int numSamples, float& meanSquare, float alpha)
{
    float blockPeak = 0.0f;
    float sum = 0.0f;
    for (int i = 0; i < numSamples; ++i)
    {
        const float x = samples[i];
        blockPeak = std::max(blockPeak, std::fabs(x));
        sum += x * x;
    }
    meanSquare += alpha * (sum / static_cast<float>(numSamples) - meanSquare);
    return blockPeak;
}
} // namespace

TEST_CASE("measure: render cost breakdown against the (a) executor", "[.][measure]")
{
    // Medida intercalada (A/B) para que la carga de la máquina afecte igual a las dos: bloque a bloque, el render
    // completo de (b) (AudioGraphImpl::render: controles, bypass, medidores) y el ejecutor de (a) (acquire + runPlan
    // sin controles ni medidores) sobre el mismo escenario 64x8+8 con fakes de coste nulo.
    std::printf("\n=== WS-011 (b): desglose del bloque frente al ejecutor de (a), medida intercalada ===\n");
    for (const auto& [block, worst] : {std::pair{64, false}, std::pair{64, true}, std::pair{512, false}})
    {
        GraphHost host(block, 128, 144);
        GraphRig rig(block, 128, 144);
        const RackLayout rack = buildScenario([&host](std::uint32_t id, const FakePlugin::Config& config)
                                              { host.addPlugin(id, 2, config); }, worst, true);
        buildScenario(rig, worst, true);
        REQUIRE(host.commitRack(rack).ok());
        host.start();
        REQUIRE(rig.commitRack(rack).ok());
        DirectRender render(host);
        std::vector<std::vector<float>> ins(128, std::vector<float>(static_cast<std::size_t>(block), 0.1f));
        std::vector<std::vector<float>> outs(144, std::vector<float>(static_cast<std::size_t>(block), 0.0f));
        std::vector<const float*> inPtrs;
        std::vector<float*> outPtrs;
        for (auto& v : ins)
            inPtrs.push_back(v.data());
        for (auto& v : outs)
            outPtrs.push_back(v.data());
        const DeviceBlock device{inPtrs.data(), 128, outPtrs.data(), 144, block, 0, 0};
        const auto executorBlock = [&]
        {
            for (float* out : outPtrs)
                std::fill_n(out, block, 0.0f);
            const auto start = Clock::now();
            const GraphFrame frame = rig.committer.exchange().acquire();
            if (frame.live != nullptr)
                graph_detail::runPlan(*frame.live, device, block);
            return msOf(Clock::now() - start);
        };
        for (int i = 0; i < 100; ++i)
        {
            render.block();
            executorBlock();
        }
        std::vector<double> full;
        std::vector<double> executor;
        for (int i = 0; i < 3000; ++i)
        {
            full.push_back(render.block());
            executor.push_back(executorBlock());
        }

        // Medidores solos: 1184 lanes (72 trims y 520 plugins, 2 lanes) con un acumulador y con MeterLane::write.
        std::vector<graph_detail::MeterLane> lanes(1184);
        std::vector<float> samples(static_cast<std::size_t>(block));
        for (std::size_t i = 0; i < samples.size(); ++i)
            samples[i] = 0.3f * std::sin(0.01f * static_cast<float>(i));
        std::vector<float> squares(lanes.size(), 0.0f);
        float sink = 0.0f;
        std::vector<double> single;
        std::vector<double> multi;
        for (int round = 0; round < 300; ++round)
        {
            auto start = Clock::now();
            for (std::size_t l = 0; l < lanes.size(); ++l)
                sink += singleChainMeter(samples.data(), block, squares[l], 0.01f);
            single.push_back(msOf(Clock::now() - start));
            start = Clock::now();
            for (auto& lane : lanes)
                lane.write(samples.data(), block, 0.01f);
            multi.push_back(msOf(Clock::now() - start));
        }
        const double period = 1000.0 * block / 48000.0;
        std::printf("\n-- N = %d (periodo %.2f ms), perfil %s --\n", block, period, worst ? "peor" : "típico");
        std::printf("render completo (b): mediana %.3f ms (%.1f %%), p99 %.3f ms\n", percentile(full, 0.5),
                    100.0 * percentile(full, 0.5) / period, percentile(full, 0.99));
        std::printf("ejecutor de (a):     mediana %.3f ms (%.1f %%), p99 %.3f ms\n", percentile(executor, 0.5),
                    100.0 * percentile(executor, 0.5) / period, percentile(executor, 0.99));
        std::printf("1184 medidores: un acumulador %.3f ms; MeterLane::write (8 acumuladores) %.3f ms (%.1f %%)\n",
                    percentile(single, 0.5), percentile(multi, 0.5), 100.0 * percentile(multi, 0.5) / period);
        std::printf("(sumidero %.1f)\n", static_cast<double>(sink) * 0.0);
    }
}
