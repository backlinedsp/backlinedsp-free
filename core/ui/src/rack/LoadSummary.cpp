#include "backlinedsp/ui/rack/LoadSummary.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/EngineText.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
constexpr const char* kForeignCode = "session.foreignDataKept";

/// WS-334 (4c): el texto de una línea, en el idioma de la interfaz si el aviso trae `args`; si no, el del motor.
/// Se compone siempre con la clave de AVISO (`engine.notice.<code>`), también en las líneas de nivel Error: el motor
/// sólo manda `args` en los avisos (`reportLoadIssues`: un error es un motivo y no los lleva), así que hoy no tiene
/// efecto; si un día un error llevara `args`, habría que componerlo con la rama de causa (y mientras tanto sale el
/// texto del motor).
std::string textOf(const LoadNotice& n)
{
    return composeEngineText(EngineTextKind::Notice, n.code, n.args, n.message);
}

/// Etiqueta de lo que PASÓ con una línea del detalle («ERROR», «FALTA», «CORREGIDO»…), en el idioma actual.
std::string labelOf(DetailKind kind)
{
    switch (kind)
    {
    case DetailKind::Error:
        return i18n::tr("app.shell.loadSummary.tag.error");
    case DetailKind::Missing:
        return i18n::tr("app.shell.loadSummary.tag.missing");
    case DetailKind::Discarded:
        return i18n::tr("app.shell.loadSummary.tag.discarded");
    case DetailKind::Kept:
        return i18n::tr("app.shell.loadSummary.tag.kept");
    case DetailKind::OtherVersion:
        return i18n::tr("app.shell.loadSummary.tag.otherVersion");
    case DetailKind::Corrected:
        break;
    }
    return i18n::tr("app.shell.loadSummary.tag.corrected");
}
} // namespace

DetailKind outcomeOf(const std::string& code)
{
    // Códigos de `SessionIo.cpp` (avisos de carga Warning); lo que dice cada mensaje del motor decide la categoría.
    static const char* const kKept[] = {"session.unknownChannelKind", "session.unknownBusRole",
                                        "session.unknownTrigger", "session.newerSchema"};
    static const char* const kDiscarded[] = {
        "session.danglingReference", "session.busHasInput",        "session.invalidBusRole",
        "session.invalidRouting",    "session.routingCycle",       "session.invalidColor",
        "session.invalidControl",    "session.badLatencyBudget",   "session.pluginStateEncoding",
        "session.pluginStateHash",   "session.chainOutGainRetired"};
    for (const auto* k : kKept)
        if (code == k)
            return DetailKind::Kept;
    for (const auto* d : kDiscarded)
        if (code == d)
            return DetailKind::Discarded;
    return DetailKind::Corrected;
}

std::string summaryText(const LoadReport& r)
{
    // Cada parte lleva su plural por `count`; la lista («A, B y C» / «A, B and C») la une la biblioteca.
    std::vector<std::string> parts;
    if (r.corrected > 0)
        parts.push_back(i18n::tr("app.shell.loadSummary.corrected", {{"count", r.corrected}}));
    if (r.missing > 0)
        parts.push_back(i18n::tr("app.shell.loadSummary.missing", {{"count", r.missing}}));
    if (r.errors > 0)
        parts.push_back(i18n::tr("app.shell.loadSummary.errors", {{"count", r.errors}}));
    const auto name = std::string_view(r.sessionName);
    if (parts.empty() && !r.foreign)
        return {};
    if (parts.empty())
        return r.sessionName.empty() ? i18n::tr("app.shell.loadSummary.summary.foreignOnly.generic")
                                     : i18n::tr("app.shell.loadSummary.summary.foreignOnly.named", {{"name", name}});
    if (r.foreign)
        parts.push_back(i18n::tr("app.shell.loadSummary.foreign"));
    const auto list = i18n::list(parts);
    return r.sessionName.empty()
               ? i18n::tr("app.shell.loadSummary.summary.generic", {{"parts", std::string_view(list)}})
               : i18n::tr("app.shell.loadSummary.summary.named", {{"name", name}, {"parts", std::string_view(list)}});
}

std::string detailsTitle(const LoadReport& r)
{
    return r.sessionName.empty()
               ? i18n::tr("app.shell.loadSummary.opening.generic")
               : i18n::tr("app.shell.loadSummary.opening.named", {{"name", std::string_view(r.sessionName)}});
}

std::string copyText(const LoadReport& r, const std::string& dateText)
{
    const auto title = detailsTitle(r);
    std::string out = i18n::tr("app.shell.loadSummary.copy.header",
                               {{"title", std::string_view(title)}, {"date", std::string_view(dateText)}}) +
                      "\n";
    for (const auto& line : r.lines)
        out += i18n::tr("app.shell.loadSummary.copy.line",
                        {{"label", std::string_view(line.label)}, {"text", std::string_view(line.text)}}) +
               "\n";
    return out;
}

void LoadTracker::beginLoad()
{
    ++serial_;
    notices_.clear();
    pendingSession_ = false;
}

bool LoadTracker::onNotice(std::uint64_t loadId, const LoadNotice& notice)
{
    if (loadId == 0)
        return false;
    if (loadId_ != 0 && loadId < loadId_)
        return false; // de una carga anterior
    if (loadId_ != 0 && loadId > loadId_)
    {
        beginLoad();
        pendingSession_ = true; // el estado de la sesión nueva llega después de sus avisos
    }
    loadId_ = loadId;
    if (serial_ == 0)
        serial_ = 1;
    const auto same = [&](const LoadNotice& n) { return n.code == notice.code && n.message == notice.message; };
    if (std::any_of(notices_.begin(), notices_.end(), same))
        return false; // reentrega al reconectar
    notices_.push_back(notice);
    rebuild();
    return true;
}

bool LoadTracker::setSession(const std::string& sessionId, const std::string& name)
{
    bool changed = false;
    if (sessionId != sessionId_)
    {
        const bool first = sessionId_.empty();
        sessionId_ = sessionId;
        if (first)
        {
            if (serial_ == 0)
                serial_ = 1;
        }
        else if (pendingSession_)
            pendingSession_ = false; // sus avisos ya habían abierto la carga
        else
            beginLoad();
        changed = true;
    }
    if (name != report_.sessionName || changed)
    {
        report_.sessionName = name;
        rebuild();
        changed = true;
    }
    return changed;
}

bool LoadTracker::setMissing(const std::vector<MissingPlugin>& missing)
{
    if (missing == missing_)
        return false;
    missing_ = missing;
    rebuild();
    return true;
}

void LoadTracker::rebuild()
{
    const auto name = report_.sessionName;
    report_ = {};
    report_.sessionName = name;
    for (const auto& n : notices_) // los errores van los primeros
        if (n.error)
            report_.lines.push_back({DetailKind::Error, labelOf(DetailKind::Error), textOf(n)});
    for (const auto& m : missing_)
        report_.lines.push_back(
            {DetailKind::Missing, labelOf(DetailKind::Missing),
             i18n::tr("app.shell.loadSummary.missingLine",
                      {{"name", std::string_view(m.name)}, {"format", std::string_view(m.format)}})});
    for (const auto& n : notices_)
        if (n.code != kForeignCode && !n.error)
        {
            const auto kind = outcomeOf(n.code);
            report_.lines.push_back({kind, labelOf(kind), textOf(n)});
        }
    for (const auto& n : notices_)
        if (n.code == kForeignCode)
            report_.lines.push_back({DetailKind::OtherVersion, labelOf(DetailKind::OtherVersion), textOf(n)});
    for (const auto& l : report_.lines)
    {
        report_.errors += l.kind == DetailKind::Error ? 1 : 0;
        report_.missing += l.kind == DetailKind::Missing ? 1 : 0;
        report_.corrected +=
            l.kind == DetailKind::Corrected || l.kind == DetailKind::Discarded || l.kind == DetailKind::Kept ? 1 : 0;
        report_.foreign = report_.foreign || l.kind == DetailKind::OtherVersion;
    }
}
} // namespace backlinedsp::ui
