// WS-011 (c): T32 formal (medida del escenario 64x8+8 del anexo F con el render completo) y microbenchmark de los
// envíos con retardo del perfil peor, que decide la optimización (ADR-0006 anexo F, "optimizaciones permitidas"). Tests
// ocultos ([.][measure]): no corren en ctest; se lanzan a mano en Release para el informe de WS-011 (c).

#include "GraphHost.h"
#include "graph/DelayLine.h"
#include "graph/GraphCompiler.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#if defined(_M_X64) || defined(__SSE2__)
#include <xmmintrin.h>
#define WS_MEASURE_PREFETCH 1
#else
#define WS_MEASURE_PREFETCH 0
#endif

using namespace backlinedsp;
using namespace backlinedsp::test;

namespace
{
using Clock = std::chrono::steady_clock;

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

constexpr int kN = 64;
constexpr int kLanes = 2;

/// Anillo de tamaño exacto (sin potencia de dos) o de potencia de dos, con la misma interfaz que DelayLine::process y
/// un prefetch de las ventanas del bloque siguiente.
class ExactRing
{
public:
    ExactRing(int lanes, int capacity)
        : lanes_(lanes), capacity_(capacity), data_(static_cast<std::size_t>(lanes * capacity), 0.0f)
    {
    }

    /// Pide a la caché las ventanas de escritura y de lectura de la próxima llamada a process().
    void prefetch(int n, int delay) const noexcept
    {
#if WS_MEASURE_PREFETCH
        const auto cap = static_cast<std::uint32_t>(capacity_);
        const std::uint32_t readStart = (pos_ + cap * 2 - static_cast<std::uint32_t>(delay)) % cap;
        for (int lane = 0; lane < lanes_; ++lane)
        {
            const char* ring = reinterpret_cast<const char*>(data_.data() + static_cast<std::size_t>(lane) * cap);
            for (int offset = 0; offset < n * 4; offset += 64)
            {
                _mm_prefetch(ring + pos_ * 4 + static_cast<std::uint32_t>(offset), _MM_HINT_T0);
                _mm_prefetch(ring + readStart * 4 + static_cast<std::uint32_t>(offset), _MM_HINT_T0);
            }
        }
#else
        (void)n;
        (void)delay;
#endif
    }

    void process(const float* const* src, float* const* dst, int n, int delay) noexcept
    {
        const auto cap = static_cast<std::uint32_t>(capacity_);
        const std::uint32_t start = pos_;
        const std::uint32_t first = std::min<std::uint32_t>(static_cast<std::uint32_t>(n), cap - start);
        for (int lane = 0; lane < lanes_; ++lane)
        {
            float* ring = data_.data() + static_cast<std::size_t>(lane) * cap;
            std::copy_n(src[lane], first, ring + start);
            std::copy_n(src[lane] + first, static_cast<std::uint32_t>(n) - first, ring);
        }
        pos_ = (pos_ + static_cast<std::uint32_t>(n)) % cap;
        const std::uint32_t readStart = (pos_ + cap * 2 - static_cast<std::uint32_t>(n + delay)) % cap;
        const std::uint32_t readFirst = std::min<std::uint32_t>(static_cast<std::uint32_t>(n), cap - readStart);
        for (int lane = 0; lane < lanes_; ++lane)
        {
            const float* ring = data_.data() + static_cast<std::size_t>(lane) * cap;
            std::copy_n(ring + readStart, readFirst, dst[lane]);
            std::copy_n(ring, static_cast<std::uint32_t>(n) - readFirst, dst[lane] + readFirst);
        }
    }

private:
    int lanes_;
    int capacity_;
    std::uint32_t pos_ = 0;
    std::vector<float> data_;
};

struct Lanes
{
    explicit Lanes(int n = kN) : storage(static_cast<std::size_t>(kLanes * n), 0.0f)
    {
        for (int lane = 0; lane < kLanes; ++lane)
            ptr[lane] = storage.data() + static_cast<std::size_t>(lane * n);
    }
    std::vector<float> storage;
    float* ptr[kLanes] = {};
};

void copyLanes(const Lanes& from, Lanes& to) noexcept
{
    std::copy(from.storage.begin(), from.storage.end(), to.storage.begin());
}

void addLanes(const Lanes& from, Lanes& to, float gain) noexcept
{
    for (std::size_t i = 0; i < to.storage.size(); ++i)
        to.storage[i] += gain * from.storage[i];
}

/// Envíos de `channels` canales a 8 buses con retardo `delay` (anexo F: el perfil peor tiene 63 canales con el retardo
/// de ch1, 1074 + su cadena). Cada variante procesa un bloque de esas entregas.
struct SendBench
{
    int channels;
    int delay;
};

class SendVariant
{
public:
    explicit SendVariant(const SendBench& bench) : bench_(bench), buses_(8)
    {
        for (std::size_t i = 0; i < trim_.storage.size(); ++i)
            trim_.storage[i] = 0.01f * static_cast<float>(i % 17);
    }
    virtual ~SendVariant() = default;

    /// Un bloque; devuelve su duración en ms.
    double block()
    {
        for (Lanes& bus : buses_)
            std::fill(bus.storage.begin(), bus.storage.end(), 0.0f);
        const auto start = Clock::now();
        run();
        return msOf(Clock::now() - start);
    }

protected:
    virtual void run() noexcept = 0;

    SendBench bench_;
    Lanes trim_;
    Lanes send_;
    Lanes scratch_;
    std::vector<Lanes> buses_;
};

/// Una línea por envío, como en (b): trim -> Send (copia) -> línea -> bus (suma). `exact`: anillo de tamaño exacto;
/// `prefetch`: potencia de dos con prefetch de las ventanas de la línea dos envíos antes.
class PerEdgeVariant final : public SendVariant
{
public:
    PerEdgeVariant(const SendBench& bench, bool exact, bool prefetch, bool real)
        : SendVariant(bench), prefetch_(prefetch), real_(real)
    {
        const int pow2 = static_cast<int>(graph_detail::nextPowerOfTwo(static_cast<std::uint32_t>(bench.delay + kN)));
        for (int s = 0; s < bench.channels * 8; ++s)
        {
            if (real)
                lines_.push_back(std::make_unique<graph_detail::DelayLine>(kLanes, pow2));
            else
                rings_.push_back(std::make_unique<ExactRing>(kLanes, exact ? bench.delay + kN : pow2));
        }
    }

private:
    void run() noexcept override
    {
        for (int c = 0; c < bench_.channels; ++c)
            for (int k = 0; k < 8; ++k)
            {
                const auto s = static_cast<std::size_t>(c * 8 + k);
                if (prefetch_ && s + 2 < rings_.size())
                    rings_[s + 2]->prefetch(kN, bench_.delay);
                copyLanes(trim_, send_);
                if (real_)
                    lines_[s]->process(send_.ptr, scratch_.ptr, kN, bench_.delay);
                else
                    rings_[s]->process(send_.ptr, scratch_.ptr, kN, bench_.delay);
                addLanes(scratch_, buses_[static_cast<std::size_t>(k)], 1.0f);
            }
    }

    bool prefetch_;
    bool real_;
    std::vector<std::unique_ptr<graph_detail::DelayLine>> lines_;
    std::vector<std::unique_ptr<ExactRing>> rings_;
};

/// Retardo subido al Send: una línea por trim, escrita y leída una vez, y 8 entregas desde la lectura. `fused`: el Send
/// multiplica y suma directamente en el bus (sin su copia).
class SharedVariant final : public SendVariant
{
public:
    SharedVariant(const SendBench& bench, bool fused) : SendVariant(bench), fused_(fused)
    {
        const int pow2 = static_cast<int>(graph_detail::nextPowerOfTwo(static_cast<std::uint32_t>(bench.delay + kN)));
        for (int c = 0; c < bench.channels; ++c)
            taps_.push_back(std::make_unique<graph_detail::DelayLine>(kLanes, pow2));
    }

private:
    void run() noexcept override
    {
        for (int c = 0; c < bench_.channels; ++c)
        {
            taps_[static_cast<std::size_t>(c)]->process(trim_.ptr, scratch_.ptr, kN, bench_.delay);
            for (int k = 0; k < 8; ++k)
            {
                if (fused_)
                    addLanes(scratch_, buses_[static_cast<std::size_t>(k)], 0.7f);
                else
                {
                    copyLanes(scratch_, send_);
                    addLanes(send_, buses_[static_cast<std::size_t>(k)], 1.0f);
                }
            }
        }
    }

    bool fused_;
    std::vector<std::unique_ptr<graph_detail::DelayLine>> taps_;
};
} // namespace

TEST_CASE("measure: delayed sends of the worst profile, per edge versus shared lines", "[.][measure]")
{
    std::printf("\n=== WS-011 (c): envíos con retardo del anexo F (8 buses por canal, N = 64, estéreo) ===\n");
    std::printf(
        "Sólo las entregas trim -> Send -> bus con su línea de PDC. Las variantes se intercalan bloque a bloque\n");
    std::printf("(la carga de la máquina afecta igual a todas); mediana de 4000 bloques. Periodo de 64 muestras a\n");
    std::printf("48 kHz: 1,333 ms. Peor: 63 canales con retardo 1138 (líneas de 2048). Típico: 42 con 250 (512).\n\n");
    const char* names[] = {"por conexión, potencia de 2 (DelayLine, (b))", "por conexión, tamaño exacto",
                           "por conexión, potencia de 2 + prefetch", "una línea por trim (retardo sobre el Send)",
                           "una línea por trim + Send fusionado"};
    for (const auto& [label, bench] : {std::pair{"peor", SendBench{63, 1138}}, std::pair{"típico", SendBench{42, 250}}})
    {
        std::vector<std::unique_ptr<SendVariant>> variants;
        variants.push_back(std::make_unique<PerEdgeVariant>(bench, false, false, true));
        variants.push_back(std::make_unique<PerEdgeVariant>(bench, true, false, false));
        variants.push_back(std::make_unique<PerEdgeVariant>(bench, false, true, false));
        variants.push_back(std::make_unique<SharedVariant>(bench, false));
        variants.push_back(std::make_unique<SharedVariant>(bench, true));
        std::vector<std::vector<double>> times(variants.size());
        for (int block = 0; block < 4200; ++block)
            for (std::size_t v = 0; v < variants.size(); ++v)
            {
                const double t = variants[v]->block();
                if (block >= 200)
                    times[v].push_back(t);
            }
        std::printf("-- %s --\n", label);
        for (std::size_t v = 0; v < variants.size(); ++v)
            std::printf("  %-48s mediana %.3f ms (%.1f %% del periodo), p90 %.3f ms\n", names[v],
                        percentile(times[v], 0.5), 75.0 * percentile(times[v], 0.5), percentile(times[v], 0.9));
    }
}

namespace
{
/// Bloques de render directos sobre el grafo de un GraphHost (sin su historial), con buffers preparados una vez.
class DirectRender
{
public:
    explicit DirectRender(GraphHost& host) : host_(host)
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

    [[nodiscard]] const std::vector<std::vector<float>>& outputs() const noexcept
    {
        return outs_;
    }

private:
    GraphHost& host_;
    std::vector<std::vector<float>> ins_;
    std::vector<std::vector<float>> outs_;
    std::vector<const float*> inPtrs_;
    std::vector<float*> outPtrs_;
    std::uint64_t count_ = 0;
};

double kib(std::size_t bytes)
{
    return static_cast<double>(bytes) / 1024.0;
}

/// Memoria del plan sin el pool de buffers ni los scratch (anexo F: "pasos, conexiones, identidades y punteros").
std::size_t planStructureBytes(const CompiledGraph& g)
{
    return sizeof(CompiledGraph) + g.steps.capacity() * sizeof(graph_detail::PlanStep) +
           g.edges.capacity() * sizeof(graph_detail::PlanEdge) + g.physical.capacity() * sizeof(int) +
           g.bufferLanes.capacity() * sizeof(float*) + g.blockChannels.capacity() * sizeof(float*) +
           g.identities.capacity() * sizeof(graph_detail::EdgeIdentity) +
           g.nodeIdentities.capacity() * sizeof(graph_detail::NodeIdentity) + g.edgeFade.capacity() +
           g.stepKept.capacity() + g.stepFade.capacity() + g.stepPeer.capacity() * sizeof(std::uint32_t) +
           g.tapCopyFrom.capacity() * sizeof(void*) +
           g.channelControls.capacity() * sizeof(graph_detail::ChannelBinding) +
           g.pluginControls.capacity() * sizeof(graph_detail::PluginBinding);
}

constexpr std::uint32_t kSpare = 1001;

struct Profile
{
    const char* name;
    int block;
    bool worst;
    OutputAlignment alignment;
};

/// Una ronda del escenario 64x8+8 con un modo de líneas: AudioGraphImpl completo (fundidos, controles, bypass,
/// medidores), fakes de coste nulo.
struct Scenario
{
    Scenario(const Profile& profile, bool shareSendLines)
        : host(profile.block, 128, 144, 48000.0, kGraphRetireQueueCapacity, shareSendLines)
    {
        rack = buildScenario([this](std::uint32_t id, const FakePlugin::Config& config)
                             { host.addPlugin(id, 2, config); }, profile.worst, true);
        FakePlugin::Config spare = lat(32);
        spare.zeroCost = true;
        host.addPlugin(kSpare, 2, spare);
        withSpare = rack;
        withSpare.channels[1].chain.insert(withSpare.channels[1].chain.begin() + 3, PluginId{kSpare});
        if (profile.alignment == OutputAlignment::Global)
            REQUIRE(host.graph.setCompileOptions({OutputAlignment::Global, 0}).ok());
        const auto start = Clock::now();
        REQUIRE(host.commitRack(rack).ok());
        firstCommitMs = msOf(Clock::now() - start);
        host.start();
        render = std::make_unique<DirectRender>(host);
        for (int i = 0; i < 50; ++i)
            render->block();
        host.graph.runMaintenance();
    }

    GraphHost host;
    RackLayout rack;
    RackLayout withSpare;
    double firstCommitMs = 0.0;
    std::unique_ptr<DirectRender> render;
};
} // namespace

TEST_CASE("T32 measure: compile and block time of the 64x8+8 scenario", "[.][measure][T32]")
{
    std::printf(
        "\n=== WS-011 (c) T32: escenario 64x8+8 del anexo F con AudioGraph completo (fakes de coste nulo) ===\n");
    std::printf(
        "Render completo: fundidos, controles con rampa, bypass, medidores y saneado de NaN/Inf. 'tomas' = el\n");
    std::printf(
        "retardo de cada envío sube al Send y comparte una línea por trim (anexo F, WS-011 c); 'por conexión' =\n");
    std::printf("una línea por envío, como en (b). Las dos se miden intercaladas, bloque a bloque.\n");
    const std::vector<Profile> profiles{{"típico, Free", 64, false, OutputAlignment::PerGroup},
                                        {"peor, Free", 64, true, OutputAlignment::PerGroup},
                                        {"peor, Pro Global", 64, true, OutputAlignment::Global},
                                        {"típico, Free", 512, false, OutputAlignment::PerGroup},
                                        {"peor, Free", 512, true, OutputAlignment::PerGroup},
                                        {"típico, Free", 32, false, OutputAlignment::PerGroup}};
    for (const Profile& profile : profiles)
    {
        Scenario taps(profile, true);
        Scenario perEdge(profile, false);
        const double period = 1000.0 * profile.block / 48000.0;
        const auto pct = [period](double v) { return 100.0 * v / period; };

        // Bloque estable, intercalado.
        std::vector<double> steadyTaps;
        std::vector<double> steadyEdges;
        const int blocks = profile.block >= 512 ? 1500 : 4000;
        for (int i = 0; i < blocks; ++i)
        {
            steadyTaps.push_back(taps.render->block());
            steadyEdges.push_back(perEdge.render->block());
        }
        // Mismas salidas con los dos modos (la alineación no cambia).
        float maxDiff = 0.0f;
        for (std::size_t c = 0; c < taps.render->outputs().size(); ++c)
            for (std::size_t i = 0; i < taps.render->outputs()[c].size(); ++i)
                maxDiff = std::max(maxDiff, std::fabs(taps.render->outputs()[c][i] - perEdge.render->outputs()[c][i]));
        // Las tomas solas: sin el grafo por conexión al lado, que con sus líneas (8 MiB en el perfil peor) vacía la
        // caché entre un bloque y otro. Es la cifra que se compara con el anexo F; la intercalada sirve para la A/B.
        std::vector<double> aloneTaps;
        for (int i = 0; i < blocks; ++i)
            aloneTaps.push_back(taps.render->block());

        // commit() en marcha y bloques de transición (main en el mismo hilo: cota superior).
        std::vector<double> commitMs;
        std::vector<double> stagingMs;
        std::vector<double> adoptMs;
        const auto k = static_cast<int>(graph_detail::transitionFadeBlocks(profile.block));
        for (int i = 0; i < 20; ++i)
        {
            const auto start = Clock::now();
            REQUIRE(taps.host.commitRack(i % 2 == 0 ? taps.withSpare : taps.rack).ok());
            commitMs.push_back(msOf(Clock::now() - start));
            stagingMs.push_back(taps.render->block()); // bloque k: markTransition + fundido de salida
            for (int j = 1; j < k; ++j)
                taps.render->block();
            adoptMs.push_back(taps.render->block()); // adopción + fundido de entrada
            for (int j = 0; j < 8; ++j)
                taps.render->block();
            taps.host.graph.runMaintenance();
        }
        // Latencia en caliente de pl2 (0 <-> 600): mueve los retardos de ch1 y, en el típico, los de los envíos.
        std::vector<double> hotStaging;
        std::vector<double> hotLast;
        std::vector<double> hotAdopt;
        for (int i = 0; i < 20; ++i)
        {
            taps.host.plugin(2).setLatency(i % 2 == 0 ? 600 : 0);
            REQUIRE(taps.host.commitRack(taps.rack).ok());
            hotStaging.push_back(taps.render->block());
            for (int j = 1; j < k - 1; ++j)
                taps.render->block();
            if (k > 1)
                hotLast.push_back(taps.render->block()); // último del fundido de salida: copia del historial
            hotAdopt.push_back(taps.render->block());
            for (int j = 0; j < 8; ++j)
                taps.render->block();
            taps.host.graph.runMaintenance();
        }
        taps.host.plugin(2).setLatency(0);
        REQUIRE(taps.host.commitRack(taps.rack).ok());
        for (int j = 0; j < 10; ++j)
            taps.render->block();
        taps.host.graph.runMaintenance();

        // Rampas de los 72 trims y los 512 envíos, y de bypass en 174 plugins.
        std::vector<double> ramping;
        for (int round = 0; round < 20; ++round)
        {
            for (std::uint32_t c = 1; c <= 72; ++c)
                taps.host.graph.setChannelControl({ChannelId{c}, round % 2 == 0 ? -6.0f : 0.0f, false});
            for (std::uint32_t s = 1; s <= 512; ++s)
                taps.host.graph.setSendControl({ndNode(s), round % 2 == 0 ? -3.0f : 0.0f, false});
            for (int i = 0; i < 3; ++i)
                ramping.push_back(taps.render->block());
            for (int i = 0; i < 10; ++i)
                taps.render->block();
        }
        std::vector<double> bypassing;
        for (int round = 0; round < 20; ++round)
        {
            for (std::uint32_t p = 1; p <= 520; p += 3)
                taps.host.graph.setPluginControl({PluginId{p}, round % 2 == 0});
            for (int i = 0; i < 3; ++i)
                bypassing.push_back(taps.render->block());
            for (int i = 0; i < 10; ++i)
                taps.render->block();
        }
        for (std::uint32_t p = 1; p <= 520; p += 3)
            taps.host.graph.setPluginControl({PluginId{p}, false});

        // Memoria tras prepareToRender (comparable con el anexo F).
        Scenario fresh(profile, true);
        const auto& pdc = fresh.host.graph.committer().delayLines();
        const GraphDescription desc = describeRack(fresh.rack);
        std::vector<graph_detail::PluginSlot> slots;
        for (std::uint32_t id = 1; id <= 520; ++id)
            slots.push_back({PluginId{id}, fresh.host.graph.findPlugin(PluginId{id}), 2, 0, 0});
        graph_detail::DelayLinePool pool;
        graph_detail::CompileRequest request;
        request.description = &desc;
        request.plugins = slots;
        request.maxBlockSize = profile.block;
        request.options = {profile.alignment, 0};
        const auto compiled = graph_detail::compileGraph(request, pool);
        REQUIRE(compiled.graph != nullptr);
        std::size_t tapLines = 0;
        std::size_t tapEdges = 0;
        for (const auto& step : compiled.graph->steps)
            tapLines += step.tapLine != nullptr ? 1 : 0;
        for (const auto& edge : compiled.graph->edges)
            tapEdges += edge.tap ? 1 : 0;

        std::printf("\n-- %s, N = %d (periodo %.2f ms, K = %d) --\n", profile.name, profile.block, period, k);
        std::printf("commit(): primero %.2f ms (callback parado, reserva las líneas); en marcha mediana %.2f ms, máx "
                    "%.2f ms\n",
                    taps.firstCommitMs, percentile(commitMs, 0.5), percentile(commitMs, 1.0));
        std::printf("bloque estable, tomas solas:  mediana %.3f ms (%.1f %%), p99 %.3f ms\n",
                    percentile(aloneTaps, 0.5), pct(percentile(aloneTaps, 0.5)), percentile(aloneTaps, 0.99));
        std::printf("bloque estable intercalado, tomas: mediana %.3f ms (%.1f %%), p99 %.3f ms\n",
                    percentile(steadyTaps, 0.5), pct(percentile(steadyTaps, 0.5)), percentile(steadyTaps, 0.99));
        std::printf(
            "bloque estable intercalado, por conexión: mediana %.3f ms (%.1f %%), p99 %.3f ms; dif. máx. de salida "
            "%.1e\n",
            percentile(steadyEdges, 0.5), pct(percentile(steadyEdges, 0.5)), percentile(steadyEdges, 0.99),
            static_cast<double>(maxDiff));
        std::printf("insertar un plugin en ch2: bloque k mediana %.3f ms (%.1f %%), máx %.3f; adopción mediana %.3f ms "
                    "(%.1f %%), máx %.3f\n",
                    percentile(stagingMs, 0.5), pct(percentile(stagingMs, 0.5)), percentile(stagingMs, 1.0),
                    percentile(adoptMs, 0.5), pct(percentile(adoptMs, 0.5)), percentile(adoptMs, 1.0));
        std::printf("latencia en caliente de pl2 (0 <-> 600): bloque k mediana %.3f ms (%.1f %%), máx %.3f; adopción "
                    "mediana %.3f ms (%.1f %%), máx %.3f\n",
                    percentile(hotStaging, 0.5), pct(percentile(hotStaging, 0.5)), percentile(hotStaging, 1.0),
                    percentile(hotAdopt, 0.5), pct(percentile(hotAdopt, 0.5)), percentile(hotAdopt, 1.0));
        if (!hotLast.empty())
            std::printf("  último bloque del fundido de salida (copia del historial de las tomas que crecen): mediana "
                        "%.3f ms, máx %.3f\n",
                        percentile(hotLast, 0.5), percentile(hotLast, 1.0));
        std::printf("rampas en 72 trims y 512 envíos: mediana %.3f ms (%.1f %%), máx %.3f; rampas de bypass en 174 "
                    "plugins: mediana %.3f ms (%.1f %%), máx %.3f\n",
                    percentile(ramping, 0.5), pct(percentile(ramping, 0.5)), percentile(ramping, 1.0),
                    percentile(bypassing, 0.5), pct(percentile(bypassing, 0.5)), percentile(bypassing, 1.0));
        std::printf("plan: %zu pasos, %zu conexiones (%zu tomas), %u buffers; pool de buffers %.0f KiB, estructuras "
                    "%.0f KiB\n",
                    compiled.graph->steps.size(), compiled.graph->edges.size(), tapEdges, compiled.graph->numBuffers,
                    kib(compiled.graph->bufferPool.capacity() * sizeof(float)),
                    kib(planStructureBytes(*compiled.graph)));
        std::printf("líneas del PDC tras prepareToRender: %zu (%zu de toma), %.0f KiB; por conexión serían %.0f KiB; "
                    "bypass %zu, %.0f KiB\n",
                    pdc.lineCount(), tapLines, kib(pdc.memoryBytes()),
                    kib(perEdge.host.graph.committer().delayLines().memoryBytes()),
                    fresh.host.graph.bypassLines().lineCount(), kib(fresh.host.graph.bypassLines().memoryBytes()));
        std::printf("bloques de control %zu; medidores %zu puntos-lane; informe: %zu retardos, latencia máx. de salida "
                    "%d\n",
                    fresh.host.graph.controlBlockCount(), fresh.host.graph.meters().meterCount(),
                    fresh.host.graph.latencyReport().delays.size(), fresh.host.graph.latencyReport().maxOutputSamples);
    }
}
