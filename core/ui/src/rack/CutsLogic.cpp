#include "backlinedsp/ui/rack/CutsModel.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/rack/EngineText.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string_view>

namespace backlinedsp::ui::cuts
{
namespace
{
std::string lower(std::string s)
{
    for (auto& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool contains(const std::string& haystack, std::string_view needle)
{
    return haystack.find(needle) != std::string::npos;
}

std::string msText(double ms)
{
    return formatNumberTrimText(ms, 1) + " ms";
}

bool digit(char c)
{
    return c >= '0' && c <= '9';
}

bool isClockAt(const std::string& s, std::size_t i, bool seconds)
{
    if (s.size() < i + (seconds ? 8u : 5u))
        return false;
    if (!(digit(s[i]) && digit(s[i + 1]) && s[i + 2] == ':' && digit(s[i + 3]) && digit(s[i + 4])))
        return false;
    return !seconds || (s[i + 5] == ':' && digit(s[i + 6]) && digit(s[i + 7]));
}
} // namespace

// ---- Barra ----------------------------------------------------------------------------------------------------------

std::string counterText(std::uint64_t total)
{
    const auto n = std::min(total, kBarCap);
    return i18n::tr("app.topbar.cuts.counter", {{"count", n}});
}

bool countsInTotal(CutKind kind) noexcept
{
    return kind == CutKind::Overload || kind == CutKind::Late || kind == CutKind::Driver;
}

CounterLook counterLook(const CutsSummary& s, std::int64_t nowWallMs) noexcept
{
    if (s.total == 0)
        return CounterLook::Zero;
    if (s.last && s.last->type == CutEntryType::Cut && countsInTotal(s.last->kind))
    {
        const auto delta = nowWallMs - s.last->wallTimeMs;
        if (delta >= -kRecentMs && delta < kRecentMs) // un reloj algo adelantado cuenta como «ahora»
            return CounterLook::Recent;
    }
    return CounterLook::Old;
}

std::string counterAccessibleName(const CutsSummary& s, bool panelOpen)
{
    const auto count = std::min(s.total, kBarCap);
    if (panelOpen)
        return i18n::tr("app.topbar.cuts.a11yOpen", {{"count", count}});
    return i18n::tr("app.topbar.cuts.a11yClosed", {{"count", count}});
}

// ---- Tiempo ---------------------------------------------------------------------------------------------------------

std::string agoText(std::int64_t deltaMs)
{
    const auto seconds = std::max<std::int64_t>(0, deltaMs / 1000);
    if (seconds < 60)
        return i18n::tr("app.cuts.ago.seconds", {{"n", seconds}});
    const auto minutes = seconds / 60;
    if (minutes < 60)
        return i18n::tr("app.cuts.ago.minutes", {{"n", minutes}});
    return i18n::tr("app.cuts.ago.hours", {{"n", minutes / 60}});
}

std::string durationText(double ms)
{
    const auto total = static_cast<std::int64_t>(std::llround(std::max(0.0, ms) / 1000.0));
    if (total < 60)
        return i18n::tr("app.cuts.duration.seconds", {{"s", total}});
    if (total < 3600)
    {
        const auto m = total / 60;
        const auto sec = total % 60;
        return sec != 0 ? i18n::tr("app.cuts.duration.minutesSeconds", {{"m", m}, {"s", sec}})
                        : i18n::tr("app.cuts.duration.minutes", {{"m", m}});
    }
    const auto h = total / 3600;
    const auto m = (total % 3600) / 60;
    return m != 0 ? i18n::tr("app.cuts.duration.hoursMinutes", {{"h", h}, {"m", m}})
                  : i18n::tr("app.cuts.duration.hours", {{"h", h}});
}

std::string clockOf(const std::string& wallTime, bool seconds)
{
    const auto t = wallTime.find('T');
    if (t != std::string::npos && isClockAt(wallTime, t + 1, seconds))
        return wallTime.substr(t + 1, seconds ? 8 : 5);
    for (std::size_t i = 0; i + 5 <= wallTime.size(); ++i)
        if (isClockAt(wallTime, i, seconds))
            return wallTime.substr(i, seconds ? 8 : 5);
    return {};
}

// ---- Resumen --------------------------------------------------------------------------------------------------------

std::string sinceText(const CutsSince& since)
{
    // Una clave por forma (motivo × con o sin hora).
    const auto hhmm = clockOf(since.wallTime);
    const bool at = !hhmm.empty();
    const std::string_view time = hhmm;
    switch (since.reason)
    {
    case SinceReason::User:
        return at ? i18n::tr("app.cuts.since.userAt", {{"time", time}}) : i18n::tr("app.cuts.since.user");
    case SinceReason::DeviceRestored:
        return at ? i18n::tr("app.cuts.since.restoredAt", {{"time", time}}) : i18n::tr("app.cuts.since.restored");
    case SinceReason::Open:
        break;
    }
    return at ? i18n::tr("app.cuts.since.openAt", {{"time", time}}) : i18n::tr("app.cuts.since.open");
}

std::string emptyText(const std::optional<CutsSince>& since)
{
    const auto hhmm = since ? clockOf(since->wallTime) : std::string();
    if (hhmm.empty())
        return i18n::tr("app.cuts.empty");
    return i18n::tr("app.cuts.emptySince", {{"time", std::string_view(hhmm)}});
}

bool resetEnabled(const CutsSummary& s) noexcept
{
    if (!s.known)
        return s.total > 0;
    return !(s.total == 0 && s.since && s.since->reason == SinceReason::User);
}

std::string resetDoneText(const std::string& hhmm)
{
    return hhmm.empty() ? i18n::tr("app.cuts.resetDone")
                        : i18n::tr("app.cuts.resetDoneAt", {{"time", std::string_view(hhmm)}});
}

// ---- Causas ---------------------------------------------------------------------------------------------------------

bool isMacBackend(const std::string& backend)
{
    const auto b = lower(backend);
    return contains(b, "coreaudio") || contains(b, "core audio");
}

std::uint64_t causeCount(const CutsSummary& s, Cause c) noexcept
{
    switch (c)
    {
    case Cause::Overload:
        return s.overload;
    case Cause::Late:
        return s.late;
    case Cause::Driver:
        return s.driver;
    }
    return 0;
}

std::vector<Cause> rankedCauses(const CutsSummary& s)
{
    std::vector<Cause> order{Cause::Overload, Cause::Late, Cause::Driver};
    std::stable_sort(order.begin(), order.end(), [&](Cause a, Cause b) { return causeCount(s, a) > causeCount(s, b); });
    return order;
}

std::optional<Cause> dominantCause(const CutsSummary& s) noexcept
{
    if (s.total == 0 || s.overload + s.late + s.driver == 0)
        return std::nullopt;
    Cause best = Cause::Overload;
    for (const auto c : {Cause::Late, Cause::Driver})
        if (causeCount(s, c) > causeCount(s, best))
            best = c;
    return best;
}

std::string causeName(Cause c, bool mac)
{
    switch (c)
    {
    case Cause::Overload:
        return i18n::tr("app.cuts.cause.overload");
    case Cause::Late:
        return mac ? i18n::tr("app.cuts.cause.lateMac") : i18n::tr("app.cuts.cause.lateWindows");
    case Cause::Driver:
        return i18n::tr("app.cuts.cause.driver");
    }
    return {};
}

std::string causeSentence(Cause c, bool /*mac*/)
{
    switch (c)
    {
    case Cause::Overload:
        return i18n::tr("app.cuts.causeSentence.overload");
    case Cause::Late:
        return i18n::tr("app.cuts.causeSentence.late");
    case Cause::Driver:
        return i18n::tr("app.cuts.causeSentence.driver");
    }
    return {};
}

std::string kindName(CutKind k, bool mac)
{
    switch (k)
    {
    case CutKind::Overload:
        return i18n::tr("app.cuts.kind.overload");
    case CutKind::Late:
        return mac ? i18n::tr("app.cuts.kind.lateMac") : i18n::tr("app.cuts.kind.lateWindows");
    case CutKind::Driver:
        return i18n::tr("app.cuts.kind.driver");
    case CutKind::Startup:
        return i18n::tr("app.cuts.kind.startup");
    case CutKind::Interruption:
        return i18n::tr("app.cuts.kind.interruption");
    }
    return {};
}

// ---- Último corte ---------------------------------------------------------------------------------------------------

std::string lastText(const CutEntry& e, std::int64_t nowWallMs, bool mac)
{
    // Una clave por forma (con o sin duración × cuenta o no cuenta). Las piezas son el «hace…» y el tipo de corte.
    const auto ago = agoText(nowWallMs - e.wallTimeMs);
    const auto kind = kindName(e.kind, mac);
    const bool withValue = e.kind != CutKind::Driver && e.valueMs > 0.0;
    const bool counts = countsInTotal(e.kind);
    const auto ms = withValue ? msText(e.valueMs) : std::string();
    const std::string_view agoView = ago;
    const std::string_view kindView = kind;
    const std::string_view msView = ms;
    if (withValue)
        return counts ? i18n::tr("app.cuts.lastValue", {{"ago", agoView}, {"kind", kindView}, {"ms", msView}})
                      : i18n::tr("app.cuts.lastValueNoCount", {{"ago", agoView}, {"kind", kindView}, {"ms", msView}});
    return counts ? i18n::tr("app.cuts.last", {{"ago", agoView}, {"kind", kindView}})
                  : i18n::tr("app.cuts.lastNoCount", {{"ago", agoView}, {"kind", kindView}});
}

std::string lastDetailText(const CutEntry& e, double sampleRate)
{
    if (e.periodMs <= 0.0)
        return {};
    // El búfer del momento del corte, en muestras y en ms del mismo origen («128 muestras (2,7 ms)»).
    const auto ms = msText(e.periodMs);
    const bool running = e.msSinceStreamStart >= 0.0;
    const auto duration = running ? durationText(e.msSinceStreamStart) : std::string();
    const std::string_view msView = ms;
    const std::string_view durationView = duration;
    if (sampleRate > 0.0)
    {
        const auto samples = static_cast<long>(std::lround(e.periodMs * sampleRate / 1000.0));
        return running ? i18n::tr("app.cuts.detail.samplesRunning",
                                  {{"count", samples}, {"ms", msView}, {"duration", durationView}})
                       : i18n::tr("app.cuts.detail.samples", {{"count", samples}, {"ms", msView}});
    }
    return running ? i18n::tr("app.cuts.detail.msRunning", {{"ms", msView}, {"duration", durationView}})
                   : i18n::tr("app.cuts.detail.ms", {{"ms", msView}});
}

// ---- Consejo --------------------------------------------------------------------------------------------------------

BackendKind backendKindOf(const std::string& backendName)
{
    const auto b = lower(backendName);
    if (contains(b, "asio"))
        return BackendKind::Asio;
    if (contains(b, "directsound"))
        return BackendKind::DirectSound;
    if (contains(b, "coreaudio") || contains(b, "core audio"))
        return BackendKind::CoreAudio;
    if (contains(b, "windows audio") || contains(b, "wasapi"))
    {
        if (contains(b, "exclusive") || contains(b, "exclusivo") || contains(b, "low latency") ||
            contains(b, "baja latencia"))
            return BackendKind::WindowsExclusive;
        return BackendKind::WindowsShared;
    }
    return BackendKind::Unknown;
}

std::string backendKindName(BackendKind k)
{
    switch (k)
    {
    case BackendKind::WindowsShared:
        return "Windows Audio";
    case BackendKind::WindowsExclusive:
        return i18n::tr("app.cuts.backend.windowsExclusive");
    case BackendKind::Asio:
        return "ASIO";
    case BackendKind::DirectSound:
        return "DirectSound";
    case BackendKind::CoreAudio:
        return "CoreAudio";
    case BackendKind::Unknown:
        break;
    }
    return i18n::tr("app.cuts.backend.unknown");
}

std::string bufferStepText(const AdviceContext& ctx)
{
    int next = 0;
    for (const auto size : ctx.bufferSizes)
        if (size > ctx.bufferSize && (next == 0 || size < next))
            next = size;
    if (ctx.bufferSize > 0 && next > 0 && ctx.sampleRate > 0.0)
    {
        const auto ms = [&](int frames) { return formatNumberTrimText(1000.0 * frames / ctx.sampleRate, 1) + " ms"; };
        const auto from = std::to_string(ctx.bufferSize);
        const auto fromMs = ms(ctx.bufferSize);
        const auto toMs = ms(next);
        return i18n::tr("app.cuts.advice.bufferSizes", {{"from", std::string_view(from)},
                                                        {"count", next},
                                                        {"fromMs", std::string_view(fromMs)},
                                                        {"toMs", std::string_view(toMs)}});
    }
    return i18n::tr("app.cuts.advice.buffer");
}

namespace
{
/// Un paso del consejo: su clave del catálogo y si manda a cambiar el dispositivo. `Buffer` = «Sube el búfer…» con su
/// consecuencia (`bufferStepText`).
struct Step
{
    enum class Kind : std::uint8_t
    {
        Plain,
        Buffer,
        Device
    };
    std::string_view key;
    Kind kind = Kind::Plain;
};
using Steps = std::vector<Step>;

constexpr Step kBuffer{"", Step::Kind::Buffer};

// i18n-keys: app.cuts.step.*
// La tabla de la especificación (§2.6): causa x tipo de dispositivo. Nunca se aconseja subir el búfer con Windows Audio
// compartido: lo fija Windows. Los pasos que mandaban a la pestaña «Procesos» (aún no existe) se dicen sin ella.
Steps stepsFor(BackendKind b, Cause c)
{
    const Step lowerLoad{"app.cuts.step.lowerLoad"};
    const Step closeUnusedBufferWindows{"app.cuts.step.closeUnusedBufferWindows"};
    const Step closeOthers{"app.cuts.step.closeOthers"};
    const Step powerPlugLaptop{"app.cuts.step.powerPlugLaptop"};
    const Step switchToAsioLive{"app.cuts.step.switchToAsioLive"};
    const Step checkCableUsbDirect{"app.cuts.step.checkCableUsbDirect"};
    const Step updateCardDriver{"app.cuts.step.updateCardDriver"};
    const Step tryAsioMode{"app.cuts.step.tryAsioMode"};
    const Step removeHeavyPlugin{"app.cuts.step.removeHeavyPlugin"};
    const Step powerPlanUsb{"app.cuts.step.powerPlanUsb"};
    const Step checkCableUsbNoHub{"app.cuts.step.checkCableUsbNoHub"};
    const Step updateDriver{"app.cuts.step.updateDriver"};
    const Step powerPlanCloseOthers{"app.cuts.step.powerPlanCloseOthers"};
    const Step updateAsioDriver{"app.cuts.step.updateAsioDriver"};
    const Step raiseAsioPanel{"app.cuts.step.raiseAsioPanel"};
    const Step checkCablePort{"app.cuts.step.checkCablePort"};
    const Step directSoundHeavy{"app.cuts.step.directSoundHeavy", Step::Kind::Device};
    const Step removeOnePlugin{"app.cuts.step.removeOnePlugin"};
    const Step switchToAsioOrWindows{"app.cuts.step.switchToAsioOrWindows", Step::Kind::Device};
    const Step closeOthersPowerPlan{"app.cuts.step.closeOthersPowerPlan"};
    const Step disablePowerSaving{"app.cuts.step.disablePowerSaving"};
    const Step checkDevice{"app.cuts.step.checkDevice", Step::Kind::Device};
    const Step powerPlanHigh{"app.cuts.step.powerPlanHigh"};
    switch (b)
    {
    case BackendKind::WindowsShared:
        switch (c)
        {
        case Cause::Overload:
            return {lowerLoad, closeUnusedBufferWindows};
        case Cause::Late:
            return {closeOthers, powerPlugLaptop, switchToAsioLive};
        case Cause::Driver:
            return {checkCableUsbDirect, updateCardDriver, tryAsioMode};
        }
        break;
    case BackendKind::WindowsExclusive:
        switch (c)
        {
        case Cause::Overload:
            return {kBuffer, removeHeavyPlugin};
        case Cause::Late:
            return {closeOthers, powerPlanUsb, kBuffer};
        case Cause::Driver:
            return {checkCableUsbNoHub, kBuffer, updateDriver};
        }
        break;
    case BackendKind::Asio:
        switch (c)
        {
        case Cause::Overload:
            return {kBuffer, removeHeavyPlugin};
        case Cause::Late:
            return {kBuffer, powerPlanCloseOthers, updateAsioDriver};
        case Cause::Driver:
            return {raiseAsioPanel, checkCablePort, updateDriver};
        }
        break;
    case BackendKind::DirectSound:
        switch (c)
        {
        case Cause::Overload:
            return {directSoundHeavy, removeOnePlugin};
        case Cause::Late:
            return {switchToAsioOrWindows, closeOthersPowerPlan};
        case Cause::Driver:
            return {switchToAsioOrWindows, checkCablePort};
        }
        break;
    case BackendKind::CoreAudio:
        switch (c)
        {
        case Cause::Overload:
            return {kBuffer, removeHeavyPlugin};
        case Cause::Late:
            return {closeOthers, disablePowerSaving, kBuffer};
        case Cause::Driver:
            return {checkCablePort, kBuffer, updateDriver};
        }
        break;
    case BackendKind::Unknown:
        switch (c)
        {
        case Cause::Overload:
            return {removeHeavyPlugin, checkDevice};
        case Cause::Late:
            return {closeOthers, powerPlanHigh};
        case Cause::Driver:
            return {checkCablePort, updateDriver};
        }
        break;
    }
    return {};
}

bool changesDevice(const Step& step)
{
    return step.kind == Step::Kind::Buffer || step.kind == Step::Kind::Device;
}
} // namespace

Advice adviceFor(const CutsSummary& s, BackendKind backend, const AdviceContext& ctx)
{
    Advice advice;
    if (s.total == 0)
    {
        advice.mode = Advice::Mode::Nothing;
        advice.text = i18n::tr("app.cuts.advice.nothing");
        return advice;
    }
    if (s.total < kMinCutsForAdvice)
    {
        advice.mode = Advice::Mode::Observe;
        advice.text = i18n::tr("app.cuts.advice.observe");
        return advice;
    }
    const auto ranked = rankedCauses(s);
    const auto dominant = dominantCause(s);
    if (!dominant)
    {
        advice.mode = Advice::Mode::Nothing;
        advice.text = i18n::tr("app.cuts.advice.nothing");
        return advice;
    }
    std::vector<Cause> chosen{*dominant};
    // Con una causa dominante de menos del 60 % se muestran también los pasos de la siguiente.
    if (causeCount(s, *dominant) * 100 < s.total * 60)
        for (const auto c : ranked)
            if (c != *dominant && causeCount(s, c) > 0)
            {
                chosen.push_back(c);
                break;
            }
    advice.mode = Advice::Mode::Causes;
    for (const auto cause : chosen)
    {
        AdviceItem item;
        item.cause = cause;
        bool first = true;
        for (const auto step : stepsFor(backend, cause))
        {
            // i18n-keys: app.cuts.step.*
            std::string text = step.kind == Step::Kind::Buffer ? bufferStepText(ctx) : i18n::tr(step.key);
            if (changesDevice(step))
            {
                advice.pointsToDevice = true;
                if (ctx.showMode) // dos frases completas unidas por un espacio
                    text += " " + i18n::tr("app.cuts.advice.showLocked");
            }
            if (first)
                item.main = std::move(text);
            else
                item.then.push_back(std::move(text));
            first = false;
        }
        advice.items.push_back(std::move(item));
    }
    return advice;
}

// ---- Historial ------------------------------------------------------------------------------------------------------

namespace
{
bool resetsCounters(CutEntryType t) noexcept
{
    return t == CutEntryType::Reset || t == CutEntryType::DeviceOpened || t == CutEntryType::DeviceRestored;
}

HistoryRow rowFor(const CutEntry& e, bool mac, double sampleRate)
{
    HistoryRow row;
    row.seq = e.seq;
    row.time = clockOf(e.wallTime, true);
    switch (e.type)
    {
    case CutEntryType::Cut:
    {
        const bool counts = countsInTotal(e.kind);
        row.style = counts ? HistoryRow::Style::Cut : HistoryRow::Style::NoCount;
        const auto kind = kindName(e.kind, mac);
        const std::string_view kindView = kind;
        // Una clave por forma: tipo, tipo · duración, tipo · N avisos, y las dos últimas con «(no cuenta)».
        if (e.kind == CutKind::Driver && e.driverXruns > 1)
            row.text = i18n::tr("app.cuts.row.reports", {{"kind", kindView}, {"count", e.driverXruns}});
        else if (e.kind != CutKind::Driver && e.valueMs > 0.0)
        {
            const auto ms = msText(e.valueMs);
            row.text = counts
                           ? i18n::tr("app.cuts.row.value", {{"kind", kindView}, {"ms", std::string_view(ms)}})
                           : i18n::tr("app.cuts.row.noCountValue", {{"kind", kindView}, {"ms", std::string_view(ms)}});
        }
        else
            row.text = counts ? kind : i18n::tr("app.cuts.row.noCount", {{"kind", kindView}});
        row.detail = lastDetailText(e, sampleRate);
        if (e.kind != CutKind::Driver && e.driverXruns > 0)
            row.detail += std::string(row.detail.empty() ? "" : " ") +
                          i18n::tr("app.cuts.row.cardAlsoWarned", {{"n", e.driverXruns}});
        break;
    }
    case CutEntryType::Reset:
        row.style = HistoryRow::Style::Mark;
        row.text = i18n::tr("app.cuts.row.reset");
        break;
    case CutEntryType::DeviceOpened:
        row.style = HistoryRow::Style::Mark;
        {
            // Una clave por forma (con o sin tasa × con o sin búfer).
            const std::string_view device = e.device;
            const auto rate = e.sampleRate > 0.0 ? formatSampleRateText(e.sampleRate) : std::string();
            const auto size = std::to_string(e.bufferSize);
            const bool withRate = e.sampleRate > 0.0;
            const bool withBuffer = e.bufferSize > 0;
            if (withRate && withBuffer)
                row.text =
                    i18n::tr("app.cuts.row.openedRateBuffer",
                             {{"device", device}, {"rate", std::string_view(rate)}, {"size", std::string_view(size)}});
            else if (withRate)
                row.text = i18n::tr("app.cuts.row.openedRate", {{"device", device}, {"rate", std::string_view(rate)}});
            else if (withBuffer)
                row.text =
                    i18n::tr("app.cuts.row.openedBuffer", {{"device", device}, {"size", std::string_view(size)}});
            else
                row.text = i18n::tr("app.cuts.row.opened", {{"device", device}});
        }
        break;
    case CutEntryType::DeviceLost:
        row.style = HistoryRow::Style::Mark;
        if (e.reason.empty())
            row.text = i18n::tr("app.cuts.row.lost", {{"device", std::string_view(e.device)}});
        else
        {
            // WS-334 (4c): el motivo en el idioma de la interfaz si el motor mandó su causa; si no, el texto del motor.
            const auto reason = composeStatusText("audio.lastError", e.reasonCause, e.reason);
            row.text = i18n::tr("app.cuts.row.lostReason",
                                {{"device", std::string_view(e.device)}, {"reason", std::string_view(reason)}});
        }
        break;
    case CutEntryType::DeviceRestored:
        row.style = HistoryRow::Style::Mark;
        row.text = i18n::tr("app.cuts.row.restored", {{"device", std::string_view(e.device)}});
        break;
    }
    return row;
}
} // namespace

std::vector<HistoryRow> historyRows(const std::vector<CutEntry>& entries, HistoryFilter filter, bool mac,
                                    double sampleRate)
{
    std::size_t start = 0;
    if (filter == HistoryFilter::SinceReset)
        for (std::size_t i = entries.size(); i > 0; --i)
            if (resetsCounters(entries[i - 1].type))
            {
                start = i - 1;
                break;
            }
    std::vector<HistoryRow> rows;
    for (std::size_t i = entries.size(); i > start; --i) // la más reciente primero
    {
        const auto& e = entries[i - 1];
        if (filter == HistoryFilter::CutsOnly && e.type != CutEntryType::Cut)
            continue;
        rows.push_back(rowFor(e, mac, sampleRate));
    }
    return rows;
}

void mergeLog(CutsLog& log, const CutsLogReply& reply)
{
    ++log.seq;
    if (log.loaded && reply.lastSeq < log.lastSeq)
    {
        // El motor se reinició (su `seq` empieza otra vez): lo guardado ya no vale; se vuelve a pedir desde cero.
        log.entries.clear();
        log.lastSeq = 0;
        log.loaded = false;
        log.ok = true;
        log.error.clear();
        return;
    }
    log.loaded = true;
    log.ok = true;
    log.error.clear();
    log.capacity = reply.capacity > 0 ? reply.capacity : log.capacity;
    for (const auto& e : reply.entries)
        if (log.entries.empty() || e.seq > log.entries.back().seq)
            log.entries.push_back(e);
    const auto cap = static_cast<std::size_t>(std::max(1, log.capacity));
    if (log.entries.size() > cap)
        log.entries.erase(log.entries.begin(),
                          log.entries.begin() + static_cast<std::ptrdiff_t>(log.entries.size() - cap));
    log.lastSeq = std::max(log.lastSeq, reply.lastSeq);
    log.dropped = reply.dropped;
    log.droppedEvents = std::max(log.droppedEvents, reply.droppedEvents); // nunca baja
}

void failLog(CutsLog& log, const std::string& error)
{
    ++log.seq;
    log.ok = false;
    log.error = error.empty() ? i18n::tr("app.cuts.log.readFailed") : error;
}

std::uint64_t nextSinceSeq(const CutsLog& log) noexcept
{
    return log.loaded ? log.lastSeq : 0;
}

bool logStale(const CutsSummary& s, const CutsLog& log) noexcept
{
    return !log.loaded || s.lastSeq != log.lastSeq;
}

// ---- Texto para copiar ----------------------------------------------------------------------------------------------

std::string summaryText(const CutsSummary& s, const std::string& backend, std::int64_t nowWallMs)
{
    // Texto que se copia al portapapeles: líneas completas unidas por saltos de línea.
    const bool mac = isMacBackend(backend);
    const auto total = std::to_string(s.total);
    std::string text;
    if (s.since)
    {
        const auto since = sinceText(*s.since);
        text = i18n::tr("app.cuts.summary.totalSince",
                        {{"total", std::string_view(total)}, {"since", std::string_view(since)}});
    }
    else
        text = i18n::tr("app.cuts.summary.total", {{"total", std::string_view(total)}});
    text += "\n";
    if (!s.known)
    {
        text += i18n::tr("app.cuts.summary.noCause") + "\n";
    }
    else
    {
        for (const auto c : {Cause::Overload, Cause::Late, Cause::Driver})
        {
            const auto cause = causeName(c, mac);
            text +=
                i18n::tr("app.cuts.summary.causeLine", {{"cause", std::string_view(cause)}, {"n", causeCount(s, c)}}) +
                "\n";
        }
        const auto startup = std::to_string(s.startup);
        text += i18n::tr("app.cuts.summary.excluded",
                         {{"startup", std::string_view(startup)}, {"count", s.interruptions}}) +
                "\n";
        if (s.last)
            text += lastText(*s.last, nowWallMs, mac) + "\n";
    }
    if (!backend.empty())
        text += i18n::tr("app.cuts.summary.device", {{"backend", std::string_view(backend)}}) + "\n";
    return text;
}
} // namespace backlinedsp::ui::cuts
