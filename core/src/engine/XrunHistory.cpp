// WS-153: historial de cortes de audio y registro en disco. Ver XrunHistory.h.

#include "engine/XrunHistory.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <system_error>

namespace backlinedsp
{
namespace
{
using json = nlohmann::json;
namespace fs = std::filesystem;

double rounded3(double value)
{
    return std::round(value * 1000.0) / 1000.0;
}

bool localAndUtc(std::time_t t, std::tm& local, std::tm& utc)
{
#if defined(_WIN32)
    return localtime_s(&local, &t) == 0 && gmtime_s(&utc, &t) == 0;
#else
    return localtime_r(&t, &local) != nullptr && gmtime_r(&t, &utc) != nullptr;
#endif
}

std::string formatMs(double ms)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.3f", ms);
    return text;
}
} // namespace

const char* toString(XrunEntryKind kind) noexcept
{
    switch (kind)
    {
    case XrunEntryKind::Cut:
        return "cut";
    case XrunEntryKind::Reset:
        return "reset";
    case XrunEntryKind::DeviceOpened:
        return "deviceOpened";
    case XrunEntryKind::DeviceLost:
        return "deviceLost";
    case XrunEntryKind::DeviceRestored:
        return "deviceRestored";
    }
    return "cut";
}

const char* toString(XrunKind kind) noexcept
{
    switch (kind)
    {
    case XrunKind::Overload:
        return "overload";
    case XrunKind::Late:
        return "late";
    case XrunKind::Driver:
        return "driver";
    case XrunKind::Startup:
        return "startup";
    case XrunKind::Interruption:
        return "interruption";
    }
    return "overload";
}

const char* toString(XrunSource source) noexcept
{
    switch (source)
    {
    case XrunSource::Callback:
        return "callback";
    case XrunSource::Gap:
        return "gap";
    case XrunSource::Driver:
        return "driver";
    }
    return "callback";
}

// --- XrunHistory -------------------------------------------------------------------------------------------------

XrunHistory::XrunHistory(std::size_t capacity) : slots_(std::max<std::size_t>(1, capacity))
{
    for (auto& slot : slots_)
    {
        slot.backend.reserve(kXrunEntryTextReserve);
        slot.device.reserve(kXrunEntryTextReserve);
        slot.reason.reserve(kXrunEntryTextReserve);
        slot.reasonCause.reserve(kXrunCauseReserve);
    }
}

std::uint64_t XrunHistory::add(const XrunEntry& entry)
{
    std::size_t index = 0;
    if (count_ < slots_.size())
        index = (head_ + count_++) % slots_.size();
    else
    {
        index = head_; // lleno: sustituye a la más antigua
        head_ = (head_ + 1) % slots_.size();
    }
    auto& slot = slots_[index];
    slot.seq = nextSeq_++;
    slot.kind = entry.kind;
    slot.atMs = entry.atMs;
    slot.wallTimeMs = entry.wallTimeMs;
    slot.cut = entry.cut;
    slot.backend.assign(entry.backend); // assign reutiliza la reserva: sin asignar si cabe
    slot.device.assign(entry.device);
    slot.sampleRate = entry.sampleRate;
    slot.bufferSize = entry.bufferSize;
    slot.reason.assign(entry.reason);
    slot.reasonCause.assign(entry.reasonCause);
    slot.topProcesses = entry.topProcesses; // WS-159: 3 pares como mucho, sólo en cortes con el monitor activo
    return slot.seq;
}

XrunHistory::Slice XrunHistory::since(std::uint64_t sinceSeq) const
{
    Slice slice;
    slice.lastSeq = lastSeq();
    const std::uint64_t firstKept = count_ == 0 ? nextSeq_ : at(0).seq;
    if (firstKept > sinceSeq + 1)
        slice.dropped = firstKept - (sinceSeq + 1);
    for (std::size_t i = 0; i < count_; ++i)
        if (at(i).seq > sinceSeq)
            slice.entries.push_back(at(i));
    return slice;
}

std::vector<XrunEntry> XrunHistory::latest(std::size_t count) const
{
    const auto n = std::min(count, count_);
    std::vector<XrunEntry> out;
    out.reserve(n);
    for (std::size_t i = count_ - n; i < count_; ++i)
        out.push_back(at(i));
    return out;
}

const XrunEntry* XrunHistory::lastCut() const noexcept
{
    for (std::size_t i = count_; i > 0; --i)
        if (at(i - 1).kind == XrunEntryKind::Cut)
            return &at(i - 1);
    return nullptr;
}

// --- Formato -----------------------------------------------------------------------------------------------------

std::string formatLocalWallTime(std::int64_t wallTimeMs)
{
    const auto seconds = static_cast<std::time_t>(wallTimeMs >= 0 ? wallTimeMs / 1000 : (wallTimeMs - 999) / 1000);
    const auto millis = static_cast<int>(wallTimeMs - static_cast<std::int64_t>(seconds) * 1000);
    std::tm local{};
    std::tm utc{};
    if (!localAndUtc(seconds, local, utc))
        return {};
    // Desfase con UTC: la hora UTC leída como local da t - desfase (mismo horario de verano que la local).
    utc.tm_isdst = local.tm_isdst;
    const auto offsetSeconds = static_cast<long>(std::difftime(seconds, std::mktime(&utc)));
    char date[32];
    if (std::strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%S", &local) == 0)
        return {};
    const long offsetMinutes = std::labs(offsetSeconds) / 60;
    char text[64];
    std::snprintf(text, sizeof(text), "%s.%03d%c%02ld:%02ld", date, millis, offsetSeconds < 0 ? '-' : '+',
                  offsetMinutes / 60, offsetMinutes % 60);
    return text;
}

json xrunEntryJson(const XrunEntry& entry, bool withProcesses)
{
    json j = {{"seq", entry.seq},
              {"type", toString(entry.kind)},
              {"atMs", entry.atMs},
              {"wallTimeMs", entry.wallTimeMs},
              {"wallTime", formatLocalWallTime(entry.wallTimeMs)}};
    switch (entry.kind)
    {
    case XrunEntryKind::Cut:
    {
        const auto& c = entry.cut;
        j["kind"] = toString(c.kind);
        j["source"] = toString(c.source);
        j["valueMs"] = rounded3(c.valueMs);
        j["periodMs"] = rounded3(c.periodMs);
        j["msSinceStreamStart"] = c.msSinceStreamStart >= 0.0 ? json(rounded3(c.msSinceStreamStart)) : json(nullptr);
        j["driverXruns"] = c.driverXruns;
        if (withProcesses && !entry.topProcesses.empty()) // WS-159
        {
            json top = json::array();
            for (const auto& [name, cpu] : entry.topProcesses)
                top.push_back(json{{"name", name}, {"cpuPercent", cpu}});
            j["topProcesses"] = std::move(top);
        }
        break;
    }
    case XrunEntryKind::Reset:
        j["reason"] = entry.reason;
        break;
    case XrunEntryKind::DeviceOpened:
        j["backend"] = entry.backend;
        j["device"] = entry.device;
        j["sampleRate"] = entry.sampleRate;
        j["bufferSize"] = entry.bufferSize;
        break;
    case XrunEntryKind::DeviceLost:
    case XrunEntryKind::DeviceRestored:
        j["backend"] = entry.backend;
        j["device"] = entry.device;
        j["reason"] = entry.reason.empty() ? json(nullptr) : json(entry.reason);
        // Fase 4: la misma causa que `lastError`; el cliente compone `engine.status.audio.lastError`.
        if (!entry.reasonCause.empty())
        {
            auto cause = json::parse(entry.reasonCause, nullptr, false);
            if (cause.is_object())
                j["reasonCause"] = std::move(cause);
        }
        break;
    }
    return j;
}

json xrunSinceJson(const XrunSince& since)
{
    return {{"atMs", since.atMs},
            {"wallTimeMs", since.wallTimeMs},
            {"wallTime", formatLocalWallTime(since.wallTimeMs)},
            {"reason", since.reason}};
}

std::string xrunLogLine(const XrunEntry& entry)
{
    std::string line = formatLocalWallTime(entry.wallTimeMs) + " #" + std::to_string(entry.seq) + " ";
    switch (entry.kind)
    {
    case XrunEntryKind::Cut:
    {
        const auto& c = entry.cut;
        line += std::string("corte ") + toString(c.kind) + " (" + toString(c.source) + ")";
        if (c.source != XrunSource::Driver)
            line += " " + formatMs(c.valueMs) + " ms con periodo " + formatMs(c.periodMs) + " ms";
        if (c.msSinceStreamStart >= 0.0)
            line += ", " + formatMs(c.msSinceStreamStart) + " ms tras arrancar el stream";
        if (c.driverXruns > 0)
            line += ", xruns del driver " + std::to_string(c.driverXruns);
        break;
    }
    case XrunEntryKind::Reset:
        line += "contador de cortes a cero (" + entry.reason + ")";
        break;
    case XrunEntryKind::DeviceOpened:
        line += "dispositivo abierto: " + entry.backend + " / " + entry.device + ", " +
                std::to_string(static_cast<int>(entry.sampleRate)) + " Hz, " + std::to_string(entry.bufferSize) +
                " muestras (contadores a cero)";
        break;
    case XrunEntryKind::DeviceLost:
        line += "dispositivo perdido: " + entry.backend + " / " + entry.device +
                (entry.reason.empty() ? std::string() : " (" + entry.reason + ")");
        break;
    case XrunEntryKind::DeviceRestored:
        line += "dispositivo recuperado: " + entry.backend + " / " + entry.device + " (contadores a cero)";
        break;
    }
    return line;
}

// --- XrunDiskLog -------------------------------------------------------------------------------------------------

XrunDiskLog::XrunDiskLog(fs::path directory, std::uintmax_t maxBytes, int keep)
    : directory_(std::move(directory)), maxBytes_(std::max<std::uintmax_t>(1024, maxBytes)), keep_(std::max(0, keep))
{
}

fs::path XrunDiskLog::file() const
{
    return directory_ / "audio-cuts.log";
}

XrunDiskLog::Room XrunDiskLog::makeRoom()
{
    std::error_code ec;
    const auto current = file();
    const auto size = fs::file_size(current, ec);
    if (ec || size < maxBytes_)
        return Room::Ok; // aún no existe, o cabe
    const auto rotated = [this](int n) { return directory_ / ("audio-cuts." + std::to_string(n) + ".log"); };
    if (keep_ == 0)
        fs::remove(current, ec);
    else
    {
        fs::remove(rotated(keep_), ec);
        for (int n = keep_ - 1; n >= 1; --n)
            if (fs::exists(rotated(n), ec))
                fs::rename(rotated(n), rotated(n + 1), ec);
        fs::rename(current, rotated(1), ec);
    }
    // ¿Se rotó? Si el actual ya no existe o quedó por debajo del tope, sí.
    std::error_code after;
    const auto remaining = fs::file_size(current, after);
    if (after || remaining < maxBytes_)
        return Room::Ok;
    // No se pudo (archivo abierto por otro programa sin compartir, destino ocupado…): se vacía para no crecer sin
    // límite. Si ni eso se puede, el lote no se escribe.
    {
        std::ofstream truncate(current, std::ios::binary | std::ios::trunc);
        if (!truncate)
            return Room::Blocked;
    }
    const auto truncated = fs::file_size(current, after);
    if (after || truncated >= maxBytes_)
        return Room::Blocked;
    ++truncations_;
    return Room::Truncated;
}

bool XrunDiskLog::append(const std::vector<std::string>& lines)
{
    if (lines.empty())
        return true;
    std::error_code ec;
    fs::create_directories(directory_, ec);
    const auto room = makeRoom();
    if (room == Room::Blocked)
        return false;
    std::ofstream out(file(), std::ios::binary | std::ios::app);
    if (!out)
        return false;
    if (room == Room::Truncated)
        out << "# registro vaciado: no se pudo rotar audio-cuts.log (¿abierto por otro programa?); se pierde lo "
               "anterior\n";
    for (const auto& line : lines)
        out << line << "\n";
    return static_cast<bool>(out);
}
} // namespace backlinedsp
