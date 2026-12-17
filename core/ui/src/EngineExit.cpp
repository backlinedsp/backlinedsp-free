#include "backlinedsp/ui/EngineExit.h"

#include "backlinedsp/protocol/ProtocolServer.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <thread>

namespace backlinedsp::ui
{
EngineOwnership currentEngineOwnership(bool launchedByUs)
{
    if (launchedByUs)
        return EngineOwnership::OwnLaunched;
    std::optional<std::string> role;
    if (const auto info = readDiscoveryFile())
        role = info->role;
    return decideOwnership(false, role);
}

ExitReport closeEngineOnExit(ProtocolRackSource& source, EngineProcess& process, EngineOwnership ownership,
                             const ExitOptions& options)
{
    ExitReport report;
    report.ownership = ownership;
    source.disconnect(); // `bye "ui-closed"`: el motor sabe que esto no es una caída
    if (!shouldRequestShutdown(ownership))
    {
        report.plan = ExitPlan::Leave;
        return report; // motor ajeno: sólo nos despedimos
    }

    report.reply = requestEngineShutdown(options.save, true);
    report.shutdownRequested = true;

    report.plan = planExit(ownership, report.reply);
    switch (report.plan)
    {
    case ExitPlan::Leave:
        if (process.launched())
            process.abandon(); // el motor sigue (otra ventana lo usa): ~EngineProcess no debe matarlo
        break;
    case ExitPlan::WaitThenKill:
        report.engineEnded = process.waitThenKill(options.waitChild);
        report.killedChild = !report.engineEnded;
        break;
    case ExitPlan::WaitForLock:
    {
        // No es un hijo nuestro: sólo se espera; si no suelta el lock en el plazo se deja (nunca se mata por pid).
        const auto deadline = std::chrono::steady_clock::now() + options.waitLock;
        while (isEngineLockHeld() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        report.engineEnded = !isEngineLockHeld();
        break;
    }
    }
    return report;
}

ExitReport closeEngineForRestart(ProtocolRackSource& source, EngineProcess& process)
{
    ExitReport report;
    report.plan = ExitPlan::Leave;
    source.disconnect(); // `bye "ui-closed"`
    if (process.launched())
        process.abandon();
    return report;
}
} // namespace backlinedsp::ui
