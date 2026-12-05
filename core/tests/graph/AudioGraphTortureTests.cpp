// WS-011 (c): AudioGraph con el plugin VST3 de tortura real (tools/torture-plugin, WS-020), cargado por la ruta del
// árbol de build (WS_TORTURE_VST3), sin dispositivo de audio ni ventanas. Un "hilo de audio" propio llama a render()
// con DeviceBlock sintéticos al ritmo de 64 muestras a 48 kHz; main despacha los mensajes de JUCE y llama a
// runMaintenance() cada kGraphMaintenanceIntervalMs.
//  - Saneado de NaN/Inf a la salida de un nodo Plugin con `output=nan` (ADR-0006 anexo I punto 5).
//  - Medida oculta de kLatencySettleMs: `latencyFromAudio` cada 80 ms durante 5 s, recompilaciones espurias con 100 y
//    150 ms de espera (06-measure-c.log).

#include "GraphTestUtils.h"
#include "graph/AudioGraphImpl.h"

#include "audio/JuceRuntime.h"
#include "plugins/JucePluginFormats.h"
#include "plugins/JucePluginInstance.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::test;

#ifndef WS_TORTURE_VST3
TEST_CASE("torture graph: plugin target not built", "[graph][torture]")
{
    SKIP("BACKLINEDSP_BUILD_TORTURE=OFF: el plugin de tortura no se construyó");
}
#else

namespace
{
using Clock = std::chrono::steady_clock;
using plugins_detail::JucePluginInstance;

constexpr float kMaxLatency = 16384.0f; // rango del parámetro `latency` del plugin de tortura
constexpr int kBlock = 64;
constexpr double kRate = 48000.0;

double msSince(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

void setEnv(const char* name, const std::string& value)
{
#if JUCE_WINDOWS
    _putenv_s(name, value.c_str()); // cadena vacía = borrar
#else
    if (value.empty())
        unsetenv(name);
    else
        setenv(name, value.c_str(), 1);
#endif
}

/// Carga el plugin de tortura con `config` (formato de WS_TORTURE), sin preparar.
std::unique_ptr<JucePluginInstance> loadTorture(const std::string& config)
{
    auto format = plugins_detail::createJuceVst3Format();
    REQUIRE(format != nullptr);
    auto path = std::filesystem::path(WS_TORTURE_VST3).lexically_normal();
    if (!path.has_filename())
        path = path.parent_path();
    const auto descriptions = format->describeFile(path);
    REQUIRE(!descriptions.empty());
    setEnv("WS_TORTURE", config);
    std::unique_ptr<PluginInstance> created;
    std::string error;
    format->instantiate(descriptions.front(), ProcessSetup{kRate, kBlock, 2},
                        [&](std::unique_ptr<PluginInstance> instance, std::string message)
                        {
                            created = std::move(instance);
                            error = std::move(message);
                        });
    setEnv("WS_TORTURE", "");
    INFO(error);
    REQUIRE(created != nullptr);
    JucePluginInstance* juce = plugins_detail::asJucePluginInstance(created.get());
    REQUIRE(juce != nullptr);
    created.release();
    return std::unique_ptr<JucePluginInstance>(juce);
}

/// Pone un valor "real" (0..maxValue) de un parámetro desde main, como lo haría el editor del plugin.
void setPlain(JucePluginInstance& instance, const char* name, float plain, float maxValue)
{
    for (auto* parameter : instance.juceProcessor().getParameters())
        if (parameter->getName(128) == name)
        {
            parameter->setValueNotifyingHost(plain / maxValue);
            return;
        }
    FAIL("parámetro no encontrado: " << name);
}

/// ch1 estéreo libre: in -> pl1 -> nd1 e in -> nd1 -> pre. La rama seca lleva el retardo que mueve la latencia de pl1.
RackLayout tortureRack()
{
    ChannelStrip ch = linearChannel(1, {1, 2}, {1, 2}, {1});
    ch.nodes = {{ndNode(1), NodeKind::Sum, 0, {}, 2, ChannelId{1}}};
    ch.routing = {{inNode(1), plNode(1), InputPort::Main},
                  {plNode(1), ndNode(1), InputPort::Main},
                  {inNode(1), ndNode(1), InputPort::Main},
                  {ndNode(1), preNode(1), InputPort::Main}};
    return RackLayout{{ch}};
}

/// "Hilo de audio": render() de bloques de 64 muestras a su ritmo real (1,33 ms) hasta `stop`, con la entrada en 0,25
/// y la salida guardada en `out` (si no es nulo, sólo los primeros `out->size()` / 2 bloques).
class AudioThread
{
public:
    AudioThread(AudioGraph& graph, std::vector<float>* out = nullptr) : graph_(graph), out_(out)
    {
        thread_ = std::thread([this] { run(); });
    }

    ~AudioThread()
    {
        stop();
    }

    void stop()
    {
        stop_.store(true, std::memory_order_release);
        if (thread_.joinable())
            thread_.join();
    }

    [[nodiscard]] std::uint64_t blocks() const noexcept
    {
        return blocks_.load(std::memory_order_acquire);
    }

private:
    void run()
    {
        std::vector<float> inL(kBlock, 0.25f);
        std::vector<float> inR(kBlock, 0.25f);
        std::vector<float> outL(kBlock, 0.0f);
        std::vector<float> outR(kBlock, 0.0f);
        const float* ins[2] = {inL.data(), inR.data()};
        float* outs[2] = {outL.data(), outR.data()};
        const auto period = std::chrono::nanoseconds(static_cast<std::int64_t>(1e9 * kBlock / kRate));
        auto next = Clock::now();
        std::size_t written = 0;
        while (!stop_.load(std::memory_order_acquire))
        {
            next += period;
            while (Clock::now() < next)
                std::this_thread::yield();
            std::fill(outL.begin(), outL.end(), 0.0f);
            std::fill(outR.begin(), outR.end(), 0.0f);
            const std::uint64_t index = blocks_.load(std::memory_order_relaxed);
            graph_.render(DeviceBlock{ins, 2, outs, 2, kBlock, index, 0});
            if (out_ != nullptr && written + 2 * kBlock <= out_->size())
            {
                std::copy(outL.begin(), outL.end(), out_->begin() + static_cast<std::ptrdiff_t>(written));
                std::copy(outR.begin(), outR.end(), out_->begin() + static_cast<std::ptrdiff_t>(written + kBlock));
                written += 2 * kBlock;
            }
            blocks_.store(index + 1, std::memory_order_release);
        }
    }

    AudioGraph& graph_;
    std::vector<float>* out_;
    std::atomic<bool> stop_{false};
    std::atomic<std::uint64_t> blocks_{0};
    std::thread thread_;
};

struct SettleRun
{
    std::size_t changes = 0;        ///< cambios de latencia pedidos en la ventana de 5 s
    std::size_t seen = 0;           ///< cambios que main vio al sondear en runMaintenance()
    std::uint64_t spurious = 0;     ///< recompilaciones por latencia durante la oscilación
    std::uint64_t final = 0;        ///< recompilaciones al quedar estable (se espera 1)
    double maxGapMs = 0.0;          ///< mayor intervalo entre dos cambios vistos por main
    std::size_t gapsOverSettle = 0; ///< intervalos >= la espera (los que pueden dar una recompilación espuria)
    int finalLatency = 0;           ///< latencia compilada al final
    std::uint64_t audioBlocks = 0;
};

SettleRun runSettle(audio_detail::ScopedJuceRuntime& runtime, bool fromAudio, int settleMs)
{
    std::unique_ptr<JucePluginInstance> instance = loadTorture(fromAudio ? "latencyFromAudio=true" : "");
    const ProcessSetup setup{kRate, kBlock, 2};
    REQUIRE(instance->prepare(setup));
    JucePluginInstance* plugin = instance.get();
    graph_detail::AudioGraphOptions options;
    options.latencySettleMs = settleMs;
    graph_detail::AudioGraphImpl graph(options);
    REQUIRE(graph.adoptPlugin(PluginId{1}, std::move(instance), setup));
    REQUIRE(graph.commit(describeRack(tortureRack())).ok());
    graph.prepareToRender({kRate, kBlock, 2, 2});

    SettleRun run;
    AudioThread audio(graph);
    // Calentamiento: el plugin de tortura arranca en latencia 0.
    for (int i = 0; i < 10; ++i)
    {
        runtime.runFor(kGraphMaintenanceIntervalMs);
        graph.runMaintenance();
    }
    const std::uint64_t before = graph.latencyRecompiles();
    int lastSeen = plugin->latencySamples();
    Clock::time_point lastChange{};
    bool haveChange = false;
    const auto observe = [&]
    {
        const int now = plugin->latencySamples();
        if (now == lastSeen)
            return;
        const auto at = Clock::now();
        if (haveChange)
        {
            const double gap = std::chrono::duration<double, std::milli>(at - lastChange).count();
            run.maxGapMs = std::max(run.maxGapMs, gap);
            if (gap >= settleMs)
                ++run.gapsOverSettle;
        }
        haveChange = true;
        lastChange = at;
        lastSeen = now;
        ++run.seen;
    };

    // 5 s con un cambio cada 80 ms (256 <-> 128) y mantenimiento cada 20 ms, como en el motor.
    const auto begin = Clock::now();
    auto nextChange = begin;
    while (msSince(begin) < 5000.0)
    {
        if (Clock::now() >= nextChange)
        {
            setPlain(*plugin, "Latency", run.changes++ % 2 == 0 ? 256.0f : 128.0f, kMaxLatency);
            nextChange += std::chrono::milliseconds(80);
        }
        runtime.runFor(kGraphMaintenanceIntervalMs);
        graph.runMaintenance();
        observe();
    }
    run.spurious = graph.latencyRecompiles() - before;
    // Queda estable en el último valor: una recompilación tras la espera.
    const auto settled = Clock::now();
    while (msSince(settled) < 800.0)
    {
        runtime.runFor(kGraphMaintenanceIntervalMs);
        graph.runMaintenance();
        observe();
    }
    run.final = graph.latencyRecompiles() - before - run.spurious;
    const auto report = graph.latencyReport();
    for (const NodeLatency& node : report.nodes)
        if (node.node == plNode(1))
            run.finalLatency = node.outputSamples - node.inputSamples;
    audio.stop();
    run.audioBlocks = audio.blocks();
    graph.releaseRender();
    return run;
}
} // namespace

TEST_CASE("torture graph: NaN output of the real plugin is sanitized and counted", "[graph][torture][sanitize]")
{
    audio_detail::ScopedJuceRuntime runtime;
    std::unique_ptr<JucePluginInstance> instance = loadTorture("output=nan");
    const ProcessSetup setup{kRate, kBlock, 2};
    REQUIRE(instance->prepare(setup));
    std::unique_ptr<AudioGraph> graph = createAudioGraph(); // sólo la API pública
    REQUIRE(graph->adoptPlugin(PluginId{1}, std::move(instance), setup));
    REQUIRE(graph->commit(describeRack({{linearChannel(1, {1, 2}, {1, 2}, {1})}})).ok());
    graph->prepareToRender({kRate, kBlock, 2, 2});

    std::vector<float> out(2 * kBlock * 40, 1.0f);
    {
        AudioThread audio(*graph, &out);
        while (audio.blocks() < 50)
            runtime.runFor(5);
        audio.stop();
        INFO("bloques: " << audio.blocks());
        const RenderDiagnostics diagnostics = graph->renderDiagnostics();
        CHECK(diagnostics.nonFiniteOutputs == audio.blocks()); // un suceso por bloque: output=nan es todo NaN
        REQUIRE(diagnostics.plugins.size() == 1);
        CHECK(diagnostics.plugins[0].plugin == PluginId{1});
        CHECK(diagnostics.plugins[0].blocks == audio.blocks());
    }
    // El plugin entrega NaN (WS-020: el host no lo sanea); el grafo deja silencio finito.
    CHECK(std::all_of(out.begin(), out.end(), [](float s) { return s == 0.0f; }));
    std::vector<MeterReading> readings(graph->meters().meterCount());
    graph->meters().readMeters(readings);
    for (const MeterReading& r : readings)
        CHECK((std::isfinite(r.peak) && std::isfinite(r.rms)));
    graph->releaseRender();
}

TEST_CASE("measure: kLatencySettleMs with the torture plugin changing latency every 80 ms",
          "[.][measure][torture-measure]")
{
    audio_detail::ScopedJuceRuntime runtime;
    std::printf("\n=== WS-011 (c): kLatencySettleMs con el plugin de tortura real (VST3) en AudioGraph ===\n");
    std::printf("Latencia 256 <-> 128 cada 80 ms durante 5 s; render() de 64 muestras a su ritmo real en otro hilo;\n");
    std::printf("main despacha JUCE y llama a runMaintenance() cada %d ms. 'espurias' = recompilaciones por latencia\n",
                kGraphMaintenanceIntervalMs);
    std::printf("durante la oscilación; 'final' = al quedar estable (se espera 1). 'huecos' = intervalos entre dos\n");
    std::printf("cambios vistos por main que llegan a la espera (cada uno puede dar una espuria).\n\n");
    std::printf("%-12s %-6s %-5s %8s %8s %9s %6s %10s %8s %8s\n", "origen", "espera", "ronda", "cambios", "vistos",
                "espurias", "final", "max hueco", "huecos", "bloques");
    for (const bool fromAudio : {true, false})
        for (const int settle : {100, 150})
        {
            std::uint64_t spuriousTotal = 0;
            constexpr int kRounds = 3;
            for (int round = 1; round <= kRounds; ++round)
            {
                const SettleRun run = runSettle(runtime, fromAudio, settle);
                spuriousTotal += run.spurious;
                std::printf("%-12s %-6d %-5d %8zu %8zu %9llu %6llu %8.1f ms %8zu %8llu\n",
                            fromAudio ? "desde audio" : "desde main", settle, round, run.changes, run.seen,
                            static_cast<unsigned long long>(run.spurious), static_cast<unsigned long long>(run.final),
                            run.maxGapMs, run.gapsOverSettle, static_cast<unsigned long long>(run.audioBlocks));
                // Si una espuria ya compiló el último valor, no hace falta la final.
                const int lastRequested = (run.changes - 1) % 2 == 0 ? 256 : 128;
                CHECK(run.final <= 1);
                CHECK(run.spurious + run.final >= 1);
                CHECK(run.finalLatency == lastRequested);
            }
            std::printf("%-12s %-6d total: %llu espurias en %d s = %.2f por segundo\n",
                        fromAudio ? "desde audio" : "desde main", settle,
                        static_cast<unsigned long long>(spuriousTotal), 5 * kRounds,
                        static_cast<double>(spuriousTotal) / (5.0 * kRounds));
        }
}
#endif
