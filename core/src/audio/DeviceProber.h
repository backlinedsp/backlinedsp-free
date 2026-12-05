#pragma once

// Sondas asíncronas de dispositivo (WS-022), sin JUCE. Un único hilo de dispositivos ejecuta las descripciones en orden
// (en Windows con COM STA y bombeando mensajes, como piden los drivers ASIO); el que pide nunca espera. Los resultados
// se entregan sólo dentro de deliver(), que llama el dueño desde main: así el callback llega siempre a main, con o sin
// bucle de mensajes de JUCE (el motor de los tests se bombea a mano). Una sonda vence cuando lleva `timeoutMs` dentro
// del driver: el callback recibe TimedOut y el resultado tardío se descarta. Las que esperan en cola no vencen por
// esperar a sondas sanas; sólo si el hilo está atascado en un driver colgado, a los `timeoutMs` de pedirlas. No es API
// pública.

#include "backlinedsp/audio/AudioEngine.h"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace backlinedsp::audio_detail
{
/// @thread main salvo lo indicado @owner el motor @blocking ver métodos
class DeviceProber
{
public:
    /// Describe un par en el hilo de dispositivos. Puede bloquear lo que tarde el driver.
    using DescribeFn = std::function<AudioDeviceDescription(const AudioDeviceSetup&)>;

    /// `comApartment`: inicializar COM STA en el hilo (Windows; los tests sin drivers lo desactivan).
    /// @thread main @owner toma `describe` @blocking no (el hilo arranca con la primera sonda)
    DeviceProber(DescribeFn describe, int timeoutMs, bool comApartment = true);

    /// Cancela lo pendiente (sin callbacks) y espera a que el hilo termine la descripción en curso: un driver colgado
    /// cuelga aquí, nunca deja una descripción corriendo sobre un motor destruido.
    /// @thread main @owner sin transferencia @blocking sí (la descripción en curso)
    ~DeviceProber();

    DeviceProber(const DeviceProber&) = delete;
    DeviceProber& operator=(const DeviceProber&) = delete;

    /// Encola la sonda y vuelve de inmediato. @thread main @owner toma `callback` @blocking no
    ProbeId start(const AudioDeviceSetup& setup, DeviceProbeCallback callback);

    /// true si estaba pendiente (su callback ya no se llamará). @thread main @owner sin transferencia @blocking no
    bool cancel(ProbeId id);

    /// Llama a los callbacks de las sondas terminadas y de las vencidas; devuelve cuántos.
    /// @thread main @owner sin transferencia @blocking no (sólo los callbacks)
    std::size_t deliver();

    /// Sondas aún sin entregar. @thread any @owner sin transferencia @blocking no
    std::size_t pending() const;

    /// Resultados que llegaron después de vencer y se descartaron (diagnóstico). @thread any @blocking no @owner valor
    std::size_t lateResultsDropped() const;

private:
    using Clock = std::chrono::steady_clock;

    enum class JobState
    {
        Queued,
        Running,
        Done
    };

    struct Job
    {
        AudioDeviceSetup setup;
        DeviceProbeCallback callback;
        Clock::time_point started; ///< cuando se pidió
        JobState state = JobState::Queued;
        AudioDeviceDescription result;
    };

    void ensureWorker();
    void workerLoop();
    void wakeWorker();
    bool waitForWork(std::unique_lock<std::mutex>& lock);

    DescribeFn describe_;
    int timeoutMs_;
    bool comApartment_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::map<ProbeId, Job> jobs_;
    ProbeId nextId_ = 1;
    bool quit_ = false;
    bool running_ = false;           ///< el hilo está dentro de describe_
    Clock::time_point runningSince_; ///< desde cuándo
    std::size_t lateDropped_ = 0;
    void* wakeEvent_ = nullptr; ///< HANDLE de Windows: el hilo espera con MsgWaitForMultipleObjects
    std::thread worker_;
};
} // namespace backlinedsp::audio_detail
