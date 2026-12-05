#pragma once

// WS-034: enumerador falso para las pruebas de la pantalla I/O. No toca ningun dispositivo. Desde la entrega (b) imita
// la API de WS-022: nombres de entradas y salidas por tipo (WASAPI separa, ASIO no) y describe() por par.

#include "backlinedsp/ui/rack/IoLogic.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace io_test
{
using namespace backlinedsp;
using namespace backlinedsp::ui;

/// Puerta que bloquea al enumerador hasta que la prueba la abre.
struct Gate
{
    std::mutex m;
    std::condition_variable cv;
    bool open = false;
    void release()
    {
        {
            const std::lock_guard<std::mutex> lock(m);
            open = true;
        }
        cv.notify_all();
    }
    void wait()
    {
        std::unique_lock<std::mutex> lock(m);
        cv.wait(lock, [this] { return open; });
    }
    /// WS-222: espera con tope; false si venció sin abrirse (quien llama debe hacer FALLAR la prueba, no colgarla).
    bool waitFor(std::chrono::milliseconds timeout)
    {
        std::unique_lock<std::mutex> lock(m);
        return cv.wait_for(lock, timeout, [this] { return open; });
    }
};

struct FakeState
{
    std::shared_ptr<Gate> gate;         ///< si existe, listDeviceNames("Windows Audio") espera a la puerta
    std::shared_ptr<Gate> describeGate; ///< si existe, describe() espera a la puerta
    int sleepMs = 0;                    ///< retardo por tipo
    int describeSleepMs = 0;            ///< retardo por descripcion
    bool throwOnList = false;
    std::thread::id factoryThread; ///< hilo que creo el enumerador
    std::atomic<int> listCalls{0};
    std::atomic<int> describeCalls{0};
    std::mutex mutex;
    std::vector<AudioDeviceSetup> described; ///< lo pedido a describe(), en orden
};

inline constexpr const char* kVolt = "Universal Audio Volt 276";
inline constexpr const char* kUnplugged = "Interfaz desenchufada";

class FakeLister final : public IDeviceLister
{
public:
    explicit FakeLister(std::shared_ptr<FakeState> state) : state_(std::move(state))
    {
        state_->factoryThread = std::this_thread::get_id();
    }
    std::vector<std::string> listBackends() override
    {
        return {"ASIO", "Windows Audio"};
    }
    AudioBackendDevices listDeviceNames(std::string_view backend) override
    {
        ++state_->listCalls;
        if (state_->throwOnList)
            throw std::runtime_error("fallo simulado");
        if (state_->sleepMs > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(state_->sleepMs));
        if (state_->gate && backend == "Windows Audio")
            state_->gate->wait();
        AudioBackendDevices n;
        n.backend = std::string(backend);
        if (backend == "ASIO")
        {
            n.inputs = {kVolt, kUnplugged};
            n.outputs = {kVolt, kUnplugged};
        }
        else
        {
            n.separateInputsAndOutputs = true;
            n.inputs = {"Microfono", "Linea", "Sin datos"};
            n.outputs = {"Altavoces", "Auriculares"};
            n.defaultInput = "Microfono";
            n.defaultOutput = "Altavoces";
        }
        return n;
    }
    AudioDeviceDescription describe(const AudioDeviceSetup& setup) override
    {
        ++state_->describeCalls;
        {
            const std::lock_guard<std::mutex> lock(state_->mutex);
            state_->described.push_back(setup);
        }
        if (state_->describeSleepMs > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(state_->describeSleepMs));
        // WS-222: con tope. Si la puerta no se abre en 10 s (p. ej. la prueba nunca llega a soltarla porque la
        // petición dejó de ser asíncrona) la descripción sale con error y la prueba FALLA en vez de colgarse.
        if (state_->describeGate && !state_->describeGate->waitFor(std::chrono::seconds(10)))
        {
            AudioDeviceDescription timedOut;
            timedOut.backend = setup.backend;
            timedOut.error = "WS-222: la puerta de describe() no se abrio en 10 s";
            return timedOut;
        }
        AudioDeviceDescription d;
        d.backend = setup.backend;
        d.inputDevice = setup.inputDevice;
        d.outputDevice = setup.outputDevice;
        if (setup.inputDevice == kUnplugged || setup.outputDevice == kUnplugged)
        {
            d.error = "No device is connected to the PC.";
            return d;
        }
        if (setup.inputDevice == "Sin datos" || setup.outputDevice == "Sin datos")
            return d; // el driver contesta, pero sin canales ni tasas
        const auto channels = [](const std::string& device, const char* prefix)
        {
            std::vector<std::string> names;
            if (device.empty())
                return names;
            const int n = 2;
            for (int i = 1; i <= n; ++i)
                names.push_back(std::string(prefix) + " " + std::to_string(i));
            return names;
        };
        d.inputNames = channels(setup.inputDevice, "In");
        d.outputNames = channels(setup.outputDevice, "Out");
        if (d.inputNames.empty() && d.outputNames.empty())
            return d; // sin canales ni tasas: el motor lo rechaza
        d.sampleRates = {44100.0, 48000.0, 96000.0};
        d.bufferSizes = {64, 128, 256};
        d.defaultSampleRate = 48000.0;
        d.defaultBufferSize = 128;
        d.method = setup.backend == "ASIO" ? DescribeMethod::DriverQuery : DescribeMethod::DeviceObject;
        d.defaultInputChannels = d.inputNames.empty() ? std::vector<int>{} : std::vector<int>{1, 2};
        d.defaultOutputChannels = d.outputNames.empty() ? std::vector<int>{} : std::vector<int>{1, 2};
        if (setup.outputDevice == "Ausente")
        {
            d.outputDevice = "Altavoces";
            d.warnings.push_back("no existe la salida 'Ausente' en esta maquina: se usa 'Altavoces'");
        }
        return d;
    }

private:
    std::shared_ptr<FakeState> state_;
};

inline std::shared_ptr<DeviceScanner> makeScanner(const std::shared_ptr<FakeState>& state)
{
    return std::make_shared<DeviceScanner>([state]() -> std::unique_ptr<IDeviceLister>
                                           { return std::make_unique<FakeLister>(state); });
}

template <typename Pred> bool waitFor(Pred pred, int timeoutMs = 5000)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < end)
    {
        if (pred())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return pred();
}
} // namespace io_test
