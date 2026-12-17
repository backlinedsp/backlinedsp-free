#include "backlinedsp/ui/rack/EngineNotices.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/EngineText.h"

#include <algorithm>
#include <optional>

namespace backlinedsp::ui
{
// WS-334 (2b): los textos fijos de la interfaz salen del catálogo de la app (`app.shell.engine.notice.*` y
// `app.shell.restart.*`, éste para los del reinicio, 2a3); el español es el de siempre, carácter a carácter. Hilo de
// mensajes (ADR-0019 §2).
std::string textUiLost(const std::string& clock)
{
    return i18n::tr("app.shell.engine.notice.uiLost", {{"time", std::string_view(clock)}});
}

std::string textAdoptedLive(const std::string& clock)
{
    return i18n::tr("app.shell.engine.notice.adoptedLive", {{"time", std::string_view(clock)}});
}

std::string textAdoptedHeadless()
{
    return i18n::tr("app.shell.engine.notice.adoptedHeadless");
}

std::string textUiLostGaveUp(int times)
{
    return i18n::tr("app.shell.engine.notice.uiLostGaveUp", {{"times", times}});
}

std::string textVersionMismatch(const std::string& engineVersion, const std::string& appVersion)
{
    return i18n::tr("app.shell.engine.notice.versionMismatch",
                    {{"engine", std::string_view(engineVersion)}, {"app", std::string_view(appVersion)}});
}

std::string textRestartConfirm()
{
    return i18n::tr("app.shell.restart.cutsAudio");
}

std::string textVersionMismatchForeign(const std::string& engineVersion, const std::string& appVersion)
{
    return i18n::tr("app.shell.engine.notice.versionMismatchForeign",
                    {{"engine", std::string_view(engineVersion)}, {"app", std::string_view(appVersion)}});
}

std::string textLeaveShow()
{
    return i18n::tr("app.shell.restart.leaveShow");
}

std::string textOtherWindow()
{
    return i18n::tr("app.shell.restart.otherWindow");
}

std::string textUnsavedChanges()
{
    return i18n::tr("app.shell.restart.unsavedChanges");
}

std::string textRestarting()
{
    return i18n::tr("app.shell.restart.progress");
}

std::string textRestartFailed()
{
    return i18n::tr("app.shell.restart.didNotStart");
}

std::string textSessionImported(const std::string& sessionPath)
{
    const auto slash = sessionPath.find_last_of("/\\");
    const auto name = slash == std::string::npos ? sessionPath : sessionPath.substr(slash + 1);
    return i18n::tr("app.shell.engine.notice.sessionImported", {{"name", std::string_view(name)}});
}

std::optional<EngineNoticePlan> planDataNotice(const std::string& code, const std::string& message, bool warning,
                                               EngineNoticeMemory& memory, std::string_view args)
{
    if (code.rfind("data.migrat", 0) != 0 || message.empty())
        return std::nullopt;
    if (std::find(memory.dataShown.begin(), memory.dataShown.end(), code) != memory.dataShown.end())
        return std::nullopt;
    memory.dataShown.push_back(code);
    EngineNoticePlan plan;
    plan.kind = EngineNoticeKind::DataMigration;
    plan.key = kKeyDataMigration;
    plan.warning = warning;
    plan.text = composeEngineText(EngineTextKind::Notice, code, args, message);
    return plan;
}

SessionImportDecision planSessionImportNotice(const std::string& sessionId, const std::string& importedFrom,
                                              const std::string& sessionPath, EngineNoticeMemory& memory)
{
    SessionImportDecision out;
    if (importedFrom.empty())
    {
        memory.importShown.clear();
        out.clear = true;
        return out;
    }
    const auto key = sessionId + "|" + importedFrom;
    if (memory.importShown == key)
        return out;
    memory.importShown = key;
    EngineNoticePlan plan;
    plan.kind = EngineNoticeKind::SessionImport;
    plan.key = kKeySessionImport;
    plan.warning = false; // informativo: no es un problema
    plan.text = textSessionImported(sessionPath);
    out.show = std::move(plan);
    return out;
}

bool sameVersion(const std::string& a, const std::string& b)
{
    const auto base = [](const std::string& v) { return v.substr(0, v.find('+')); };
    return base(a) == base(b);
}

std::optional<EngineNoticePlan> planVersionNotice(const EngineNoticeInputs& in)
{
    if (in.engineVersion.empty() || in.appVersion.empty() || sameVersion(in.engineVersion, in.appVersion))
        return std::nullopt;
    EngineNoticePlan plan;
    plan.kind = EngineNoticeKind::VersionMismatch;
    plan.key = "engine.version";
    plan.warning = true;
    if (!in.restartable) // un motor que no es de esta aplicación (--headless): no se cierra ni se lanza desde aquí
        plan.text = textVersionMismatchForeign(in.engineVersion, in.appVersion);
    else if (in.showMode)
    {
        plan.text = textVersionMismatch(in.engineVersion, in.appVersion) + " " + textLeaveShow();
        plan.action = kActionRestartEngine;
        plan.actionEnabled = false;
    }
    else
    {
        plan.text = textVersionMismatch(in.engineVersion, in.appVersion);
        plan.action = kActionRestartEngine;
    }
    return plan;
}

std::vector<EngineNoticePlan> planEngineNotices(const EngineNoticeInputs& in, EngineNoticeMemory& memory)
{
    std::vector<EngineNoticePlan> out;
    if (!in.connected)
        return out;
    const auto clock = [&](std::int64_t ms) { return in.clockText ? in.clockText(ms) : std::string{}; };
    const auto& loss = in.lifecycle.uiLoss;

    // V1 / V3: una vez por `uiLoss.id`.
    if (loss && memory.lossShown != loss->id)
    {
        memory.lossShown = loss->id;
        EngineNoticePlan plan;
        plan.key = "ui.loss";
        if (loss->gaveUp)
        {
            plan.kind = EngineNoticeKind::UiLostGaveUp;
            plan.text = textUiLostGaveUp(loss->relaunches);
            plan.action = kActionSaveReport;
        }
        else
        {
            plan.kind = EngineNoticeKind::UiLost;
            plan.text = textUiLost(clock(loss->wallTimeMs));
        }
        out.push_back(std::move(plan));
    }

    // V2: sólo al adoptar un motor que ya estaba en marcha, y una sola vez por conexión. Si sale V1 o V3 no sale V2:
    // dicen lo mismo (la ventana relanzada adopta el motor que registró la caída).
    if (in.adopted && !memory.adoptionHandled)
    {
        memory.adoptionHandled = true;
        if (out.empty() && loss)
            out.push_back(
                {EngineNoticeKind::AdoptedLive, "ui.adopted", false, textAdoptedLive(clock(loss->wallTimeMs)), {}});
        else if (out.empty() && in.lifecycle.role == "headless")
            out.push_back({EngineNoticeKind::AdoptedLive, "ui.adopted", false, textAdoptedHeadless(), {}});
    }

    // V4: sólo con versiones distintas (y conocidas).
    if (auto plan = planVersionNotice(in))
    {
        const auto pair = in.engineVersion + "|" + in.appVersion;
        if (memory.versionsShown != pair)
        {
            memory.versionsShown = pair;
            out.push_back(std::move(*plan));
        }
    }
    return out;
}
} // namespace backlinedsp::ui
