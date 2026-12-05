// WS-010: AudioEngine con JUCE. El primer test no abre ningún dispositivo (rutas de error y estado inicial). El segundo
// es el test de integración de CA3: sólo corre con WS_AUDIO_DEVICE_TESTS=1 y abre un dispositivo real.
//
// Variables de entorno del test de integración:
//   WS_AUDIO_DEVICE_TESTS=1            lo activa (si no, SKIP)
//   WS_AUDIO_DEVICE_TEST_SECONDS=60    duración con el stream en marcha
//   WS_AUDIO_DEVICE_BACKEND="Windows Audio"   tipo JUCE (WASAPI compartido por defecto en Windows)
//   WS_AUDIO_DEVICE_OUT / WS_AUDIO_DEVICE_IN  nombre exacto; por defecto la Volt si aparece, si no el primero listado.
//                                      WS_AUDIO_DEVICE_IN=none abre sólo la salida.
//   WS_AUDIO_DEVICE_RATE / WS_AUDIO_DEVICE_BUFFER   48000 / 480 por defecto
//   WS_AUDIO_DEVICE_IN_CHANNELS / WS_AUDIO_DEVICE_OUT_CHANNELS   "1,2" por defecto; "all" = vacío (todos). La Realtek
//                                      en WASAPI compartido anuncia 64 salidas y abrir todas falla.
//   WS_AUDIO_DEVICE_MAX_XRUNS=0        xruns tolerados (driver + overruns + huecos)

#include "audio/EngineDiagnostics.h"
#include "audio/EngineStateMachine.h"
#include "audio/JuceRuntime.h"
#include "audio/PassthroughRenderer.h"
#include "backlinedsp/audio/AudioEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::audio_detail;

namespace
{
std::string envOr(const char* name, const std::string& fallback)
{
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&value, &size, name) != 0 || value == nullptr)
        return fallback;
    std::string result(value);
    std::free(value);
    return result;
#else
    const char* value = std::getenv(name);
    return value != nullptr ? std::string(value) : fallback;
#endif
}

class RecordingListener final : public AudioEngineListener
{
public:
    void audioEngineStatusChanged(const AudioEngineStatus& status) override
    {
        if (states.empty() || states.back() != status.state)
            states.push_back(status.state);
        ++notifications;
    }
    std::vector<EngineState> states;
    int notifications = 0;
};

double msBetween(std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b)
{
    return std::chrono::duration<double, std::milli>(b - a).count();
}

std::string fixed(double value, int decimals)
{
    std::ostringstream out;
    out << std::fixed << std::setprecision(decimals) << value;
    return out.str();
}

std::string join(const std::vector<std::string>& items)
{
    std::string out;
    for (const auto& item : items)
        out += (out.empty() ? "" : " | ") + item;
    return out;
}

/// "1,2" -> {1, 2}; "all" -> {} (todos los canales del dispositivo).
std::vector<int> parseChannels(const std::string& text)
{
    std::vector<int> channels;
    if (text == "all")
        return channels;
    std::stringstream in(text);
    std::string item;
    while (std::getline(in, item, ','))
        if (!item.empty())
            channels.push_back(std::stoi(item));
    return channels;
}

/// Primer dispositivo con canales del lado pedido; prefiere la Volt si está conectada.
std::string pickDevice(const std::vector<AudioDeviceInfo>& devices, bool wantInput)
{
    std::string first;
    for (const auto& d : devices)
    {
        if ((wantInput ? d.inputNames : d.outputNames).empty())
            continue;
        if (d.name.find("Volt") != std::string::npos)
            return d.name;
        if (first.empty())
            first = d.name;
    }
    return first;
}

void printStatus(const char* label, const AudioEngineStatus& s)
{
    std::cout << label << " estado=" << toString(s.state) << " backend='" << s.backend << "' dispositivo='"
              << s.deviceName << "' sr=" << s.sampleRate << " buffer=" << s.bufferSize
              << " efectivo=" << s.effectiveBufferSize << " periodo_medido_ms=" << fixed(s.measuredPeriodMs, 3)
              << " in=" << s.numInputs << " out=" << s.numOutputs << " latencia_in=" << s.inputLatencySamples
              << " latencia_out=" << s.outputLatencySamples << " xruns_driver=" << s.driverXruns
              << " overruns=" << s.overruns << " huecos=" << s.callbackGaps << " cpu=" << fixed(100.0 * s.cpuLoad, 1)
              << "% error='" << s.lastError << "'\n";
}
} // namespace

TEST_CASE("audio: AudioEngine sin dispositivo: estado inicial y errores de open()", "[audio][engine]")
{
    ScopedJuceRuntime runtime;
    auto engine = createAudioEngine();
    REQUIRE(engine != nullptr);
    CHECK(engine->status().state == EngineState::Closed);
    CHECK(engine->physicalMeters().meterCount() == 0);
    CHECK_FALSE(engine->hasControlPanel());
    REQUIRE(dynamic_cast<EngineDiagnosticsSource*>(engine.get()) != nullptr);

    RecordingListener listener;
    PassthroughRenderer renderer;
    engine->setListener(&listener);
    engine->setRenderer(&renderer);

    SECTION("backend inexistente")
    {
        AudioDeviceSetup setup;
        setup.backend = "Backend que no existe";
        setup.outputDevice = "x";
        const auto result = engine->open(setup);
        CHECK_FALSE(result.ok);
        CHECK(result.error.find("Backend que no existe") != std::string::npos);
        CHECK(result.status.state == EngineState::Error);
        CHECK(result.status.lastError == result.error);
    }

    SECTION("dispositivo inexistente en un backend real")
    {
        const auto backends = engine->listBackends();
        REQUIRE_FALSE(backends.empty());
        AudioDeviceSetup setup;
        setup.backend = backends.front();
        setup.outputDevice = "Dispositivo que no existe (WS-010)";
        const auto result = engine->open(setup);
        CHECK_FALSE(result.ok);
        CHECK(result.error.find("no existe la salida") != std::string::npos);
        CHECK(engine->status().state == EngineState::Error);
    }

    // open() publica Starting y después Error; el renderer nunca llegó a prepararse.
    REQUIRE(listener.states.size() == 2);
    CHECK(listener.states[0] == EngineState::Starting);
    CHECK(listener.states[1] == EngineState::Error);
    CHECK(renderer.prepareCount() == 0);

    engine->close();
    CHECK(engine->status().state == EngineState::Closed);
    CHECK(listener.states.back() == EngineState::Closed);
    engine->setRenderer(nullptr);
    engine->setListener(nullptr);
}

TEST_CASE("audio: dispositivo real durante N s (WS_AUDIO_DEVICE_TESTS=1)", "[audio][device][integration]")
{
    if (envOr("WS_AUDIO_DEVICE_TESTS", "") != "1")
        SKIP("WS_AUDIO_DEVICE_TESTS != 1: test de dispositivo real desactivado");

    const int seconds = std::max(1, std::stoi(envOr("WS_AUDIO_DEVICE_TEST_SECONDS", "60")));
    const auto maxXruns = static_cast<std::uint64_t>(std::stoll(envOr("WS_AUDIO_DEVICE_MAX_XRUNS", "0")));

    ScopedJuceRuntime runtime;
    auto engine = createAudioEngine();
    auto* diagnostics = dynamic_cast<EngineDiagnosticsSource*>(engine.get());
    REQUIRE(diagnostics != nullptr);

    // --- listado (lo que daría `backlinedsp-free --list-audio-devices` con este módulo) ---------------------------
    const auto listStart = std::chrono::steady_clock::now();
    const auto backends = engine->listBackends();
    std::cout << "backends (" << fixed(msBetween(listStart, std::chrono::steady_clock::now()), 1)
              << " ms): " << join(backends) << "\n";
    const auto backend = envOr("WS_AUDIO_DEVICE_BACKEND", "Windows Audio");
    REQUIRE(std::find(backends.begin(), backends.end(), backend) != backends.end());

    const auto devicesStart = std::chrono::steady_clock::now();
    const auto devices = engine->listDevices(backend);
    std::cout << "dispositivos de '" << backend << "' ("
              << fixed(msBetween(devicesStart, std::chrono::steady_clock::now()), 1) << " ms):\n";
    for (const auto& d : devices)
    {
        std::cout << "  - '" << d.name << "' in=" << d.inputNames.size() << " out=" << d.outputNames.size()
                  << " rates={";
        for (std::size_t i = 0; i < d.sampleRates.size(); ++i)
            std::cout << (i ? "," : "") << d.sampleRates[i];
        std::cout << "} buffers={";
        for (std::size_t i = 0; i < d.bufferSizes.size(); ++i)
            std::cout << (i ? "," : "") << d.bufferSizes[i];
        std::cout << "} por_defecto=" << d.defaultSampleRate << "/" << d.defaultBufferSize << "\n";
    }

    AudioDeviceSetup setup;
    setup.backend = backend;
    setup.outputDevice = envOr("WS_AUDIO_DEVICE_OUT", pickDevice(devices, false));
    const auto inputChoice = envOr("WS_AUDIO_DEVICE_IN", pickDevice(devices, true));
    setup.inputDevice = inputChoice == "none" ? std::string() : inputChoice;
    setup.sampleRate = std::stod(envOr("WS_AUDIO_DEVICE_RATE", "48000"));
    setup.bufferSize = std::stoi(envOr("WS_AUDIO_DEVICE_BUFFER", "480"));
    const auto inChannels = envOr("WS_AUDIO_DEVICE_IN_CHANNELS", "1,2");
    const auto outChannels = envOr("WS_AUDIO_DEVICE_OUT_CHANNELS", "1,2");
    setup.inputChannels = parseChannels(inChannels);
    setup.outputChannels = parseChannels(outChannels);
    REQUIRE_FALSE(setup.outputDevice.empty());
    std::cout << "abriendo: out='" << setup.outputDevice << "' in='" << setup.inputDevice << "' " << setup.sampleRate
              << " Hz, " << setup.bufferSize << " muestras pedidas, canales in=" << inChannels << " out=" << outChannels
              << ", " << seconds << " s\n";

    // Ganancia 0: el passthrough recorre todo el camino pero no realimenta micro y altavoces del portátil.
    PassthroughRenderer renderer(0.0f);
    RecordingListener listener;
    engine->setRenderer(&renderer);
    engine->setListener(&listener);

    // --- open() ---------------------------------------------------------------------------------------------------
    const auto openStart = std::chrono::steady_clock::now();
    const auto result = engine->open(setup);
    const double openMs = msBetween(openStart, std::chrono::steady_clock::now());
    const auto open = diagnostics->lastOpenDiagnostics();
    std::cout << "open(): ok=" << result.ok << " total=" << fixed(openMs, 1) << " ms (interno "
              << fixed(open.totalOpenMs, 1) << " ms) intentos=" << open.attempts.size() << " error='" << result.error
              << "'\n";
    for (const auto& a : open.attempts)
        std::cout << "  intento: pedido=" << a.requestedBufferSize << " aceptado=" << a.acceptedBufferSize
                  << " driver_open=" << fixed(a.driverOpenMs, 1) << " ms start=" << fixed(a.startMs, 1)
                  << " ms primer_callback=" << fixed(a.firstCallbackMs, 1) << " ms sonda=" << fixed(a.probeMs, 1)
                  << " ms cadencia_ok=" << a.cadence.ok << " entregado=" << fixed(100.0 * a.cadence.deliveredRatio, 2)
                  << "% periodo=" << fixed(a.cadence.measuredPeriodMs, 3)
                  << " ms buffer_efectivo=" << a.cadence.effectiveBufferSize << " overruns_sonda=" << a.probeOverruns
                  << " huecos_sonda=" << a.probeGaps << " error='" << a.error << "'\n";
    printStatus("tras open():", result.status);
    REQUIRE(result.ok);
    REQUIRE(engine->status().state == EngineState::Running);
    // Una preparación por formato distinto probado; cada cambio de formato libera antes la anterior.
    CHECK(renderer.prepareCount() >= 1);
    CHECK(renderer.releaseCount() == renderer.prepareCount() - 1);
    CHECK(renderer.lastSpec().maxBlockSize == result.status.bufferSize);
    CHECK(renderer.lastSpec().sampleRate == result.status.sampleRate);

    // --- N segundos con el stream en marcha; lectura de medidores a kMeterRateHz como el temporizador del motor ---
    const auto statsBefore = diagnostics->runtimeStats();
    std::array<MeterReading, 64> readings{};
    std::uint64_t meterReads = 0;
    float maxInputPeak = 0.0f;
    const auto runStart = std::chrono::steady_clock::now();
    int nextReport = 10;
    while (msBetween(runStart, std::chrono::steady_clock::now()) < seconds * 1000.0)
    {
        runtime.runFor(1000 / kMeterRateHz);
        const auto n = engine->physicalMeters().readMeters(readings);
        ++meterReads;
        for (std::size_t i = 0; i < n; ++i)
            if (readings[i].key.point == MeterPoint::PhysicalInput)
                maxInputPeak = std::max(maxInputPeak, readings[i].peak);
        const double elapsed = msBetween(runStart, std::chrono::steady_clock::now()) / 1000.0;
        if (elapsed >= nextReport)
        {
            const auto s = engine->status();
            std::cout << "t=" << fixed(elapsed, 1) << " s estado=" << toString(s.state)
                      << " xruns_driver=" << s.driverXruns << " overruns=" << s.overruns << " huecos=" << s.callbackGaps
                      << " cpu=" << fixed(100.0 * s.cpuLoad, 2) << "%\n";
            nextReport += 10;
        }
    }
    const double runSeconds = msBetween(runStart, std::chrono::steady_clock::now()) / 1000.0;
    const auto status = engine->status();
    const auto stats = diagnostics->runtimeStats();
    const auto callbacks = stats.callbacks - statsBefore.callbacks;
    const auto samples = stats.samples - statsBefore.samples;
    const auto publications = stats.meterPublications - statsBefore.meterPublications;
    const double expectedCallbacks =
        status.effectiveBufferSize > 0 ? runSeconds * status.sampleRate / status.effectiveBufferSize : 0.0;
    const auto xruns = status.driverXruns + status.overruns + status.callbackGaps;

    printStatus("tras la ejecución:", status);
    std::cout << "duración medida: " << fixed(runSeconds, 2) << " s\n"
              << "callbacks: " << callbacks << " (esperados " << fixed(expectedCallbacks, 0) << ", "
              << fixed(expectedCallbacks > 0 ? 100.0 * callbacks / expectedCallbacks : 0.0, 2) << " %)\n"
              << "muestras entregadas / tiempo real: " << fixed(100.0 * samples / (runSeconds * status.sampleRate), 2)
              << " %\n"
              << "callback más largo: " << fixed(stats.maxCallbackNs / 1.0e6, 3)
              << " ms | hueco máximo: " << fixed(stats.maxGapNs / 1.0e6, 3) << " ms | periodo "
              << fixed(status.measuredPeriodMs, 3) << " ms\n"
              << "medidores: " << publications << " publicaciones de RMS en " << fixed(runSeconds, 2)
              << " s = " << fixed(publications / runSeconds, 2) << " Hz (objetivo " << kMeterRateHz << " Hz; "
              << stats.samplesPerMeterPublication << " muestras por publicación) | lecturas de main: " << meterReads
              << " (" << fixed(meterReads / runSeconds, 2) << " Hz) | pico máx. de entrada " << fixed(maxInputPeak, 4)
              << "\n"
              << "eventos audio->main: vaciados=" << stats.eventsDrained << " descartados=" << stats.eventsDropped
              << " | avisos al listener=" << listener.notifications << " | errores del driver=" << stats.driverErrors
              << " | reintentos=" << stats.reopenAttempts << "\n"
              << "renderer: bloques=" << renderer.renderedBlocks() << "\n"
              << "XRUNS TOTALES (driver + overruns + huecos > 2 periodos) = " << xruns << "\n";

    CHECK(status.state == EngineState::Running);
    CHECK(status.lastError.empty());
    CHECK(stats.driverErrors == 0);
    CHECK(stats.reopenAttempts == 0);
    CHECK(xruns <= maxXruns);
    CHECK(callbacks >= static_cast<std::uint64_t>(0.97 * expectedCallbacks));
    CHECK(publications >= static_cast<std::uint64_t>(0.97 * kMeterRateHz * runSeconds));
    CHECK(engine->physicalMeters().meterCount() == static_cast<std::size_t>(status.numInputs + status.numOutputs));
    REQUIRE(listener.states.size() >= 2);
    CHECK(listener.states[0] == EngineState::Starting);
    CHECK(listener.states[1] == EngineState::Running);

    // --- close() ----------------------------------------------------------------------------------------------------
    const auto closeStart = std::chrono::steady_clock::now();
    engine->close();
    std::cout << "close(): " << fixed(msBetween(closeStart, std::chrono::steady_clock::now()), 1) << " ms\n";
    CHECK(engine->status().state == EngineState::Closed);
    CHECK(renderer.releaseCount() == renderer.prepareCount());
    engine->setRenderer(nullptr);
    engine->setListener(nullptr);
}
