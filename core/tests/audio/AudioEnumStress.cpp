// WS-022: herramienta de estrés de la enumeración de dispositivos (no forma parte de ctest). Un proceso = una pasada;
// el bucle de N procesos lo hace ws022-crashwatch para contar cierres inesperados.
//
//   backlinedsp-audio-enum-stress [--mode=thread|main|probe] [--backends=ASIO,DirectSound] [--repeat=N] [--destroy]
//
//   thread  (por defecto) como la pantalla I/O de WS-034: main corre el bucle de mensajes de JUCE y un hilo secundario
//           con COM STA crea el AudioEngine, lista los backends y enumera cada uno; al terminar el motor se filtra
//           (IDeviceLister::leakOnShutdown) salvo con --destroy.
//   main    lo mismo en el hilo principal (equivale a `backlinedsp-free --list-audio-devices`).
//   probe   main pide probeAsync() de cada dispositivo y bombea pumpProbes() (API de WS-022).
// --repeat=N repite la pasada N veces dentro del mismo proceso. Imprime una línea por backend con dispositivos y
// tiempo.

#include "audio/JuceRuntime.h"
#include "backlinedsp/audio/AudioEngine.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objbase.h>
#endif

#include <atomic>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using Clock = std::chrono::steady_clock;

namespace
{
struct Options
{
    std::string mode = "thread";
    std::vector<std::string> backends; ///< vacío = todos
    int repeat = 1;
    bool destroy = false;
};

double msSince(Clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

bool wanted(const Options& o, const std::string& backend)
{
    if (o.backends.empty())
        return true;
    for (const auto& b : o.backends)
        if (b == backend)
            return true;
    return false;
}

/// Una pasada de listBackends() + listDevices() por backend. Devuelve los dispositivos vistos.
int enumerateOnce(AudioEngine& engine, const Options& o, std::ostream& out)
{
    int total = 0;
    const auto t0 = Clock::now();
    const auto backends = engine.listBackends();
    out << "  listBackends: " << backends.size() << " en " << msSince(t0) << " ms\n";
    for (const auto& backend : backends)
    {
        if (!wanted(o, backend))
            continue;
        const auto t1 = Clock::now();
        const auto devices = engine.listDevices(backend);
        int withChannels = 0;
        for (const auto& d : devices)
            withChannels += (d.inputNames.empty() && d.outputNames.empty()) ? 0 : 1;
        out << "  " << backend << ": " << devices.size() << " dispositivos (" << withChannels << " con canales) en "
            << msSince(t1) << " ms\n";
        total += static_cast<int>(devices.size());
    }
    return total;
}

#ifdef _WIN32
struct ScopedSta
{
    ScopedSta() : hr(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))
    {
    }
    ~ScopedSta()
    {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
    HRESULT hr;
};
#else
struct ScopedSta
{
};
#endif

int runThread(const Options& o, audio_detail::ScopedJuceRuntime& runtime)
{
    std::atomic<bool> done{false};
    std::ostringstream log;
    int total = 0;
    std::thread worker(
        [&]
        {
            ScopedSta sta; // como ScopedComApartment de IoLogic.cpp: no se deshace mientras vive el motor
            auto engine = createAudioEngine();
            for (int r = 0; r < o.repeat; ++r)
            {
                log << "pasada " << (r + 1) << " (hilo secundario)\n";
                total += enumerateOnce(*engine, o, log);
            }
            if (o.destroy)
                engine.reset();
            else
                (void)engine.release(); // como IDeviceLister::leakOnShutdown en la UI
            done = true;
        });
    while (!done)
        runtime.runFor(20); // main sigue despachando mensajes de JUCE, como la UI
    worker.join();
    std::cout << log.str();
    return total;
}

int runMain(const Options& o)
{
    auto engine = createAudioEngine();
    int total = 0;
    for (int r = 0; r < o.repeat; ++r)
    {
        std::cout << "pasada " << (r + 1) << " (hilo principal)\n";
        total += enumerateOnce(*engine, o, std::cout);
    }
    if (!o.destroy)
        (void)engine.release();
    return total;
}

int runProbe(const Options& o, audio_detail::ScopedJuceRuntime& runtime)
{
    auto engine = createAudioEngine();
    int total = 0;
    for (int r = 0; r < o.repeat; ++r)
    {
        std::cout << "pasada " << (r + 1) << " (probeAsync)\n";
        for (const auto& backend : engine->listBackends())
        {
            if (!wanted(o, backend))
                continue;
            const auto names = engine->listDeviceNames(backend);
            std::vector<AudioDeviceSetup> setups;
            for (const auto& name : names.outputs)
                setups.push_back({backend, names.separateInputsAndOutputs ? std::string() : name, name});
            if (names.separateInputsAndOutputs)
                for (const auto& name : names.inputs)
                    setups.push_back({backend, name, std::string()});
            std::atomic<int> pending{0};
            const auto t0 = Clock::now();
            for (const auto& setup : setups)
            {
                ++pending;
                const auto id = engine->probeAsync(setup,
                                                   [&, setup](const DeviceProbeResult& result)
                                                   {
                                                       std::cout << "    " << backend << " | in '" << setup.inputDevice
                                                                 << "' out '" << setup.outputDevice << "' estado "
                                                                 << static_cast<int>(result.status) << " "
                                                                 << result.description.inputNames.size() << "/"
                                                                 << result.description.outputNames.size() << " can. "
                                                                 << result.elapsedMs << " ms "
                                                                 << result.description.error << "\n";
                                                       --pending;
                                                   });
                if (id == 0)
                    --pending;
            }
            while (pending > 0)
            {
                runtime.runFor(5);
                engine->pumpProbes();
            }
            std::cout << "  " << backend << ": " << setups.size() << " sondas en " << msSince(t0) << " ms\n";
            total += static_cast<int>(setups.size());
        }
    }
    if (!o.destroy)
        (void)engine.release();
    return total;
}

Options parse(int argc, char** argv)
{
    Options o;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a.rfind("--mode=", 0) == 0)
            o.mode = a.substr(7);
        else if (a.rfind("--repeat=", 0) == 0)
            o.repeat = std::max(1, std::stoi(a.substr(9)));
        else if (a == "--destroy")
            o.destroy = true;
        else if (a.rfind("--backends=", 0) == 0)
        {
            std::stringstream in(a.substr(11));
            std::string item;
            while (std::getline(in, item, ','))
                if (!item.empty())
                    o.backends.push_back(item);
        }
    }
    return o;
}
} // namespace

int main(int argc, char** argv)
{
    const auto o = parse(argc, argv);
    const auto t0 = Clock::now();
    audio_detail::ScopedJuceRuntime runtime; // MessageManager en main (OLE/COM STA en Windows), como la app
    int total = 0;
    if (o.mode == "main")
        total = runMain(o);
    else if (o.mode == "probe")
        total = runProbe(o, runtime);
    else
        total = runThread(o, runtime);
    std::cout << "total: " << total << " dispositivos, " << msSince(t0) << " ms, modo " << o.mode << std::endl;
    return 0;
}
