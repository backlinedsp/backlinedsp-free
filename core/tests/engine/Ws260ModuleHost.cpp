// WS-260 (e2): ejecutable de prueba `backlinedsp-ws260-module-host`. Un motor con un módulo `test.probe` que publica
// `modules.test.probe` al arrancar y un contador que sube cada segundo por postToMain(). Sirve para la demostración
// (`backlinedsp-cli state`, `cmd engine.shutdown`). No es la Free ni la Pro, no se instala ni se empaqueta. Se niega a
// arrancar sin BACKLINEDSP_DATA_DIR (nunca toca la carpeta de datos real).
// WS-260 (e4): el módulo además observa (cuenta cortes y recalls en su estado) y quita `ch2` de cada recall. Con
// `--audio=simulated` el motor usa el dispositivo simulado (con los fallos de BACKLINEDSP_SIM_FAULTS, como
// `--headless --audio=simulated`) y ningún formato de plugin; sin él, sin audio.
//
// Uso: backlinedsp-ws260-module-host --port=<n> [--timeout-s=<n>] [--audio=off|simulated] [--session=<archivo>]
//      (60 s por defecto: nunca vive más)

#include "Ws260TestModule.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/edition/EngineExtension.h"
#include "backlinedsp/engine/Engine.h"
#include "protocol/Env.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;

namespace
{
/// `test.probe`: publica {"counter":0,"cuts":0,"recalls":0,"started":true} y, desde un hilo propio, encola cada segundo
/// una tarea que sube el contador y lo vuelve a publicar (en main, que es donde se puede publicar). Las órdenes
/// `test.probe.*` (echo, fail, coreError, edit, publish, throw, badData…) son las del módulo de prueba (WS-260 e3). e4:
/// cuenta los cortes (onCut) y los recalls (onSnapshotRecalled) y quita `ch2` de cada recall (RecallShaper).
class CounterProbe final : public testing::TestShaperModule
{
public:
    CounterProbe()
        : TestShaperModule(testing::ProbeOptions{}, std::make_shared<testing::ProbeLog>(), dropSecondChannel())
    {
    }

    ~CounterProbe() override
    {
        joinThread();
    }

    bool start(EngineModuleHost& host) override
    {
        TestProbeModule::start(host);
        host_ = &host;
        host.publishState(stateText());
        thread_ = std::thread(
            [this]
            {
                while (!stop_)
                {
                    for (int i = 0; i < 100 && !stop_; ++i)
                        std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    if (stop_)
                        break;
                    host_->postToMain(
                        [this]
                        {
                            ++counter_;
                            host_->publishState(stateText());
                        });
                }
            });
        return true;
    }

    void stop() override
    {
        joinThread();
        TestProbeModule::stop();
    }

    void onCut(std::string_view entryJson) override
    {
        TestObserverModule::onCut(entryJson);
        ++cuts_;
        host_->publishState(stateText());
    }

    void onSnapshotRecalled(SnapshotId id) override
    {
        TestObserverModule::onSnapshotRecalled(id);
        ++recalls_;
        host_->publishState(stateText());
    }

private:
    static testing::ShapeOptions dropSecondChannel()
    {
        testing::ShapeOptions shape;
        shape.dropChannels = {ChannelId{2}};
        return shape;
    }

    std::string stateText() const
    {
        return "{\"counter\":" + std::to_string(counter_) + ",\"cuts\":" + std::to_string(cuts_) +
               ",\"recalls\":" + std::to_string(recalls_) + ",\"started\":true}";
    }

    void joinThread()
    {
        stop_ = true;
        if (thread_.joinable())
            thread_.join();
    }

    EngineModuleHost* host_ = nullptr;
    int counter_ = 0; // sólo se tocan en main (start, tareas y enganches)
    int cuts_ = 0;
    int recalls_ = 0;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

long parseNumber(const char* text, long fallback)
{
    if (text == nullptr || *text == '\0')
        return fallback;
    char* end = nullptr;
    const long value = std::strtol(text, &end, 10);
    return end != nullptr && *end == '\0' ? value : fallback;
}
} // namespace

int main(int argc, char** argv)
{
    if (getEnv("BACKLINEDSP_DATA_DIR").empty())
    {
        std::fputs("backlinedsp-ws260-module-host: se niega a arrancar sin BACKLINEDSP_DATA_DIR (usa una carpeta de "
                   "prueba, nunca la real)\n",
                   stderr);
        return 2;
    }
    long port = 29962;
    long timeoutSeconds = 60;
    std::string audio = "off";
    std::string session;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strncmp(argv[i], "--port=", 7) == 0)
            port = parseNumber(argv[i] + 7, port);
        else if (std::strncmp(argv[i], "--timeout-s=", 12) == 0)
            timeoutSeconds = parseNumber(argv[i] + 12, timeoutSeconds);
        else if (std::strncmp(argv[i], "--audio=", 8) == 0)
            audio = argv[i] + 8;
        else if (std::strncmp(argv[i], "--session=", 10) == 0)
            session = argv[i] + 10;
    }
    if (audio != "off" && audio != "simulated")
    {
        std::fputs("backlinedsp-ws260-module-host: --audio sólo admite off o simulated (nunca un dispositivo real)\n",
                   stderr);
        return 2;
    }

    EngineOptions options;
    options.product = "BacklineDSP ws260 module host";
    options.appVersion = "0.0.0-test";
    options.audio = EngineAudioMode::Off;
    options.autosave = false;
    options.reopenLastSession = false;
    options.recoverAutosave = false;
    options.remoteUiDirectory = std::filesystem::path{}; // no servir el remoto web
    options.firstPort = static_cast<std::uint16_t>(port);
    options.lastPort = static_cast<std::uint16_t>(port);
    if (!session.empty()) // el argumento, en UTF-8
        options.sessionFile = std::filesystem::path(std::u8string(session.begin(), session.end()));
    // WS-260 (e4): dispositivo simulado (nunca uno real) y ningún formato de plugin (nada del sistema se carga).
    std::optional<audio_detail::ScopedJuceRuntime> juce;
    if (audio == "simulated")
    {
        std::vector<audio_detail::SimulatedFault> faults;
        if (const auto text = getEnv("BACKLINEDSP_SIM_FAULTS"); !text.empty())
        {
            if (const auto parsed = audio_detail::parseSimulatedFaults(text))
                faults = *parsed;
            else
                std::fprintf(stderr, "BACKLINEDSP_SIM_FAULTS no válido (se ignora): %s\n", text.c_str());
        }
        juce.emplace(); // main de JUCE (temporizadores del motor de audio): este hilo
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = [faults]
        {
            audio_detail::SimulatedAudioOptions simulated;
            simulated.faults = faults;
            return audio_detail::createSimulatedAudioEngine(simulated);
        };
        options.pluginFormats = [] { return std::vector<std::unique_ptr<PluginFormat>>{}; };
    }
    options.modules = []
    {
        std::vector<std::unique_ptr<EngineModule>> modules;
        modules.push_back(std::make_unique<CounterProbe>());
        return modules;
    };

    auto engine = createEngine(std::move(options));
    const auto started = engine->start();
    if (!started.ok)
    {
        std::fprintf(stderr, "no arranca: %s\n", started.error.c_str());
        return 1;
    }
    std::printf("backlinedsp-ws260-module-host escuchando en el puerto %u (audio %s)\n",
                static_cast<unsigned>(started.port), audio.c_str());
    std::fflush(stdout);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeoutSeconds);
    while (!engine->shutdownRequested() && std::chrono::steady_clock::now() < deadline)
    {
        engine->pump();
        if (juce)
            juce->runFor(5);
        else
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const bool timedOut = !engine->shutdownRequested();
    engine->stop();
    std::printf(timedOut ? "tiempo agotado: motor parado\n" : "engine.shutdown: motor parado\n");
    return 0;
}
