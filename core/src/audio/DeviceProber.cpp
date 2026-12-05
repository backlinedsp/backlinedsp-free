// Sondas asíncronas de dispositivo (WS-022). Ver DeviceProber.h.

#include "audio/DeviceProber.h"

#include <exception>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <objbase.h>
#endif

namespace backlinedsp::audio_detail
{
namespace
{
double msBetween(std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b)
{
    return std::chrono::duration<double, std::milli>(b - a).count();
}

#ifdef _WIN32
/// COM STA para el hilo de dispositivos: los drivers ASIO no se crean en un apartamento multihilo.
struct ScopedSta
{
    explicit ScopedSta(bool enabled) : hr(enabled ? CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED) : E_FAIL)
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
    explicit ScopedSta(bool)
    {
    }
};
#endif
} // namespace

DeviceProber::DeviceProber(DescribeFn describe, int timeoutMs, bool comApartment)
    : describe_(std::move(describe)), timeoutMs_(timeoutMs), comApartment_(comApartment)
{
#ifdef _WIN32
    wakeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
#endif
}

DeviceProber::~DeviceProber()
{
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        quit_ = true;
        jobs_.clear(); // sin callbacks: quien destruye el motor ya no los espera
    }
    wakeWorker();
    if (worker_.joinable())
        worker_.join();
#ifdef _WIN32
    if (wakeEvent_ != nullptr)
        CloseHandle(static_cast<HANDLE>(wakeEvent_));
#endif
}

void DeviceProber::ensureWorker()
{
    if (!worker_.joinable())
        worker_ = std::thread([this] { workerLoop(); });
}

void DeviceProber::wakeWorker()
{
    wake_.notify_all();
#ifdef _WIN32
    if (wakeEvent_ != nullptr)
        SetEvent(static_cast<HANDLE>(wakeEvent_));
#endif
}

ProbeId DeviceProber::start(const AudioDeviceSetup& setup, DeviceProbeCallback callback)
{
    ProbeId id = 0;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        id = nextId_++;
        Job job;
        job.setup = setup;
        job.callback = std::move(callback);
        job.started = Clock::now();
        jobs_.emplace(id, std::move(job));
        ensureWorker();
    }
    wakeWorker();
    return id;
}

bool DeviceProber::cancel(ProbeId id)
{
    const std::lock_guard<std::mutex> lock(mutex_);
    return jobs_.erase(id) > 0; // si estaba en curso, el hilo descarta el resultado al volver
}

std::size_t DeviceProber::deliver()
{
    std::vector<std::pair<DeviceProbeCallback, DeviceProbeResult>> ready;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        const auto now = Clock::now();
        const auto limit = std::chrono::milliseconds(timeoutMs_);
        // El plazo cuenta dentro del driver: una cola de sondas sanas (p. ej. `detail` con varios dispositivos de
        // WASAPI exclusivo, ~1,3 s cada uno) no vence. Si el hilo lleva más del plazo en la misma descripción, está
        // atascado: vence la que corre y, con ella, las que esperan desde hace más del plazo.
        const bool stuck = running_ && now - runningSince_ >= limit;
        for (auto it = jobs_.begin(); it != jobs_.end();)
        {
            auto& job = it->second;
            const bool done = job.state == JobState::Done;
            const bool expired = job.state == JobState::Running  ? stuck
                                 : job.state == JobState::Queued ? stuck && now - job.started >= limit
                                                                 : false;
            if (!done && !expired)
            {
                ++it;
                continue;
            }
            DeviceProbeResult result;
            result.id = it->first;
            result.elapsedMs = msBetween(job.started, now);
            if (done)
            {
                result.description = std::move(job.result);
                result.status = result.description.error.empty() ? ProbeStatus::Ok : ProbeStatus::Failed;
            }
            else
            {
                result.status = ProbeStatus::TimedOut;
                result.description.backend = job.setup.backend;
                result.description.inputDevice = job.setup.inputDevice;
                result.description.outputDevice = job.setup.outputDevice;
                result.description.error =
                    job.state == JobState::Running
                        ? "el dispositivo no respondió en " + std::to_string(timeoutMs_) + " ms"
                        : "el hilo de dispositivos sigue esperando a otro driver que no responde (" +
                              std::to_string(timeoutMs_) + " ms)";
            }
            ready.emplace_back(std::move(job.callback), std::move(result));
            it = jobs_.erase(it);
        }
    }
    for (auto& [callback, result] : ready)
        if (callback)
            callback(result);
    return ready.size();
}

std::size_t DeviceProber::pending() const
{
    const std::lock_guard<std::mutex> lock(mutex_);
    return jobs_.size();
}

std::size_t DeviceProber::lateResultsDropped() const
{
    const std::lock_guard<std::mutex> lock(mutex_);
    return lateDropped_;
}

bool DeviceProber::waitForWork(std::unique_lock<std::mutex>& lock)
{
#ifdef _WIN32
    // Hilo STA: mientras espera, despacha los mensajes de las ventanas que creen los drivers.
    lock.unlock();
    const auto handle = static_cast<HANDLE>(wakeEvent_);
    MsgWaitForMultipleObjectsEx(1, &handle, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    lock.lock();
#else
    wake_.wait(lock);
#endif
    return !quit_;
}

void DeviceProber::workerLoop()
{
    ScopedSta com(comApartment_);
    std::unique_lock<std::mutex> lock(mutex_);
    while (!quit_)
    {
        // La más antigua en cola (las vencidas ya las sacó deliver()).
        ProbeId id = 0;
        for (auto& [jobId, job] : jobs_)
            if (job.state == JobState::Queued)
            {
                id = jobId;
                break;
            }
        if (id == 0)
        {
            waitForWork(lock);
            continue;
        }
        auto& job = jobs_.at(id);
        job.state = JobState::Running;
        running_ = true;
        runningSince_ = Clock::now();
        const auto setup = job.setup;
        lock.unlock();

        AudioDeviceDescription result;
        try
        {
            result = describe_(setup);
        }
        catch (const std::exception& e)
        {
            result.error = std::string("error al describir el dispositivo: ") + e.what();
        }
        catch (...)
        {
            result.error = "error desconocido al describir el dispositivo";
        }

        lock.lock();
        running_ = false;
        const auto it = jobs_.find(id);
        if (it == jobs_.end())
            ++lateDropped_; // cancelada o vencida y ya entregada como TimedOut
        else
        {
            it->second.result = std::move(result);
            it->second.state = JobState::Done;
        }
    }
}
} // namespace backlinedsp::audio_detail
