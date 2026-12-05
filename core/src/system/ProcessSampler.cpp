// WS-159 (fase a): muestreador de procesos del sistema. Ver ProcessSampler.h.

#include "system/ProcessSampler.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_map>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace backlinedsp::procmon
{
namespace
{
double clampPercent(double value)
{
    return std::clamp(value, 0.0, 100.0);
}

double round1(double value)
{
    return std::round(value * 10.0) / 10.0;
}

bool startsWithNoCase(const std::string& text, const char* prefix)
{
    for (std::size_t i = 0; prefix[i] != '\0'; ++i)
        if (i >= text.size() ||
            std::tolower(static_cast<unsigned char>(text[i])) != std::tolower(static_cast<unsigned char>(prefix[i])))
            return false;
    return true;
}

void lowerThreadPriority()
{
#if defined(_WIN32)
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST); // sólo este hilo, nunca otro proceso
#endif
}
} // namespace

ProcessSnapshot computeSnapshot(const RawSample& previous, const RawSample& current)
{
    ProcessSnapshot out;
    out.supported = true;
    const auto totalNow = current.totalTicks;
    const auto totalBefore = previous.totalTicks;
    if (totalNow <= totalBefore) // sin avance del reloj de CPU no hay base para el porcentaje
        return out;
    const double deltaTotal = static_cast<double>(totalNow - totalBefore);
    const double deltaIdle =
        current.idleTicks >= previous.idleTicks ? static_cast<double>(current.idleTicks - previous.idleTicks) : 0.0;
    out.cpuTotalPercent = clampPercent(100.0 * (deltaTotal - deltaIdle) / deltaTotal);

    std::unordered_map<std::uint32_t, const RawProcess*> before;
    before.reserve(previous.processes.size());
    for (const auto& p : previous.processes)
        before.emplace(p.pid, &p);

    out.warmingUp = false;
    out.processes.reserve(current.processes.size());
    for (const auto& p : current.processes)
    {
        ProcessInfo info;
        info.name = p.name;
        info.pid = p.pid;
        info.memoryMb = static_cast<double>(p.workingSetBytes) / (1024.0 * 1024.0);
        info.self = p.pid == current.selfPid || startsWithNoCase(p.name, "workstage") ||
                    startsWithNoCase(p.name, "backlinedsp");
        const auto it = before.find(p.pid);
        // Mismo pid, nombre y hora de creación: el mismo proceso; si no, un pid reutilizado cuenta 0 en esta muestra.
        if (it != before.end() && it->second->name == p.name && it->second->createTime == p.createTime &&
            p.cpuTicks >= it->second->cpuTicks)
            info.cpuPercent = clampPercent(100.0 * static_cast<double>(p.cpuTicks - it->second->cpuTicks) / deltaTotal);
        out.processes.push_back(std::move(info));
    }
    std::sort(out.processes.begin(), out.processes.end(),
              [](const ProcessInfo& a, const ProcessInfo& b)
              {
                  if (a.cpuPercent != b.cpuPercent)
                      return a.cpuPercent > b.cpuPercent;
                  if (a.memoryMb != b.memoryMb)
                      return a.memoryMb > b.memoryMb;
                  return a.pid < b.pid;
              });
    return out;
}

ProcessSampler::ProcessSampler(std::unique_ptr<ProcessSource> source, ProcessSamplerOptions options)
    : source_(std::move(source)), options_(std::move(options))
{
    latest_.supported = source_ && source_->supported();
    latest_.warmingUp = latest_.supported;
    latest_.intervalMs = static_cast<int>(options_.interval.count());
}

ProcessSampler::~ProcessSampler()
{
    stop();
}

void ProcessSampler::stop()
{
    {
        const std::lock_guard lock(mutex_);
        quit_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable())
        thread_.join();
}

void ProcessSampler::startLocked()
{
    if (thread_.joinable())
        thread_.join();       // el hilo anterior ya decidió pararse (running_ == false): sólo falta recogerlo
    latest_.warmingUp = true; // la muestra de antes de la parada ya no vale
    latest_.processes.clear();
    running_ = true;
    thread_ = std::thread([this] { threadMain(); });
}

ProcessSnapshot ProcessSampler::request(std::size_t top, ProcessSort sort)
{
    const std::lock_guard lock(mutex_);
    lastRequest_ = std::chrono::steady_clock::now();
    if (latest_.supported && !running_ && !quit_)
        startLocked();
    ProcessSnapshot out;
    out.supported = latest_.supported;
    out.warmingUp = latest_.warmingUp;
    out.sampledAtMs = latest_.sampledAtMs;
    out.wallTimeMs = latest_.wallTimeMs;
    out.intervalMs = latest_.intervalMs;
    out.cpuTotalPercent = latest_.cpuTotalPercent;
    const auto count = std::min(top, latest_.processes.size());
    if (sort == ProcessSort::Cpu) // la lista ya está ordenada por CPU
        out.processes.assign(latest_.processes.begin(), latest_.processes.begin() + static_cast<std::ptrdiff_t>(count));
    else // por memoria: se ordenan índices (barato) y se copian sólo los `top` primeros
    {
        std::vector<std::size_t> order(latest_.processes.size());
        for (std::size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        const auto& all = latest_.processes;
        std::partial_sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(count), order.end(),
                          [&all](std::size_t a, std::size_t b)
                          {
                              if (all[a].memoryMb != all[b].memoryMb)
                                  return all[a].memoryMb > all[b].memoryMb;
                              return a < b; // empate: el orden por CPU
                          });
        for (std::size_t i = 0; i < count; ++i)
            out.processes.push_back(all[order[i]]);
    }
    return out;
}

std::vector<std::pair<std::string, double>> ProcessSampler::peekTop(std::size_t count) const
{
    std::vector<std::pair<std::string, double>> out;
    const std::lock_guard lock(mutex_);
    if (!running_ || latest_.warmingUp)
        return out;
    const auto n = std::min(count, latest_.processes.size());
    for (std::size_t i = 0; i < n; ++i)
        out.emplace_back(latest_.processes[i].name, round1(latest_.processes[i].cpuPercent));
    return out;
}

bool ProcessSampler::running() const
{
    const std::lock_guard lock(mutex_);
    return running_;
}

std::uint64_t ProcessSampler::sampleCount() const
{
    const std::lock_guard lock(mutex_);
    return samples_;
}

std::uint64_t ProcessSampler::lastReadMicros() const
{
    const std::lock_guard lock(mutex_);
    return lastReadMicros_;
}

void ProcessSampler::threadMain()
{
    if (options_.lowPriority)
        lowerThreadPriority();
    RawSample previous;
    bool havePrevious = false;
    std::unique_lock lock(mutex_);
    while (!quit_)
    {
        if (std::chrono::steady_clock::now() - lastRequest_ >= options_.idleStop)
        {
            running_ = false; // nadie lo pide: el hilo termina y el coste vuelve a cero
            return;
        }
        lock.unlock(); // la lectura del sistema va sin candado: main nunca espera por ella
        RawSample current;
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = source_->read(current);
        const auto micros =
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
        ProcessSnapshot computed;
        const bool haveComputed = ok && havePrevious;
        if (haveComputed)
            computed = computeSnapshot(previous, current);
        lock.lock();
        if (ok)
        {
            ++samples_;
            lastReadMicros_ = static_cast<std::uint64_t>(micros);
            if (haveComputed && !computed.warmingUp)
            {
                computed.intervalMs = latest_.intervalMs;
                computed.sampledAtMs =
                    options_.clockMs ? options_.clockMs()
                                     : static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                                      std::chrono::steady_clock::now() - created_)
                                                                      .count());
                computed.wallTimeMs = options_.wallClockMs ? options_.wallClockMs()
                                                           : std::chrono::duration_cast<std::chrono::milliseconds>(
                                                                 std::chrono::system_clock::now().time_since_epoch())
                                                                 .count();
                latest_ = std::move(computed);
            }
            previous = std::move(current);
            havePrevious = true;
        }
        wake_.wait_for(lock, options_.interval, [this] { return quit_; });
    }
    running_ = false;
}

namespace
{
std::function<std::unique_ptr<ProcessSource>()>& sourceOverride()
{
    static std::function<std::unique_ptr<ProcessSource>()> factory;
    return factory;
}
} // namespace

void setSystemProcessSourceForTests(std::function<std::unique_ptr<ProcessSource>()> factory)
{
    sourceOverride() = std::move(factory);
}

std::unique_ptr<ProcessSource> createSystemProcessSource()
{
    return sourceOverride() ? sourceOverride()() : createPlatformProcessSource();
}

nlohmann::json processSnapshotJson(const ProcessSnapshot& snapshot)
{
    using json = nlohmann::json;
    json list = json::array();
    for (const auto& p : snapshot.processes)
        list.push_back(json{{"name", p.name},
                            {"pid", p.pid},
                            {"cpuPercent", round1(p.cpuPercent)},
                            {"memoryMb", round1(p.memoryMb)},
                            {"self", p.self}});
    json j = {{"supported", snapshot.supported}, {"warmingUp", snapshot.warmingUp}};
    j["intervalMs"] = snapshot.intervalMs;
    if (snapshot.supported && !snapshot.warmingUp)
    {
        j["sampledAtMs"] = snapshot.sampledAtMs;
        j["wallTimeMs"] = snapshot.wallTimeMs;
        j["cpuTotalPercent"] = round1(snapshot.cpuTotalPercent);
    }
    else
    {
        j["sampledAtMs"] = nullptr;
        j["wallTimeMs"] = nullptr;
        j["cpuTotalPercent"] = nullptr;
    }
    j["processes"] = std::move(list);
    return j;
}

} // namespace backlinedsp::procmon
