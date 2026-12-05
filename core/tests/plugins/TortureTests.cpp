// WS-020: tests del host contra el plugin VST3 de tortura (tools/torture-plugin). El plugin se carga por la ruta del
// arbol de build (WS_TORTURE_VST3), nunca desde carpetas del sistema. No abren dispositivo de audio ni ventanas.
// Los cuelgues (hangMs) no se ejercen aqui. El crash corre en un proceso hijo (este mismo ejecutable) y el padre
// sobrevive. Las lineas "[06]" se copian a las medidas de WS-020.
//
// Configuracion del plugin: variable de entorno WS_TORTURE="clave=valor,..." (ver tools/torture-plugin/README.md).

#include "../support/ChildExitStatus.h"
#include "AllocationCounter.h"

#include "audio/JuceRuntime.h"
#include "plugins/JucePluginFormats.h"
#include "plugins/JucePluginInstance.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using backlinedsp::audio_detail::ScopedJuceRuntime;
using backlinedsp::test::allocateProbe;
using backlinedsp::test::ScopedAllocationCounter;

#ifndef WS_TORTURE_VST3
TEST_CASE("torture: plugin target not built", "[torture]")
{
    SKIP("BACKLINEDSP_BUILD_TORTURE=OFF: el plugin de tortura no se construyo");
}
#else

namespace
{
constexpr const char* kChildTestName = "torture child: load and run the plugin from WS_TORTURE_CHILD";
constexpr ProcessSetup kStereo512{48000.0, 512, 2};
constexpr float kMaxLatency = 16384.0f;

void setEnv(const char* name, const std::string& value)
{
#if JUCE_WINDOWS
    _putenv_s(name, value.c_str()); // cadena vacia = borrar
#else
    if (value.empty())
        unsetenv(name);
    else
        setenv(name, value.c_str(), 1);
#endif
}

std::string getEnv(const char* name)
{
    return juce::SystemStats::getEnvironmentVariable(name, {}).toStdString();
}

double msSince(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

std::string fixed(double value, int decimals = 1)
{
    std::ostringstream text;
    text << std::fixed << std::setprecision(decimals) << value;
    return text.str();
}

void report(const std::string& line)
{
    std::cout << "[06] " << line << std::endl;
}

struct Torture
{
    std::unique_ptr<JucePluginInstance> instance;
    PluginDescription description;
};

PluginDescription describeTorture()
{
    auto format = createJuceVst3Format();
    REQUIRE(format != nullptr);
    auto path = std::filesystem::path(WS_TORTURE_VST3).lexically_normal();
    if (!path.has_filename())
        path = path.parent_path(); // sin separador final
    INFO("plugin: " << path.string() << " existe=" << std::filesystem::exists(path));
    const auto descriptions = format->describeFile(path);
    REQUIRE(!descriptions.empty());
    return descriptions.front();
}

/// Carga el plugin con `config` (formato de WS_TORTURE) sin preparar. Falla el test si no carga.
Torture loadTorture(const std::string& config, const ProcessSetup& setup = kStereo512)
{
    Torture torture;
    torture.description = describeTorture();
    auto format = createJuceVst3Format();
    setEnv("WS_TORTURE", config);
    std::unique_ptr<PluginInstance> created;
    std::string error;
    format->instantiate(torture.description, setup,
                        [&](std::unique_ptr<PluginInstance> instance, std::string message)
                        {
                            created = std::move(instance);
                            error = std::move(message);
                        });
    setEnv("WS_TORTURE", "");
    INFO(error);
    REQUIRE(created != nullptr);
    auto* juceInstance = asJucePluginInstance(created.get());
    REQUIRE(juceInstance != nullptr);
    created.release();
    torture.instance.reset(juceInstance);
    return torture;
}

/// Parametro del procesador JUCE por su nombre visible.
juce::AudioProcessorParameter* juceParam(JucePluginInstance& instance, const char* name)
{
    for (auto* parameter : instance.juceProcessor().getParameters())
        if (parameter->getName(128) == name)
            return parameter;
    return nullptr;
}

/// Pone un valor "real" (rango 0..maxValue) desde main, como lo haria el editor del plugin.
void setPlain(JucePluginInstance& instance, const char* name, float plain, float maxValue)
{
    auto* parameter = juceParam(instance, name);
    REQUIRE(parameter != nullptr);
    parameter->setValueNotifyingHost(plain / maxValue);
}

float plainOf(JucePluginInstance& instance, const char* name, float maxValue)
{
    auto* parameter = juceParam(instance, name);
    REQUIRE(parameter != nullptr);
    return parameter->getValue() * maxValue;
}

struct StereoBlock
{
    explicit StereoBlock(int samples)
        : left(static_cast<std::size_t>(samples), 0.0f), right(static_cast<std::size_t>(samples), 0.0f)
    {
        pointers = {left.data(), right.data()};
        block = AudioBlock{pointers.data(), 2, samples};
    }

    void fill(float value)
    {
        std::fill(left.begin(), left.end(), value);
        std::fill(right.begin(), right.end(), value);
    }

    std::vector<float> left;
    std::vector<float> right;
    std::array<float*, 2> pointers{};
    AudioBlock block{};
};

bool allFinite(const std::vector<float>& samples)
{
    return std::all_of(samples.begin(), samples.end(), [](float s) { return std::isfinite(s); });
}

/// Eventos de latencia que llegan a main, con su instante.
struct LatencyEvents final : PluginEventListener
{
    void onPluginLatencyChanged(PluginInstance&, int latencySamples) override
    {
        values.push_back(latencySamples);
        times.push_back(std::chrono::steady_clock::now());
    }

    void onPluginParameterLayoutChanged(PluginInstance&, std::uint32_t) override
    {
    }

    std::vector<int> values;
    std::vector<std::chrono::steady_clock::time_point> times;
};

/// Procesa `blocks` bloques en un hilo aparte (hace de hilo de audio) y devuelve el tiempo medio por bloque en ms.
double processBlocksOnAudioThread(JucePluginInstance& instance, StereoBlock& block, int blocks, float input = 0.25f)
{
    double averageMs = 0.0;
    std::thread audio(
        [&]
        {
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < blocks; ++i)
            {
                block.fill(input);
                instance.process(block.block, {});
            }
            averageMs = msSince(start) / blocks;
        });
    audio.join();
    return averageMs;
}

#if JUCE_WINDOWS
constexpr int kWindowsAccessViolation = static_cast<int>(0xC0000005u);
#endif
} // namespace

TEST_CASE("torture: loads by path with a stable uid and a transparent description", "[torture]")
{
    ScopedJuceRuntime runtime;
    const auto first = describeTorture();
    const auto second = describeTorture();
    CHECK(first.ref.format == PluginFormatId::Vst3);
    CHECK(!first.ref.uid.empty());
    CHECK(first.ref.uid == second.ref.uid);
    CHECK(first.ref.name == "BacklineDSP Torture");
    // Hallazgo (WS-013): con moduleinfo.json (JUCE 8) describeFile no conoce los canales del bus: numInputs/numOutputs
    // salen 0 hasta instanciar. Se anota, no se exige.
    report("describeFile: numInputs=" + std::to_string(first.numInputs) + " numOutputs=" +
           std::to_string(first.numOutputs) + " sidechainChannels=" + std::to_string(first.sidechainChannels));
    CHECK(first.sidechainChannels == 0);
    CHECK(first.hasEditor);
    CHECK_FALSE(first.isInstrument);
    CHECK_FALSE(first.acceptsMidi);

    auto torture = loadTorture("");
    REQUIRE(torture.instance->prepare(kStereo512));
    CHECK(torture.instance->latencySamples() == 0);
    CHECK(torture.instance->tailSeconds() == 0.0);
    CHECK(torture.instance->hasEditor());
    CHECK(torture.instance->parameters().size() >= 10);
}

TEST_CASE("torture: default mode is transparent and does not allocate or block", "[torture][rt]")
{
    ScopedJuceRuntime runtime;
    auto torture = loadTorture("");
    REQUIRE(torture.instance->prepare(kStereo512));

    StereoBlock block(512);
    std::uint64_t hostAllocations = 99;
    double averageMs = 0.0;
    std::thread audio(
        [&]
        {
            ScopedAllocationCounter counter;
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < 500; ++i)
            {
                block.fill(0.25f);
                torture.instance->process(block.block, {});
            }
            averageMs = msSince(start) / 500.0;
            hostAllocations = counter.allocations() + counter.deallocations();
        });
    audio.join();

    CHECK(hostAllocations == 0);
    CHECK(block.left[17] == 0.25f);
    CHECK(block.right[511] == 0.25f);
    CHECK(averageMs < 2.0); // sin bloqueo ni consumo: un bloque de 10,7 ms tarda una fraccion
    // Contador propio del plugin (su heap no lo ve el contador del host): ninguna asignacion dentro de process.
    CHECK(plainOf(*torture.instance, "Process allocs", 1'000'000.0f) == 0.0f);
    report("default: tiempo medio por bloque de 512 = " + fixed(averageMs, 4) +
           " ms, asignaciones del host = " + std::to_string(hostAllocations));
}

TEST_CASE("torture: allocInProcess allocates inside process and the plugin counter sees it", "[torture][rt]")
{
    ScopedJuceRuntime runtime;
    auto torture = loadTorture("allocInProcess=true");
    REQUIRE(torture.instance->prepare(kStereo512));

    StereoBlock block(512);
    processBlocksOnAudioThread(*torture.instance, block, 10);
    // Dos operaciones por bloque como minimo (new + delete) en el heap del plugin.
    const float allocs = plainOf(*torture.instance, "Process allocs", 1'000'000.0f);
    CHECK(allocs >= 10.0f);
    report("allocInProcess=true: asignaciones contadas por el plugin tras 10 bloques = " + fixed(allocs, 0));

    // Y el contador del host (otro heap) valida su limite: una asignacion propia si se cuenta.
    ScopedAllocationCounter sanity;
    allocateProbe(); // WS-240: una asignación que clang no puede eliminar (un make_unique sin usar, sí)
    CHECK(sanity.allocations() == 1);
}

TEST_CASE("torture: initial latency tail and configuration reach the host", "[torture][latency]")
{
    ScopedJuceRuntime runtime;
    auto torture = loadTorture("latency=512,tail=2.5");
    REQUIRE(torture.instance->prepare(kStereo512));
    CHECK(torture.instance->latencySamples() == 512);
    CHECK(torture.instance->tailSeconds() == 2.5);
}

TEST_CASE("torture: hot latency change from main reaches the host once", "[torture][latency]")
{
    ScopedJuceRuntime runtime;
    auto torture = loadTorture("");
    LatencyEvents events;
    torture.instance->setEventListener(&events);
    REQUIRE(torture.instance->prepare(kStereo512));
    CHECK(torture.instance->latencySamples() == 0);

    setPlain(*torture.instance, "Latency", 300.0f, kMaxLatency);
    runtime.runFor(200); // el plugin aplica la latencia en su temporizador de main y el host la entrega en el suyo
    torture.instance->dispatchPendingEvents();
    REQUIRE(events.values.size() == 1);
    CHECK(events.values.front() == 300);
    CHECK(torture.instance->latencySamples() == 300);
    torture.instance->setEventListener(nullptr);
}

TEST_CASE("torture: latency change from the audio thread is delivered on main", "[torture][latency][rt]")
{
    ScopedJuceRuntime runtime;
    auto torture = loadTorture("latencyFromAudio=true");
    LatencyEvents events;
    torture.instance->setEventListener(&events);
    REQUIRE(torture.instance->prepare(kStereo512));

    setPlain(*torture.instance, "Latency", 700.0f, kMaxLatency);
    runtime.runFor(100);
    CHECK(events.values.empty()); // con latencyFromAudio el plugin no la aplica desde main

    StereoBlock block(512);
    processBlocksOnAudioThread(*torture.instance, block, 3);
    runtime.runFor(150); // el envoltorio VST3 avisa a main con restartComponent; el host relee la latencia ahi
    CHECK(torture.instance->latencySamples() == 700);
    torture.instance->dispatchPendingEvents();
    REQUIRE(events.values.size() == 1);
    CHECK(events.values.front() == 700);
    torture.instance->setEventListener(nullptr);
}

TEST_CASE("torture: state round trip restores every parameter", "[torture][state]")
{
    ScopedJuceRuntime runtime;
    auto torture = loadTorture("");
    auto& instance = *torture.instance;
    setPlain(instance, "Latency", 1234.0f, kMaxLatency);
    setPlain(instance, "Gain", 0.5f, 2.0f);
    setPlain(instance, "Tail", 3.0f, 30.0f);

    const auto saved = instance.getState();
    REQUIRE(saved.has_value());
    CHECK(saved->codec == kVst3StateCodec);
    CHECK(!saved->data.empty());

    setPlain(instance, "Latency", 10.0f, kMaxLatency);
    setPlain(instance, "Gain", 1.0f, 2.0f);
    setPlain(instance, "Tail", 0.0f, 30.0f);

    REQUIRE(instance.setState(*saved));
    CHECK(std::lround(plainOf(instance, "Latency", kMaxLatency)) == 1234);
    CHECK(plainOf(instance, "Gain", 2.0f) == 0.5f);
    CHECK(plainOf(instance, "Tail", 30.0f) == 3.0f);

    const auto again = instance.getState();
    REQUIRE(again.has_value());
    CHECK(again->data == saved->data);
}

TEST_CASE("torture: output modes silence nan and dc", "[torture][output]")
{
    ScopedJuceRuntime runtime;
    StereoBlock block(512);

    {
        auto torture = loadTorture("output=silence");
        REQUIRE(torture.instance->prepare(kStereo512));
        processBlocksOnAudioThread(*torture.instance, block, 2, 0.5f);
        CHECK(std::all_of(block.left.begin(), block.left.end(), [](float s) { return s == 0.0f; }));
    }
    {
        auto torture = loadTorture("output=dc");
        REQUIRE(torture.instance->prepare(kStereo512));
        processBlocksOnAudioThread(*torture.instance, block, 2, 0.0f);
        CHECK(block.left[100] == 0.5f);
        CHECK(block.right[100] == 0.5f);
    }
    {
        // El host (JucePluginInstance) no sanea la salida: se mide y se anota (hallazgo para WS-011 c).
        auto torture = loadTorture("output=nan");
        REQUIRE(torture.instance->prepare(kStereo512));
        processBlocksOnAudioThread(*torture.instance, block, 2, 0.25f);
        const bool finite = allFinite(block.left) && allFinite(block.right);
        report(std::string("output=nan: el host entrega la salida ") +
               (finite ? "saneada (finita)" : "tal cual (con NaN): no hay saneado en JucePluginInstance"));
        CHECK(!finite); // si algun dia el host sanea, este check se invierte a proposito
    }
}

TEST_CASE("torture: cpuBurn consumes the requested share of the block period", "[torture][cpu]")
{
    ScopedJuceRuntime runtime;
    auto torture = loadTorture("cpuBurn=90");
    REQUIRE(torture.instance->prepare(kStereo512));

    StereoBlock block(512);
    const double periodMs = 512.0 / 48000.0 * 1000.0;
    const double averageMs = processBlocksOnAudioThread(*torture.instance, block, 60);
    report("cpuBurn=90: bloque de 512 @48k (periodo " + fixed(periodMs, 2) + " ms), tiempo medio " +
           fixed(averageMs, 2) + " ms = " + fixed(100.0 * averageMs / periodMs, 0) + " % del periodo");
    CHECK(averageMs > 0.8 * periodMs);
    CHECK(averageMs < 1.5 * periodMs);
}

TEST_CASE("torture: crashOn and hangMs do nothing while the plugin is not armed", "[torture][armed]")
{
    ScopedJuceRuntime runtime;
    // Sin armed=true: ni crash al cargar ni al procesar, ni cuelgue (el unico hangMs de los tests, y no actua).
    auto torture = loadTorture("crashOn=load,hangMs=3000");
    REQUIRE(torture.instance->prepare(kStereo512));
    StereoBlock block(512);
    const double averageMs = processBlocksOnAudioThread(*torture.instance, block, 3);
    CHECK(averageMs < 50.0);
    CHECK(block.left[0] == 0.25f);

    auto processCrash = loadTorture("crashOn=process");
    REQUIRE(processCrash.instance->prepare(kStereo512));
    processBlocksOnAudioThread(*processCrash.instance, block, 2);
    CHECK(block.left[0] == 0.25f);
}

TEST_CASE("torture: crash on load prepare and process kills only the child process", "[torture][crash]")
{
    const auto exe = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    REQUIRE(exe.existsAsFile());

    struct Case
    {
        const char* config;
        bool expectCrash;
    };
    const std::array<Case, 5> cases{Case{"armed=true,crashOn=load", true}, Case{"armed=true,crashOn=prepare", true},
                                    Case{"armed=true,crashOn=process", true}, Case{"armed=true,crashOn=editor", true},
                                    Case{"crashOn=load", false}}; // sin armed: el hijo termina bien

    for (const auto& item : cases)
    {
        INFO("config = " << item.config);
#if !JUCE_WINDOWS
        // WS-240: fuera de Windows juce::ChildProcess da 0 a un hijo muerto por una señal (ver ChildExitStatus.h).
        // Mismo hijo y mismo criterio, leyendo la señal: el plugin de tortura aborta (SIGABRT) fuera de Windows.
        setEnv("WS_TORTURE_CHILD", item.config);
        const auto result = backlinedsp::test::runChild({exe.getFullPathName().toStdString(), kChildTestName},
                                                        std::chrono::milliseconds(60000));
        setEnv("WS_TORTURE_CHILD", "");
        REQUIRE(result.has_value());
        REQUIRE(result->finished);
        report(std::string("crash hijo: ") + item.config + " -> " + result->describe());
        if (item.expectCrash)
        {
            CHECK(result->signaled);
            CHECK(result->signal == SIGABRT);
        }
        else
        {
            CHECK(result->exited);
            CHECK(result->exitCode == 0);
        }
#else
        setEnv("WS_TORTURE_CHILD", item.config);
        juce::ChildProcess child;
        const bool started = child.start(juce::StringArray{exe.getFullPathName(), kChildTestName});
        setEnv("WS_TORTURE_CHILD", "");
        REQUIRE(started);

        const bool finished = child.waitForProcessToFinish(60000);
        if (!finished)
            child.kill();
        REQUIRE(finished);

        const auto code = static_cast<int>(child.getExitCode());
        std::ostringstream hex;
        hex << std::hex << static_cast<unsigned>(code);
        report(std::string("crash hijo: ") + item.config + " -> codigo de salida 0x" + hex.str());
        if (item.expectCrash)
        {
            CHECK(code != 0);
#if JUCE_WINDOWS
            CHECK(code == kWindowsAccessViolation);
#endif
        }
        else
        {
            CHECK(code == 0);
        }
#endif
    }
    // Si llegamos aqui, el proceso padre sobrevivio a los crashes de los hijos.
    SUCCEED("el padre sigue vivo");
}

// Cuerpo del proceso hijo: oculto, no corre por defecto; sin WS_TORTURE_CHILD no hace nada.
TEST_CASE(kChildTestName, "[.][torture-child]")
{
    const auto config = getEnv("WS_TORTURE_CHILD");
    if (config.empty())
        return;
#if JUCE_WINDOWS
    // Sin dialogo de "ha dejado de funcionar" (WER): el hijo muere en silencio con el codigo de la excepcion.
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
#endif
    ScopedJuceRuntime runtime;
    auto torture = loadTorture(config);
    REQUIRE(torture.instance->prepare(kStereo512));
    StereoBlock block(512);
    block.fill(0.25f);
    torture.instance->process(block.block, {});
    // crashOn=editor: createEditorIfNeeded() del procesador (sin mostrar ninguna ventana).
    torture.instance->juceProcessor().createEditorIfNeeded();
}

TEST_CASE("torture: latency events at 80 ms intervals", "[.][measure][torture-measure]")
{
    ScopedJuceRuntime runtime;
    for (const bool fromAudio : {true, false})
    {
        auto torture = loadTorture(fromAudio ? "latencyFromAudio=true" : "");
        LatencyEvents events;
        torture.instance->setEventListener(&events);
        REQUIRE(torture.instance->prepare(ProcessSetup{48000.0, 64, 2}));

        std::atomic<bool> stop{false};
        std::thread audio(
            [&]
            {
                StereoBlock block(64);
                while (!stop.load())
                {
                    block.fill(0.1f);
                    torture.instance->process(block.block, {});
                    std::this_thread::sleep_for(std::chrono::microseconds(1333)); // 64 muestras @48k
                }
            });

        std::size_t changes = 0;
        const auto begin = std::chrono::steady_clock::now();
        while (msSince(begin) < 5000.0)
        {
            setPlain(*torture.instance, "Latency", (changes++ % 2 == 0) ? 256.0f : 128.0f, kMaxLatency);
            runtime.runFor(80);
        }
        runtime.runFor(300); // deja salir el ultimo evento
        stop = true;
        audio.join();
        torture.instance->setEventListener(nullptr);

        std::vector<double> gaps;
        for (std::size_t i = 1; i < events.times.size(); ++i)
            gaps.push_back(std::chrono::duration<double, std::milli>(events.times[i] - events.times[i - 1]).count());
        std::sort(gaps.begin(), gaps.end());
        const auto settleWindows = std::count_if(gaps.begin(), gaps.end(), [](double gap) { return gap >= 100.0; });
        report(std::string("latencia ") + (fromAudio ? "desde audio" : "desde main") +
               ": cambios pedidos cada 80 ms = " + std::to_string(changes) +
               ", eventos que llegan a main = " + std::to_string(events.values.size()) +
               ", separacion mediana = " + (gaps.empty() ? "n/a" : fixed(gaps[gaps.size() / 2])) +
               " ms, minima = " + (gaps.empty() ? "n/a" : fixed(gaps.front())) +
               " ms, maxima = " + (gaps.empty() ? "n/a" : fixed(gaps.back())) +
               " ms, huecos >= kLatencySettleMs (100 ms) = " + std::to_string(settleWindows));
        CHECK(!events.values.empty());
    }
}
#endif
