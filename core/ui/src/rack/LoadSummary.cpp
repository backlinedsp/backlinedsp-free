#include "backlinedsp/ui/rack/LoadSummary.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
constexpr const char* kForeignCode = "session.foreignDataKept";

std::string sessionLabel(const LoadReport& r)
{
    return r.sessionName.empty() ? std::string("la sesión") : "«" + r.sessionName + "»";
}

/// «Al abrir «X»» / «Al abrir la sesión»: la frase siempre empieza por «Al abrir».
std::string openingLabel(const LoadReport& r)
{
    return "Al abrir " + sessionLabel(r);
}

const char* labelOf(DetailKind kind)
{
    switch (kind)
    {
    case DetailKind::Error:
        return "ERROR";
    case DetailKind::Missing:
        return "FALTA";
    case DetailKind::Discarded:
        return "DESCARTADO";
    case DetailKind::Kept:
        return "CONSERVADO";
    case DetailKind::OtherVersion:
        return "OTRA VERSIÓN";
    case DetailKind::Corrected:
        break;
    }
    return "CORREGIDO";
}

std::string joinParts(const std::vector<std::string>& parts)
{
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        if (i > 0)
            out += i + 1 == parts.size() ? " y " : ", ";
        out += parts[i];
    }
    return out;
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
    std::vector<std::string> parts;
    if (r.corrected > 0)
        parts.push_back(r.corrected == 1 ? "se corrigió 1 cosa"
                                         : "se corrigieron " + std::to_string(r.corrected) + " cosas");
    if (r.missing > 0)
        parts.push_back(r.missing == 1 ? "falta 1 plugin" : "faltan " + std::to_string(r.missing) + " plugins");
    if (r.errors > 0)
        parts.push_back(r.errors == 1 ? "hay 1 error" : "hay " + std::to_string(r.errors) + " errores");
    if (parts.empty() && !r.foreign)
        return {};
    if (parts.empty())
        return openingLabel(r) + " hay cosas de otra versión.";
    if (r.foreign)
        parts.push_back("trae cosas de otra versión");
    return openingLabel(r) + " " + joinParts(parts) + ".";
}

std::string detailsTitle(const LoadReport& r)
{
    return openingLabel(r);
}

std::string copyText(const LoadReport& r, const std::string& dateText)
{
    std::string out = detailsTitle(r) + " · " + dateText + "\n";
    for (const auto& line : r.lines)
        out += line.label + ": " + line.text + "\n";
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
            report_.lines.push_back({DetailKind::Error, "ERROR", n.message});
    for (const auto& m : missing_)
        report_.lines.push_back({DetailKind::Missing, "FALTA",
                                 "Falta " + m.name + " (" + m.format + "); se conservan su estado y sus parámetros"});
    for (const auto& n : notices_)
        if (n.code != kForeignCode && !n.error)
        {
            const auto kind = outcomeOf(n.code);
            report_.lines.push_back({kind, labelOf(kind), n.message});
        }
    for (const auto& n : notices_)
        if (n.code == kForeignCode)
            report_.lines.push_back({DetailKind::OtherVersion, "OTRA VERSIÓN", n.message});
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
