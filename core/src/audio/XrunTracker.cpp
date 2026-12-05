// WS-153: cortes de audio en main. Ver XrunTracker.h.

#include "audio/XrunTracker.h"

#include <algorithm>
#include <chrono>

namespace backlinedsp::audio_detail
{
namespace
{
double nsToMs(std::int64_t ns) noexcept
{
    return static_cast<double>(ns) / 1.0e6;
}

std::int64_t wallAt(std::int64_t monotonicNs, XrunTracker::Now now) noexcept
{
    return now.wallTimeMs - (now.monotonicNs - monotonicNs) / 1'000'000;
}
} // namespace

XrunKind toXrunKind(XrunClass xrunClass) noexcept
{
    switch (xrunClass)
    {
    case XrunClass::Late:
        return XrunKind::Late;
    case XrunClass::Startup:
        return XrunKind::Startup;
    case XrunClass::Interruption:
        return XrunKind::Interruption;
    case XrunClass::Overload:
    case XrunClass::None:
        break;
    }
    return XrunKind::Overload;
}

XrunTracker::XrunTracker()
{
    cuts_.reserve(kXrunPendingCutsMax);
    cutSerials_.reserve(kXrunPendingCutsMax);
    driver_.reserve(kXrunPendingDriverReadsMax);
}

XrunTracker::Now XrunTracker::now() noexcept
{
    const auto wall =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    return Now{steadyClockNs(), static_cast<std::int64_t>(wall)};
}

void XrunTracker::restart(std::int64_t driverCount, Now now, PendingCuts pending)
{
    if (pending == PendingCuts::CountAsLost) // cortes reales que no llegaron a main; los de la sonda nunca cuentan
        lostCuts_ += cuts_.size();
    cuts_.clear();
    cutSerials_.clear();
    driver_.clear();
    recentCount_ = 0;
    recentNext_ = 0;
    hasCut_ = false;
    // El arranque del stream (hasStream_) no se toca: JuceAudioEngine llama aquí al dar el dispositivo por bueno, con
    // el stream ya corriendo, y la gracia del driver debe seguir alineada con la del callback.
    driverRead_ = driverCount >= 0;
    lastDriverCount_ = std::max<std::int64_t>(0, driverCount);
    lastDriverReadNs_ = now.monotonicNs;
    driverCuts_ = 0;
    startupDriver_ = 0;
}

void XrunTracker::resetCounters()
{
    driverCuts_ = 0;
    startupDriver_ = 0;
    driver_.clear();
}

void XrunTracker::onStreamStarted(std::int64_t monotonicNs)
{
    hasStream_ = true;
    streamStartNs_ = monotonicNs;
}

bool XrunTracker::inGrace(std::int64_t monotonicNs) const noexcept
{
    return hasStream_ && monotonicNs < streamStartNs_ + kXrunStartupGraceNs;
}

void XrunTracker::onEvent(const EngineEvent& event, Now now)
{
    if (event.kind == EngineEventKind::StreamStarted)
    {
        onStreamStarted(event.timeNs);
        return;
    }
    if (event.xrunClass == XrunClass::None)
        return; // consecuencia de una sobrecarga ya contada
    XrunCut cut;
    cut.kind = toXrunKind(event.xrunClass);
    cut.source = event.kind == EngineEventKind::Overrun ? XrunSource::Callback : XrunSource::Gap;
    cut.monotonicNs = event.timeNs;
    cut.wallTimeMs = wallAt(event.timeNs, now);
    cut.valueMs = nsToMs(event.valueNs);
    cut.periodMs = nsToMs(event.periodNs);
    cut.msSinceStreamStart = nsToMs(event.sinceStreamStartNs);
    // Incrementos del driver leídos antes que este corte y aún sin clasificar: el mismo suceso.
    for (auto it = driver_.begin(); it != driver_.end();)
    {
        if (event.timeNs >= it->fromNs - kXrunDriverMergeWindowNs &&
            event.timeNs <= it->toNs + kXrunDriverMergeWindowNs)
        {
            cut.driverXruns += it->count;
            it = driver_.erase(it);
        }
        else
            ++it;
    }
    const auto serial = nextSerial_++;
    hasCut_ = true;
    lastCutNs_ = std::max(lastCutNs_, event.timeNs);
    recent_[recentNext_] = RecentCut{event.timeNs, serial};
    recentNext_ = (recentNext_ + 1) % recent_.size();
    recentCount_ = std::min(recentCount_ + 1, recent_.size());
    push(cut, serial);
}

bool XrunTracker::absorb(const PendingDriver& pending)
{
    // Decide el corte más reciente: todos son anteriores a la lectura, así que si alguno cae en la ventana, el más
    // reciente también (no depende del tamaño de recent_).
    const auto from = pending.fromNs - kXrunDriverMergeWindowNs;
    const auto to = pending.toNs + kXrunDriverMergeWindowNs;
    if (!hasCut_ || lastCutNs_ < from || lastCutNs_ > to)
        return false;
    // El mismo suceso: si el corte más reciente de la ventana aún no se entregó, se anota en él.
    const RecentCut* newest = nullptr;
    for (std::size_t i = 0; i < recentCount_; ++i)
        if (recent_[i].monotonicNs >= from && recent_[i].monotonicNs <= to &&
            (newest == nullptr || recent_[i].serial > newest->serial))
            newest = &recent_[i];
    if (newest != nullptr)
        for (std::size_t c = 0; c < cutSerials_.size(); ++c)
            if (cutSerials_[c] == newest->serial)
                cuts_[c].driverXruns += pending.count;
    return true;
}

void XrunTracker::onDriverCount(std::int64_t count, Now now)
{
    if (count < 0)
        return;
    if (!driverRead_ || count < lastDriverCount_)
    {
        // Primera lectura, o el driver puso su contador a cero (JUCE lo hace al arrancar el cliente): nueva referencia.
        driverRead_ = true;
        lastDriverCount_ = count;
        lastDriverReadNs_ = now.monotonicNs;
        return;
    }
    const auto delta = count - lastDriverCount_;
    if (delta > 0)
    {
        PendingDriver pending{lastDriverReadNs_, now.monotonicNs, now.wallTimeMs, static_cast<std::uint32_t>(delta),
                              inGrace(now.monotonicNs)};
        if (!absorb(pending))
        {
            // Lecturas seguidas del mismo suceso (un parón que pierde varios paquetes, como mucho
            // kXrunDriverSpanMaxNs): una sola entrada pendiente.
            if (!driver_.empty() && driver_.back().toNs >= pending.fromNs - kXrunDriverMergeWindowNs &&
                pending.toNs - driver_.back().fromNs <= kXrunDriverSpanMaxNs &&
                driver_.back().startup == pending.startup)
            {
                driver_.back().toNs = pending.toNs;
                driver_.back().wallTimeMs = pending.wallTimeMs;
                driver_.back().count += pending.count;
            }
            else
            {
                // Tope lleno: la más antigua se clasifica ya (sus xruns se quedan en su sitio) y la nueva entra aparte.
                if (driver_.size() >= kXrunPendingDriverReadsMax)
                {
                    emitDriver(driver_.front());
                    driver_.erase(driver_.begin());
                }
                driver_.push_back(pending);
            }
        }
    }
    lastDriverCount_ = count;
    lastDriverReadNs_ = now.monotonicNs;
}

void XrunTracker::settle(Now now)
{
    for (auto it = driver_.begin(); it != driver_.end();)
    {
        if (now.monotonicNs <= it->toNs + kXrunDriverMergeWindowNs)
        {
            ++it;
            continue;
        }
        emitDriver(*it);
        it = driver_.erase(it);
    }
}

void XrunTracker::emitDriver(const PendingDriver& pending)
{
    if (absorb(pending))
        return; // el mismo suceso que un corte del callback: no suma
    XrunCut cut;
    cut.kind = pending.startup ? XrunKind::Startup : XrunKind::Driver;
    cut.source = XrunSource::Driver;
    cut.monotonicNs = pending.toNs;
    cut.wallTimeMs = pending.wallTimeMs;
    cut.msSinceStreamStart = hasStream_ ? nsToMs(pending.toNs - streamStartNs_) : -1.0;
    cut.driverXruns = pending.count;
    ++(pending.startup ? startupDriver_ : driverCuts_);
    push(cut, nextSerial_++);
}

std::size_t XrunTracker::take(std::vector<XrunCut>& out)
{
    const auto n = cuts_.size();
    out.insert(out.end(), cuts_.begin(), cuts_.end());
    cuts_.clear();
    cutSerials_.clear();
    return n;
}

void XrunTracker::push(XrunCut cut, std::uint64_t serial)
{
    if (cuts_.size() >= kXrunPendingCutsMax)
    {
        cuts_.erase(cuts_.begin());
        cutSerials_.erase(cutSerials_.begin());
        ++lostCuts_;
    }
    cuts_.push_back(cut);
    cutSerials_.push_back(serial);
}
} // namespace backlinedsp::audio_detail
