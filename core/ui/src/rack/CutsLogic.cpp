#include "backlinedsp/ui/rack/CutsModel.h"

#include "backlinedsp/ui/DesignText.h"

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
    return std::to_string(n) + (n == 1 ? " corte" : " cortes");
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
    const auto name =
        std::to_string(std::min(s.total, kBarCap)) + (s.total == 1 ? " corte de audio" : " cortes de audio");
    return name + (panelOpen ? ". Cerrar el panel de cortes" : ". Abrir el panel de cortes");
}

// ---- Tiempo ---------------------------------------------------------------------------------------------------------

std::string agoText(std::int64_t deltaMs)
{
    const auto seconds = std::max<std::int64_t>(0, deltaMs / 1000);
    if (seconds < 60)
        return "hace " + std::to_string(seconds) + " s";
    const auto minutes = seconds / 60;
    if (minutes < 60)
        return "hace " + std::to_string(minutes) + " min";
    return "hace " + std::to_string(minutes / 60) + " h";
}

std::string durationText(double ms)
{
    const auto total = static_cast<std::int64_t>(std::llround(std::max(0.0, ms) / 1000.0));
    if (total < 60)
        return std::to_string(total) + " s";
    if (total < 3600)
    {
        const auto m = total / 60;
        const auto s = total % 60;
        return std::to_string(m) + " min" + (s != 0 ? " " + std::to_string(s) + " s" : std::string());
    }
    const auto h = total / 3600;
    const auto m = (total % 3600) / 60;
    return std::to_string(h) + " h" + (m != 0 ? " " + std::to_string(m) + " min" : std::string());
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
    const auto hhmm = clockOf(since.wallTime);
    const std::string at = hhmm.empty() ? std::string() : ", a las " + hhmm;
    switch (since.reason)
    {
    case SinceReason::User:
        return "desde que lo pusiste a cero" + at;
    case SinceReason::DeviceRestored:
        return "desde que volvió la tarjeta de sonido" + at;
    case SinceReason::Open:
        break;
    }
    return "desde que se abrió el audio" + at;
}

std::string emptyText(const std::optional<CutsSince>& since)
{
    const auto hhmm = since ? clockOf(since->wallTime) : std::string();
    if (hhmm.empty())
        return "Sin cortes de audio. Todo bien.";
    return "Sin cortes de audio desde las " + hhmm + ". Todo bien.";
}

bool resetEnabled(const CutsSummary& s) noexcept
{
    if (!s.known)
        return s.total > 0;
    return !(s.total == 0 && s.since && s.since->reason == SinceReason::User);
}

std::string resetDoneText(const std::string& hhmm)
{
    return hhmm.empty() ? "Contador a cero" : "Contador a cero · " + hhmm;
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
        return "El equipo tardó en procesar";
    case Cause::Late:
        return mac ? "El sistema llamó tarde al audio" : "Windows llamó tarde al audio";
    case Cause::Driver:
        return "La tarjeta o su driver avisó de un corte";
    }
    return {};
}

std::string causeSentence(Cause c, bool /*mac*/)
{
    switch (c)
    {
    case Cause::Overload:
        return "Los plugins y el motor no terminaron a tiempo. Suele ser la CPU al límite o un plugin pesado.";
    case Cause::Late:
        return "El sistema tardó en atender a BacklineDSP. Suele ser otro programa, un driver o el ahorro de energía.";
    case Cause::Driver:
        return "La tarjeta de sonido avisó de que perdió datos. Revisa el cable, el puerto USB y el driver.";
    }
    return {};
}

std::string kindName(CutKind k, bool mac)
{
    switch (k)
    {
    case CutKind::Overload:
        return "El equipo tardó en procesar";
    case CutKind::Late:
        return mac ? "El sistema llamó tarde" : "Windows llamó tarde";
    case CutKind::Driver:
        return "La tarjeta avisó de un corte";
    case CutKind::Startup:
        return "Al arrancar el audio";
    case CutKind::Interruption:
        return "Parón del sistema";
    }
    return {};
}

// ---- Último corte ---------------------------------------------------------------------------------------------------

std::string lastText(const CutEntry& e, std::int64_t nowWallMs, bool mac)
{
    std::string text = "Último: " + agoText(nowWallMs - e.wallTimeMs) + " · " + kindName(e.kind, mac);
    if (e.kind != CutKind::Driver && e.valueMs > 0.0)
        text += " · " + msText(e.valueMs);
    if (!countsInTotal(e.kind))
        text += " (no cuenta)";
    return text;
}

std::string lastDetailText(const CutEntry& e, double sampleRate)
{
    if (e.periodMs <= 0.0)
        return {};
    // El búfer del momento del corte, en muestras y en ms del mismo origen («128 muestras (2,7 ms)»).
    std::string text = "Con un búfer de ";
    if (sampleRate > 0.0)
        text += std::to_string(static_cast<long>(std::lround(e.periodMs * sampleRate / 1000.0))) + " muestras (" +
                msText(e.periodMs) + ")";
    else
        text += msText(e.periodMs);
    if (e.msSinceStreamStart >= 0.0)
        text += "; llevaba " + durationText(e.msSinceStreamStart) + " con el audio en marcha";
    return text + ".";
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
        return "Windows Audio (exclusivo)";
    case BackendKind::Asio:
        return "ASIO";
    case BackendKind::DirectSound:
        return "DirectSound";
    case BackendKind::CoreAudio:
        return "CoreAudio";
    case BackendKind::Unknown:
        break;
    }
    return "Desconocido";
}

std::string bufferStepText(const AdviceContext& ctx)
{
    std::string text = "Sube el búfer un escalón en Canales › Dispositivo";
    int next = 0;
    for (const auto size : ctx.bufferSizes)
        if (size > ctx.bufferSize && (next == 0 || size < next))
            next = size;
    if (ctx.bufferSize > 0 && next > 0 && ctx.sampleRate > 0.0)
    {
        const auto ms = [&](int frames) { return formatNumberTrimText(1000.0 * frames / ctx.sampleRate, 1) + " ms"; };
        text += " (de " + std::to_string(ctx.bufferSize) + " a " + std::to_string(next) + " muestras; de " +
                ms(ctx.bufferSize) + " a " + ms(next) + " de latencia)";
    }
    return text + ".";
}

namespace
{
using Steps = std::vector<std::string_view>;

/// La tabla de la especificación (§2.6): causa x tipo de dispositivo. `{B}` = «Sube el búfer un escalón...» con su
/// consecuencia. Nunca se aconseja subir el búfer con Windows Audio compartido: lo fija Windows. Los pasos que mandaban
/// a la pestaña «Procesos» (aún no existe) se dicen sin ella.
Steps stepsFor(BackendKind b, Cause c)
{
    switch (b)
    {
    case BackendKind::WindowsShared:
        switch (c)
        {
        case Cause::Overload:
            return {"Baja la carga: pon en bypass el plugin más pesado o quita uno (mira «CPU» en la barra).",
                    "Cierra los programas que no uses. El búfer lo fija Windows: aquí no se puede cambiar."};
        case Cause::Late:
            return {"Cierra otros programas abiertos.",
                    "Pon el plan de energía en «Alto rendimiento» y enchufa el portátil.",
                    "Para directo, cambia a la API de baja latencia de tu tarjeta (ASIO)."};
        case Cause::Driver:
            return {"Revisa el cable y el puerto USB (prueba otro puerto directo, sin concentrador).",
                    "Actualiza el driver de la tarjeta.", "Si persiste, prueba el modo ASIO de la tarjeta."};
        }
        break;
    case BackendKind::WindowsExclusive:
        switch (c)
        {
        case Cause::Overload:
            return {"{B}", "Quita o pon en bypass el plugin más pesado."};
        case Cause::Late:
            return {"Cierra otros programas abiertos.",
                    "Pon el plan de energía en «Alto rendimiento» y desactiva el ahorro de USB.", "{B}"};
        case Cause::Driver:
            return {"Revisa el cable y el puerto USB, sin concentrador.", "{B}", "Actualiza el driver."};
        }
        break;
    case BackendKind::Asio:
        switch (c)
        {
        case Cause::Overload:
            return {"{B}", "Quita o pon en bypass el plugin más pesado."};
        case Cause::Late:
            return {"{B}", "Pon el plan de energía en «Alto rendimiento» y cierra otros programas.",
                    "Actualiza el driver ASIO."};
        case Cause::Driver:
            return {"Sube el búfer en el panel de control del driver ASIO de la tarjeta (a veces es distinto al de "
                    "BacklineDSP).",
                    "Revisa el cable y el puerto.", "Actualiza el driver."};
        }
        break;
    case BackendKind::DirectSound:
        switch (c)
        {
        case Cause::Overload:
            return {"Cambia a ASIO o a Windows Audio si tu tarjeta lo ofrece (DirectSound añade mucha latencia y no "
                    "es fiable en directo).",
                    "Quita un plugin pesado."};
        case Cause::Late:
            return {"Cambia a ASIO o a Windows Audio.",
                    "Cierra otros programas y pon el plan de energía en «Alto rendimiento»."};
        case Cause::Driver:
            return {"Cambia a ASIO o a Windows Audio.", "Revisa el cable y el puerto."};
        }
        break;
    case BackendKind::CoreAudio:
        switch (c)
        {
        case Cause::Overload:
            return {"{B}", "Quita o pon en bypass el plugin más pesado."};
        case Cause::Late:
            return {"Cierra otros programas abiertos.", "Desactiva el «Ahorro de energía» del sistema.", "{B}"};
        case Cause::Driver:
            return {"Revisa el cable y el puerto.", "{B}", "Actualiza el driver."};
        }
        break;
    case BackendKind::Unknown:
        switch (c)
        {
        case Cause::Overload:
            return {"Quita o pon en bypass el plugin más pesado.", "Revisa el dispositivo en Canales › Dispositivo."};
        case Cause::Late:
            return {"Cierra otros programas abiertos.", "Pon el plan de energía en «Alto rendimiento»."};
        case Cause::Driver:
            return {"Revisa el cable y el puerto.", "Actualiza el driver."};
        }
        break;
    }
    return {};
}

bool changesDevice(std::string_view step)
{
    return step == "{B}" || step.rfind("Cambia a ASIO", 0) == 0 || step.rfind("Revisa el dispositivo", 0) == 0;
}
} // namespace

Advice adviceFor(const CutsSummary& s, BackendKind backend, const AdviceContext& ctx)
{
    Advice advice;
    if (s.total == 0)
    {
        advice.mode = Advice::Mode::Nothing;
        advice.text = "No hace falta tocar nada.";
        return advice;
    }
    if (s.total < kMinCutsForAdvice)
    {
        advice.mode = Advice::Mode::Observe;
        advice.text = "Con tan pocos cortes puede ser casual. Pon a cero y sigue observando antes de cambiar nada.";
        return advice;
    }
    const auto ranked = rankedCauses(s);
    const auto dominant = dominantCause(s);
    if (!dominant)
    {
        advice.mode = Advice::Mode::Nothing;
        advice.text = "No hace falta tocar nada.";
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
            std::string text = step == "{B}" ? bufferStepText(ctx) : std::string(step);
            if (changesDevice(step))
            {
                advice.pointsToDevice = true;
                if (ctx.showMode)
                    text += " Con SHOW activo no puedes cambiarlo; hazlo en el descanso.";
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
        row.text = kindName(e.kind, mac);
        if (e.kind == CutKind::Driver)
        {
            if (e.driverXruns > 1)
                row.text += " · " + std::to_string(e.driverXruns) + " avisos";
        }
        else if (e.valueMs > 0.0)
            row.text += " · " + msText(e.valueMs);
        if (!counts)
            row.text += " (no cuenta)";
        row.detail = lastDetailText(e, sampleRate);
        if (e.kind != CutKind::Driver && e.driverXruns > 0)
            row.detail += std::string(row.detail.empty() ? "" : " ") + "La tarjeta también avisó (" +
                          std::to_string(e.driverXruns) + ").";
        break;
    }
    case CutEntryType::Reset:
        row.style = HistoryRow::Style::Mark;
        row.text = "Contador puesto a cero";
        break;
    case CutEntryType::DeviceOpened:
        row.style = HistoryRow::Style::Mark;
        row.text = "Se abrió «" + e.device + "»";
        if (e.sampleRate > 0.0)
            row.text += " · " + formatSampleRateText(e.sampleRate);
        if (e.bufferSize > 0)
            row.text += " · búfer " + std::to_string(e.bufferSize);
        break;
    case CutEntryType::DeviceLost:
        row.style = HistoryRow::Style::Mark;
        row.text = "Se perdió «" + e.device + "»";
        if (!e.reason.empty())
            row.text += " (" + e.reason + ")";
        break;
    case CutEntryType::DeviceRestored:
        row.style = HistoryRow::Style::Mark;
        row.text = "Volvió «" + e.device + "»; contador a cero";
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
    log.error = error.empty() ? "No se pudo leer el historial." : error;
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
    const bool mac = isMacBackend(backend);
    std::string text = "Cortes de audio: " + std::to_string(s.total);
    if (s.since)
        text += " (" + sinceText(*s.since) + ")";
    text += "\n";
    if (!s.known)
    {
        text += "Este motor no distingue la causa de los cortes.\n";
    }
    else
    {
        for (const auto c : {Cause::Overload, Cause::Late, Cause::Driver})
            text += "- " + causeName(c, mac) + ": " + std::to_string(causeCount(s, c)) + "\n";
        text += "No cuentan: " + std::to_string(s.startup) + " al arrancar, " + std::to_string(s.interruptions) +
                " parones del sistema\n";
        if (s.last)
            text += lastText(*s.last, nowWallMs, mac) + "\n";
    }
    if (!backend.empty())
        text += "Dispositivo: " + backend + "\n";
    return text;
}
} // namespace backlinedsp::ui::cuts
