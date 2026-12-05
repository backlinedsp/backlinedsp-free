#pragma once

// WS-022: motores de audio simulados para tests sin hardware. MinimalAudioEngine implementa sólo lo de WS-010 (como un
// AudioEngine escrito antes de WS-022: comprueba que las implementaciones por defecto bastan). FakeAudioEngine añade
// listDeviceNames/describeDevice/probeAsync: las sondas se entregan en el pumpProbes() siguiente al que las vio, para
// que el motor tenga que responder más tarde de verdad.

#include "backlinedsp/audio/AudioEngine.h"

#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace backlinedsp::testing
{
class NullMeters final : public MeterSource
{
public:
    std::size_t meterCount() const override
    {
        return 0;
    }
    std::size_t readMeters(std::span<MeterReading>) override
    {
        return 0;
    }
};

/// Dos backends: "Windows Audio" (entradas y salidas separadas) y "ASIO" (dúplex).
class MinimalAudioEngine : public AudioEngine
{
public:
    std::vector<std::string> listBackends() override
    {
        return {"Windows Audio", "ASIO"};
    }
    std::vector<AudioDeviceInfo> listDevices(std::string_view backend) override
    {
        if (backend == "Windows Audio")
            return {{"Windows Audio", "Speakers", {}, {"L", "R"}, {48000.0}, {480}, 48000.0, 480},
                    {"Windows Audio", "Mic", {"Mic 1"}, {}, {48000.0}, {480}, 48000.0, 480}};
        if (backend == "ASIO")
            return {{"ASIO", "Volt", {"In 1", "In 2"}, {"Out 1", "Out 2"}, {44100.0, 48000.0}, {64}, 48000.0, 64}};
        return {};
    }
    OpenResult open(const AudioDeviceSetup&) override
    {
        OpenResult r;
        r.error = "simulado";
        return r;
    }
    void close() override
    {
    }
    void setRenderer(AudioRenderer*) override
    {
    }
    AudioEngineStatus status() const override
    {
        return {};
    }
    void resetCounters() override
    {
    }
    void setListener(AudioEngineListener*) override
    {
    }
    MeterSource& physicalMeters() override
    {
        return meters_;
    }
    bool hasControlPanel() const override
    {
        return false;
    }
    void showControlPanel() override
    {
    }

private:
    NullMeters meters_;
};

class FakeAudioEngine final : public MinimalAudioEngine
{
public:
    AudioBackendDevices listDeviceNames(std::string_view backend) override
    {
        ++nameCalls;
        AudioBackendDevices n;
        if (backend == "Windows Audio")
        {
            n.backend = "Windows Audio";
            n.separateInputsAndOutputs = true;
            n.inputs = {"Mic"};
            n.outputs = {"Speakers"};
            n.defaultInput = "Mic";
            n.defaultOutput = "Speakers";
        }
        else if (backend == "ASIO")
        {
            n.backend = "ASIO";
            n.inputs = {"Volt"};
            n.outputs = {"Volt"};
        }
        return n;
    }

    AudioDeviceDescription describeDevice(const AudioDeviceSetup& setup) override
    {
        ++describes;
        AudioDeviceDescription d;
        d.backend = setup.backend;
        d.inputDevice = setup.inputDevice;
        d.outputDevice = setup.outputDevice;
        if (setup.outputDevice == "Broken" || setup.inputDevice == "Broken")
        {
            d.error = "el driver no se inicializa (simulado)";
            return d;
        }
        for (const auto& info : listDevices(setup.backend))
        {
            if (!setup.inputDevice.empty() && info.name == setup.inputDevice)
                d.inputNames = info.inputNames;
            if (!setup.outputDevice.empty() && info.name == setup.outputDevice)
                d.outputNames = info.outputNames;
            if (info.name == setup.inputDevice || info.name == setup.outputDevice)
            {
                d.sampleRates = info.sampleRates;
                d.bufferSizes = info.bufferSizes;
                d.defaultSampleRate = info.defaultSampleRate;
                d.defaultBufferSize = info.defaultBufferSize;
            }
        }
        d.method = setup.backend == "ASIO" ? DescribeMethod::DriverQuery : DescribeMethod::DeviceObject;
        d.defaultInputChannels = d.inputNames.empty() ? std::vector<int>{} : std::vector<int>{1};
        d.defaultOutputChannels = d.outputNames.size() >= 2 ? std::vector<int>{1, 2} : std::vector<int>{};
        if (setup.outputDevice == "Gone")
        {
            d.outputDevice = "Speakers";
            d.outputNames = {"L", "R"};
            d.warnings.push_back("no existe la salida 'Gone' en esta máquina: se usa la del sistema ('Speakers')");
        }
        return d;
    }

    ProbeId probeAsync(const AudioDeviceSetup& setup, DeviceProbeCallback callback) override
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        const auto id = nextId_++;
        pending_[id] = {setup, std::move(callback), 0};
        ++probesStarted;
        return id;
    }

    bool cancelProbe(ProbeId id) override
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        return pending_.erase(id) > 0;
    }

    std::size_t pumpProbes() override
    {
        std::vector<std::pair<DeviceProbeCallback, DeviceProbeResult>> ready;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            for (auto it = pending_.begin(); it != pending_.end();)
            {
                if (it->second.pumps++ == 0) // se entrega en la siguiente vuelta, nunca dentro de la llamada
                {
                    ++it;
                    continue;
                }
                DeviceProbeResult r;
                r.id = it->first;
                if (it->second.setup.outputDevice == "Hang")
                {
                    r.status = ProbeStatus::TimedOut;
                    r.description.backend = it->second.setup.backend;
                    r.description.error = "el dispositivo no respondió en " + std::to_string(kProbeTimeoutMs) + " ms";
                }
                else
                {
                    r.description = describeDevice(it->second.setup);
                    r.status = r.description.error.empty() ? ProbeStatus::Ok : ProbeStatus::Failed;
                }
                ready.emplace_back(std::move(it->second.callback), std::move(r));
                it = pending_.erase(it);
            }
        }
        for (auto& [callback, result] : ready)
            callback(result);
        return ready.size();
    }

    std::atomic<int> nameCalls{0};
    std::atomic<int> describes{0};
    std::atomic<int> probesStarted{0};

private:
    struct Pending
    {
        AudioDeviceSetup setup;
        DeviceProbeCallback callback;
        int pumps = 0;
    };
    std::mutex mutex_;
    std::map<ProbeId, Pending> pending_;
    ProbeId nextId_ = 1;
};
} // namespace backlinedsp::testing
