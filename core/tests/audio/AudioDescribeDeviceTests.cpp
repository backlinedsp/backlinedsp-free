// WS-022: describeDevice()/probeAsync() del AudioEngine real (JUCE). Ninguno abre un stream: describir crea, como
// mucho, el objeto de dispositivo (WASAPI/DirectSound) o consulta metadatos del driver (ASIO, sin createBuffers ni
// start).
//  - El primero corre siempre: un backend inexistente se describe como el del sistema, con aviso.
//  - El segundo (CA3) recorre todos los dispositivos de la máquina y mide tiempos; sólo con WS_AUDIO_DEVICE_TESTS=1.
//    El modo exclusivo de WASAPI sólo con WS_AUDIO_EXCLUSIVE_OK=1 (tras comprobar que no hay otra app con audio).
// Nombres de TEST_CASE en ASCII.

#include "audio/JuceRuntime.h"
#include "backlinedsp/audio/AudioEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::audio_detail;
using Clock = std::chrono::steady_clock;

namespace
{
std::string env(const char* name)
{
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&value, &size, name) != 0 || value == nullptr)
        return {};
    std::string result(value);
    std::free(value);
    return result;
#else
    const char* value = std::getenv(name);
    return value != nullptr ? std::string(value) : std::string();
#endif
}

double msSince(Clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

const char* methodText(DescribeMethod m)
{
    switch (m)
    {
    case DescribeMethod::DriverQuery:
        return "driverQuery";
    case DescribeMethod::DeviceObject:
        return "deviceObject";
    case DescribeMethod::OpenDevice:
        return "openDevice";
    case DescribeMethod::None:
        break;
    }
    return "none";
}

std::string join(const std::vector<int>& v)
{
    std::ostringstream out;
    for (std::size_t i = 0; i < v.size(); ++i)
        out << (i ? "," : "") << v[i];
    return out.str();
}

std::string rates(const std::vector<double>& v)
{
    std::ostringstream out;
    for (std::size_t i = 0; i < v.size(); ++i)
        out << (i ? "," : "") << static_cast<long>(v[i]);
    return out.str();
}

void print(const AudioDeviceDescription& d, double wallMs)
{
    std::cout << std::fixed << std::setprecision(1) << "  " << d.backend << " | in '" << d.inputDevice << "' out '"
              << d.outputDevice << "' | " << methodText(d.method) << " | " << d.inputNames.size() << " ent / "
              << d.outputNames.size() << " sal | tasas {" << rates(d.sampleRates) << "} | buffers "
              << d.bufferSizes.size() << " (por defecto " << d.defaultBufferSize << ") | tasa por defecto "
              << d.defaultSampleRate << " actual " << d.currentSampleRate << " | canales por defecto in {"
              << join(d.defaultInputChannels) << "} out {" << join(d.defaultOutputChannels) << "} | " << d.elapsedMs
              << " ms (" << wallMs << " ms con el candado)";
    if (!d.error.empty())
        std::cout << " | error: " << d.error;
    for (const auto& w : d.warnings)
        std::cout << " | aviso: " << w;
    std::cout << "\n";
}
} // namespace

TEST_CASE("audio ws022: real engine describes an unknown backend as the system one without opening it",
          "[audio][ws022][engine]")
{
    ScopedJuceRuntime runtime;
    auto engine = createAudioEngine();
    const auto backends = engine->listBackends();
    REQUIRE_FALSE(backends.empty());

    AudioDeviceSetup wanted;
    wanted.backend = "Backend que no existe (WS-022)";
    wanted.outputDevice = "x";
    const auto d = engine->describeDevice(wanted);
    CHECK(d.backend == backends.front());
    CHECK_FALSE(d.warnings.empty());
    CHECK(engine->status().state == EngineState::Closed);

    // La misma pregunta por la sonda asíncrona: vuelve de inmediato y el resultado llega por pumpProbes().
    bool delivered = false;
    DeviceProbeResult result;
    const auto t0 = Clock::now();
    const auto id = engine->probeAsync(wanted,
                                       [&](const DeviceProbeResult& r)
                                       {
                                           delivered = true;
                                           result = r;
                                       });
    CHECK(id != 0);
    CHECK(msSince(t0) < 100.0);
    while (!delivered && msSince(t0) < kProbeTimeoutMs + 2000)
    {
        runtime.runFor(5);
        engine->pumpProbes();
    }
    REQUIRE(delivered);
    CHECK(result.id == id);
    CHECK(result.status != ProbeStatus::TimedOut);
    CHECK(result.description.backend == backends.front());
    CHECK_FALSE(result.description.warnings.empty());
    CHECK_FALSE(engine->cancelProbe(id));
    CHECK(engine->status().state == EngineState::Closed);
}

TEST_CASE("audio ws022: describe every device on this machine (WS_AUDIO_DEVICE_TESTS=1)",
          "[audio][ws022][device][integration]")
{
    if (env("WS_AUDIO_DEVICE_TESTS") != "1")
        SKIP("WS_AUDIO_DEVICE_TESTS != 1: descripción de dispositivos reales desactivada");
    const bool exclusiveOk = env("WS_AUDIO_EXCLUSIVE_OK") == "1";

    ScopedJuceRuntime runtime;
    auto engine = createAudioEngine();
    const auto t0 = Clock::now();
    const auto backends = engine->listBackends();
    std::cout << "listBackends: " << backends.size() << " en " << msSince(t0) << " ms\n";

    int described = 0;
    for (const auto& backend : backends)
    {
        if (backend.find("Exclusive") != std::string::npos && !exclusiveOk)
        {
            std::cout << "[" << backend << "] omitido: WS_AUDIO_EXCLUSIVE_OK != 1\n";
            continue;
        }
        const auto t1 = Clock::now();
        const auto names = engine->listDeviceNames(backend);
        std::cout << "[" << backend << "] listDeviceNames: " << names.inputs.size() << " entradas, "
                  << names.outputs.size() << " salidas, separadas=" << names.separateInputsAndOutputs
                  << ", sistema in '" << names.defaultInput << "' out '" << names.defaultOutput << "' en "
                  << msSince(t1) << " ms\n";
        std::vector<AudioDeviceSetup> setups;
        for (const auto& out : names.outputs)
            setups.push_back({backend, names.separateInputsAndOutputs ? std::string() : out, out});
        if (names.separateInputsAndOutputs)
            for (const auto& in : names.inputs)
                setups.push_back({backend, in, std::string()});
        if (names.separateInputsAndOutputs && !names.defaultInput.empty() && !names.defaultOutput.empty())
            setups.push_back({backend, names.defaultInput, names.defaultOutput}); // par entrada + salida
        for (const auto& s : setups)
        {
            const auto t2 = Clock::now();
            const auto d = engine->describeDevice(s);
            print(d, msSince(t2));
            CHECK(d.backend == backend);
            CHECK(d.warnings.empty());
            if (backend == "ASIO")
                CHECK((d.method == DescribeMethod::DriverQuery || !d.error.empty()));
            ++described;
        }
    }

    // Sonda asíncrona de todos los dispositivos ASIO a la vez: main sigue libre mientras el hilo de dispositivos
    // los describe uno detrás de otro.
    if (std::find(backends.begin(), backends.end(), "ASIO") != backends.end())
    {
        const auto names = engine->listDeviceNames("ASIO");
        int pending = 0;
        int mainLoops = 0;
        double maxStartMs = 0.0;
        const auto t3 = Clock::now();
        for (const auto& name : names.outputs)
        {
            const auto t4 = Clock::now();
            const auto id = engine->probeAsync({"ASIO", name, name},
                                               [&](const DeviceProbeResult& r)
                                               {
                                                   std::cout << "  probeAsync ASIO '" << name << "': estado "
                                                             << static_cast<int>(r.status) << ", " << r.elapsedMs
                                                             << " ms\n";
                                                   --pending;
                                               });
            maxStartMs = std::max(maxStartMs, msSince(t4));
            pending += id != 0 ? 1 : 0;
        }
        while (pending > 0 && msSince(t3) < 60000)
        {
            runtime.runFor(5);
            engine->pumpProbes();
            ++mainLoops;
        }
        std::cout << "probeAsync ASIO: " << names.outputs.size() << " sondas en " << msSince(t3)
                  << " ms; probeAsync() tardó como mucho " << maxStartMs << " ms; main dio " << mainLoops
                  << " vueltas de 5 ms mientras tanto\n";
        CHECK(pending == 0);
        CHECK(maxStartMs < 50.0);
    }
    std::cout << "descritos: " << described << "\n";
    CHECK(engine->status().state == EngineState::Closed); // nada se abrió
}
