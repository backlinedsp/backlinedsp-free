#include "backlinedsp/ui/rack/EngineNotices.h"

#include <algorithm>
#include <optional>

namespace backlinedsp::ui
{
std::string textUiLost(const std::string& clock)
{
    return "La interfaz se cerr\xC3\xB3 de forma inesperada a las " + clock + ". El audio no se cort\xC3\xB3.";
}

std::string textAdoptedLive(const std::string& clock)
{
    return "BacklineDSP ya estaba sonando sin ventana desde las " + clock +
           ". Esta ventana se ha conectado a \xC3\xA9l.";
}

std::string textAdoptedHeadless()
{
    return "Conectado a un motor independiente: no se cerrar\xC3\xA1 al salir.";
}

std::string textUiLostGaveUp(int times)
{
    return "La interfaz se cerr\xC3\xB3 " + std::to_string(times) +
           " veces seguidas; el audio sigui\xC3\xB3 sonando. Si vuelve a pasar, guarda el informe de "
           "diagn\xC3\xB3stico.";
}

std::string textVersionMismatch(const std::string& engineVersion, const std::string& appVersion)
{
    return "El motor en marcha es la " + engineVersion + " y esta aplicaci\xC3\xB3n la " + appVersion + ".";
}

std::string textRestartConfirm()
{
    return "Reiniciar el motor corta el audio unos segundos.";
}

std::string textVersionMismatchForeign(const std::string& engineVersion, const std::string& appVersion)
{
    return textVersionMismatch(engineVersion, appVersion) + " Reinícialo desde donde lo lanzaste.";
}

std::string textLeaveShow()
{
    return "Sal de SHOW para reiniciar el motor.";
}

std::string textOtherWindow()
{
    return "Otra ventana está usando este motor. Ciérrala y vuelve a intentarlo.";
}

std::string textUnsavedChanges()
{
    return "Hay cambios sin guardar que no se pueden guardar aquí. Guarda la sesión con otro nombre y vuelve a "
           "intentarlo.";
}

std::string textRestarting()
{
    return "Reiniciando el motor\xE2\x80\xA6";
}

std::string textRestartFailed()
{
    return "El motor no ha vuelto a arrancar. Cierra BacklineDSP y \xC3\xA1"
           "brelo de nuevo.";
}

std::string textSessionImported(const std::string& sessionPath)
{
    const auto slash = sessionPath.find_last_of("/\\");
    const auto name = slash == std::string::npos ? sessionPath : sessionPath.substr(slash + 1);
    return "Esta sesión es de Workstage. Al guardar se creará «" + name +
           "». El archivo .wstage original no se modifica.";
}

std::optional<EngineNoticePlan> planDataNotice(const std::string& code, const std::string& message, bool warning,
                                               EngineNoticeMemory& memory)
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
    plan.text = message;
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
