#include "backlinedsp/ui/EngineRestart.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/protocol/ProtocolServer.h"

#include <chrono>
#include <thread>

namespace backlinedsp::ui
{
AsyncRestart::~AsyncRestart()
{
    releaseThread();
}

void AsyncRestart::releaseThread()
{
    if (!thread_.joinable())
        return;
    // Si ya contestó, recogerlo es instantáneo. Si sigue esperando al motor (hasta unos segundos), se suelta: el hilo
    // sólo toca `Shared` (su promesa) y la función de la petición (sin capturas de la ventana), y termina solo.
    if (future_.valid() && future_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        thread_.join();
    else
        thread_.detach();
}

void AsyncRestart::start(RestartSteps steps, const RestartOptions& options, std::int64_t nowMs)
{
    releaseThread(); // un reinicio anterior que sigue esperando no se espera: se suelta
    steps_ = std::move(steps);
    options_ = options;
    startedMs_ = nowMs;
    answered_.reset();
    running_ = true;
    if (steps_.prepare)
        steps_.prepare();
    auto shared = std::make_shared<Shared>();
    future_ = shared->reply.get_future();
    // La petición de cierre espera la respuesta del motor (hasta unos segundos): fuera del hilo de la ventana.
    thread_ = std::thread([shared, request = steps_.requestShutdown]
                          { shared->reply.set_value(request ? request() : ShutdownReply::NoEngine); });
}

std::optional<RestartReport> AsyncRestart::poll(std::int64_t nowMs)
{
    if (!running_)
        return std::nullopt;
    RestartReport report;
    const auto finish = [&](RestartOutcome outcome)
    {
        report.outcome = outcome;
        running_ = false;
        if (outcome != RestartOutcome::Restarted && steps_.abort)
            steps_.abort(); // el motor sigue donde estaba: la ventana vuelve a él
        return report;
    };
    const auto overdue = nowMs - startedMs_ >= options_.waitLock.count();

    if (!answered_)
    {
        if (future_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        {
            if (!overdue)
                return std::nullopt;
            // El motor no contestó a tiempo: no se toca nada más. El hilo sigue esperando su respuesta; se suelta al
            // destruir o al empezar otro reinicio (nunca se espera aquí: éste es el hilo de la ventana).
            report.reply = ShutdownReply::Failed;
            report.error = "no-answer";
            return finish(RestartOutcome::ShutdownFailed);
        }
        thread_.join(); // ya contestó: instantáneo
        answered_ = future_.get();
    }
    report.reply = *answered_;
    if (*answered_ != ShutdownReply::Stopped)
        return finish(RestartOutcome::ShutdownFailed);

    if (steps_.lockHeld && steps_.lockHeld())
        return overdue ? std::optional<RestartReport>(finish(RestartOutcome::StillRunning)) : std::nullopt;

    if (!steps_.launch || !steps_.launch(report.error))
        return finish(RestartOutcome::LaunchFailed);
    return finish(RestartOutcome::Restarted);
}

std::optional<ShutdownReply> AsyncRestart::lateReply()
{
    if (running_ || answered_ || !future_.valid() || !thread_.joinable())
        return std::nullopt;
    if (future_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return std::nullopt;
    thread_.join(); // ya contestó: instantáneo
    answered_ = future_.get();
    return answered_;
}

RestartReport restartEngine(const RestartSteps& steps, const RestartOptions& options)
{
    AsyncRestart restart;
    const auto begin = std::chrono::steady_clock::now();
    const auto nowMs = [&]
    { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count(); };
    restart.start(steps, options, 0);
    for (;;)
    {
        if (auto report = restart.poll(nowMs()))
            return *report;
        std::this_thread::sleep_for(options.poll);
    }
}

std::string describeRestartFailure(const RestartReport& report)
{
    switch (report.outcome)
    {
    case RestartOutcome::Restarted:
        return {};
    case RestartOutcome::ShutdownFailed:
        if (report.reply == ShutdownReply::Kept)
            return i18n::tr("app.shell.restart.reason.inUse");
        if (report.error == "no-answer")
            return i18n::tr("app.shell.restart.reason.noAnswer");
        return i18n::tr("app.shell.restart.reason.refused");
    case RestartOutcome::StillRunning:
        return i18n::tr("app.shell.restart.reason.stillRunning");
    case RestartOutcome::LaunchFailed:
        return report.error.empty() ? i18n::tr("app.shell.restart.reason.launchFailed") : report.error;
    }
    return {};
}

RestartSteps makeProductionRestartSteps(ProductionRestartHooks hooks)
{
    // La sesión abierta se recuerda al empezar (antes de despedirse) y la usa el lanzador.
    auto remembered = std::make_shared<std::filesystem::path>();
    const auto onlyIfLastUi = hooks.onlyIfLastUi;
    RestartSteps steps;
    steps.prepare = [hooks, remembered]
    {
        if (hooks.openSession)
            *remembered = hooks.openSession();
        if (hooks.disconnect)
            hooks.disconnect(); // `bye`: esta ventana no cuenta como «otra ventana» para `onlyIfLastUi`
    };
    steps.abort = [hooks]
    {
        if (hooks.reconnect)
            hooks.reconnect();
    };
    // Guarda la sesión y apaga el motor SÓLO si ninguna otra ventana lo usa. Sin capturas: corre en otro hilo.
    steps.requestShutdown = [onlyIfLastUi] { return requestEngineShutdown(true, onlyIfLastUi); };
    steps.lockHeld = [] { return isEngineLockHeld(); };
    steps.launch = [hooks, remembered](std::string& error)
    {
        if (!hooks.launch || !hooks.launch(*remembered, error))
            return false;
        if (hooks.reconnect)
            hooks.reconnect(); // sigue al motor nuevo (lee `engine.json` en cada intento)
        return true;
    };
    return steps;
}
} // namespace backlinedsp::ui
