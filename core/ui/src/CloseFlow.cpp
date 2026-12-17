#include "backlinedsp/ui/CloseFlow.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/AppShellLogic.h"
#include "backlinedsp/ui/rack/RackLogic.h"

namespace backlinedsp::ui
{
namespace
{
const char* commandTypeOf(SessionRequestKind kind)
{
    switch (kind)
    {
    case SessionRequestKind::New:
        return "session.new";
    case SessionRequestKind::OpenPath:
    case SessionRequestKind::Open:
        return "session.load";
    case SessionRequestKind::Revert:
        return "session.revert";
    case SessionRequestKind::Save:
    case SessionRequestKind::SaveAs:
        return "session.save";
    }
    return "";
}

std::string reasonOf(const CommandOutcome& outcome)
{
    // WS-334 (2b): el texto del error compuesto con `error.args`; la decisión de si hay texto sigue con `message`.
    return outcome.message.empty() ? describeResult(outcome.result) : errorTextOf(outcome);
}

/// WS-308 (X5): lo mismo con su procedencia: el mensaje del motor es un dato; `describeResult` es del catálogo.
SessionReason sessionReasonOf(const CommandOutcome& outcome)
{
    return outcome.message.empty() ? SessionReason::catalog(describeResult(outcome.result))
                                   : SessionReason(errorTextOf(outcome));
}
} // namespace

CloseFlow::CloseFlow(IRackSource& source, AppShell& shell, std::function<void(bool)> quit, std::string documentsDir)
    : source_(source), shell_(shell), gate_(shell.dialogGate()), quit_(std::move(quit)),
      documentsDir_(std::move(documentsDir))
{
    // Cancelar el panel (botón o Esc) no llega por `onCloseAction`: lo que esperaba la pregunta se olvida aquí.
    shell_.onCloseCancelled = [this]
    {
        pending_.reset();
        saving_ = false;
        settle();
    };
    // Cerrar la ventana mientras había otra pregunta abierta (p. ej. «¿Guardar antes de abrir otra sesión?»): la
    // pregunta de cerrar manda y lo pendiente se olvida.
    shell_.onCloseRequested = [this] { pending_.reset(); };
    // Cerrar la ventana con un diálogo del sistema abierto (de sesión, del informe o de Ajustes: la guarda es una sola,
    // `SystemDialogGate`): el cierre espera a que el diálogo termine (no se puede cerrar un diálogo nativo desde fuera
    // y nunca debe haber dos a la vez); al terminar se atiende (`settle`).
    shell_.sessionFlowBusy = [this] { return busy(); };
    shell_.deferClose = [this]
    {
        if (!gate_->open())
            return false;
        closeDeferred_ = true;
        return true;
    };
    gate_->onReleased = [this] { settle(); }; // un diálogo ajeno al flujo (Ajustes, informe) terminó
}

CloseFlow::~CloseFlow()
{
    *alive_ = false;
    shell_.onCloseCancelled = {};
    shell_.onCloseRequested = {};
    shell_.deferClose = {};
    shell_.sessionFlowBusy = {};
    gate_->onReleased = {};
}

void CloseFlow::setDialogs(Dialogs dialogs)
{
    dialogs_ = std::move(dialogs);
}

SessionContext CloseFlow::context() const
{
    const auto& state = source_.state();
    return sessionContextOf(state, state.connection == ConnectionStatus::Connected);
}

void CloseFlow::problem(const std::string& text)
{
    shell_.showSessionProblem(text);
}

bool CloseFlow::busy() const noexcept
{
    return dialogOpen_ || gate_->open() || saving_ || pending_.has_value();
}

bool CloseFlow::commandInFlight() const
{
    if (saveKind_ == SaveKind::None && awaiting_.empty())
        return false;
    if (source_.state().connection != ConnectionStatus::Connected)
        return false; // la respuesta ya no va a llegar
    return std::chrono::steady_clock::now() - inFlightSince_ < inFlightLimit_;
}

void CloseFlow::settle()
{
    if (closeDeferred_ && !dialogOpen_ && !gate_->open() && !saving_ && saveKind_ == SaveKind::None)
    {
        // El cierre que llegó con un diálogo abierto manda sobre lo demás: la app se está cerrando.
        closeDeferred_ = false;
        deferredExternal_.clear();
        shell_.requestClose();
        return;
    }
    if (!busy() && !closeDeferred_ && !deferredExternal_.empty())
    {
        const auto path = std::move(deferredExternal_);
        deferredExternal_.clear();
        openExternal(path);
    }
}

void CloseFlow::afterDialog()
{
    settle();
}

void CloseFlow::handle(CloseAction action)
{
    if (dialogOpen_ || gate_->open())
        return; // con un diálogo del sistema abierto nada del panel actúa (no se pisa lo pendiente)
    switch (action)
    {
    case CloseAction::Quit:
        quit_(true);
        break;
    case CloseAction::DiscardAndQuit:
        saving_ = false;
        if (pending_)
        {
            // «No guardar» antes de abrir otra sesión: se sigue con lo pedido sin guardar y sin salir.
            const auto request = *pending_;
            pending_.reset();
            shell_.hideClosePanel();
            execute(request);
            settle();
        }
        else
        {
            quit_(false);
        }
        break;
    case CloseAction::Cancel:
        saving_ = false;
        pending_.reset();
        settle();
        break;
    case CloseAction::SaveAndQuit:
        beginPanelSave();
        break;
    }
}

// ---- Guardar --------------------------------------------------------------------------------------------------------

std::string CloseFlow::suggestedSavePath() const
{
    const auto& state = source_.state();
    if (!state.sessionPath.empty())
        return state.sessionPath;
    // WS-347: el literal del motor de una sesión sin ruta sale como «Sin título» / «Untitled» del idioma.
    return defaultSessionFilePath(documentsDir_, displaySessionName(state.showName, state.sessionPath));
}

void CloseFlow::beginPanelSave()
{
    saving_ = true;
    if (pending_)
        shell_.showSaving(false); // el texto dice que después sigue lo pedido, no que se cierra
    const auto& state = source_.state();
    if (state.sessionPath.empty() || state.sessionReadOnly)
    {
        startSaveAsDialog(); // S3: sin archivo (o de una versión más nueva) se pregunta nombre y carpeta
        return;
    }
    saveKind_ = SaveKind::InPlace;
    inFlightSince_ = std::chrono::steady_clock::now();
    const auto sent = source_.saveSession();
    if (sent != CommandResult::Ok)
    {
        saveKind_ = SaveKind::None;
        fail(sent == CommandResult::Invalid ? i18n::tr("app.shell.close.noLinkSave") : describeResult(sent));
    }
}

void CloseFlow::save()
{
    if (busy())
        return; // un diálogo, un guardado o una pregunta en curso: no se pisa
    const auto& state = source_.state();
    if (state.sessionPath.empty() || state.sessionReadOnly)
    {
        startSaveAsDialog();
        return;
    }
    saveKind_ = SaveKind::InPlace;
    inFlightSince_ = std::chrono::steady_clock::now();
    const auto sent = source_.saveSession();
    if (sent != CommandResult::Ok)
    {
        saveKind_ = SaveKind::None;
        problem(textSaveFailed(displaySessionName(state.showName, state.sessionPath),
                               SessionReason::catalog(sent == CommandResult::Invalid
                                                          ? i18n::tr("app.shell.session.reasonNoLink")
                                                          : describeResult(sent))));
    }
}

void CloseFlow::startSaveAsDialog()
{
    if (dialogOpen_ || gate_->open())
    {
        // nunca dos diálogos del sistema a la vez; si el panel «Guardando…» esperaba éste, vuelve la pregunta
        if (saving_)
        {
            saving_ = false;
            saveKind_ = SaveKind::None;
            shell_.restoreCloseView();
        }
        return;
    }
    if (!dialogs_.chooseSave)
    {
        if (saving_)
            fail(i18n::tr("app.shell.close.saveAsUnavailable"));
        else
            problem(i18n::tr("app.shell.close.saveAsUnavailable"));
        return;
    }
    dialogOpen_ = true;
    (void)gate_->acquire();
    const auto alive = alive_;
    const auto gate = gate_;
    dialogs_.chooseSave(suggestedSavePath(),
                        [this, alive, gate](const std::string& chosen)
                        {
                            if (!*alive)
                            {
                                gate->release(false);
                                return;
                            }
                            dialogOpen_ = false;
                            gate->release(false);
                            onSavePathChosen(chosen);
                            afterDialog();
                        });
}

void CloseFlow::onSavePathChosen(const std::string& chosen)
{
    const auto path = normalizeSessionSavePath(chosen);
    if (path.empty())
    {
        // Cancelado: no se guarda ni se sigue (ni se cierra). El panel vuelve a la pregunta que había.
        const bool wasPanel = saving_;
        saving_ = false;
        saveKind_ = SaveKind::None;
        if (wasPanel)
            shell_.restoreCloseView();
        return;
    }
    saveKind_ = SaveKind::As;
    inFlightSince_ = std::chrono::steady_clock::now();
    const auto sent = source_.saveSessionAs(path);
    if (sent != CommandResult::Ok)
    {
        saveKind_ = SaveKind::None;
        const auto text =
            sent == CommandResult::Invalid ? i18n::tr("app.shell.session.reasonNoLink") : describeResult(sent);
        if (saving_)
            fail(text);
        else
            problem(textSaveFailed(sessionFileStem(path), SessionReason::catalog(text)));
    }
}

void CloseFlow::finishPanelSave()
{
    saving_ = false;
    if (pending_)
    {
        const auto request = *pending_;
        pending_.reset();
        shell_.hideClosePanel();
        execute(request);
        settle();
    }
    else
    {
        quit_(true);
    }
}

// ---- Nueva, Abrir, Volver
// ------------------------------------------------------------------------------------------------

void CloseFlow::request(const SessionRequest& req)
{
    if (busy())
        return; // un diálogo del sistema, un guardado o una pregunta en curso: no hace nada ni pisa lo pendiente
    switch (req.kind)
    {
    case SessionRequestKind::Save:
        save();
        return;
    case SessionRequestKind::SaveAs:
        startSaveAsDialog();
        return;
    default:
        break;
    }
    const auto plan = planSessionRequest(req, context());
    switch (plan.step)
    {
    case SessionStep::Blocked:
        problem(plan.reason);
        break;
    case SessionStep::Confirm:
        pending_ = req;
        shell_.showCloseView(plan.view);
        break;
    case SessionStep::Run:
        execute(req);
        break;
    }
}

void CloseFlow::openExternal(const std::string& path)
{
    if (path.empty())
        return;
    if (busy())
    {
        deferredExternal_ = path; // la última apertura externa espera a que el flujo quede libre (`settle`)
        return;
    }
    if (!isSessionFilePath(path))
    {
        problem(textExternalOpenNotSession(path));
        return;
    }
    const SessionRequest req{SessionRequestKind::OpenPath, path};
    const auto ctx = context();
    const auto plan = planSessionRequest(req, ctx);
    if (plan.step == SessionStep::Blocked)
    {
        problem(ctx.showMode ? textExternalOpenBlockedByShow(path) : plan.reason);
        return;
    }
    request(req);
}

void CloseFlow::execute(const SessionRequest& req)
{
    switch (req.kind)
    {
    case SessionRequestKind::New:
        sendSessionCommand(req, source_.newSession());
        break;
    case SessionRequestKind::OpenPath:
        sendSessionCommand(req, source_.loadSession(req.path));
        break;
    case SessionRequestKind::Revert:
        sendSessionCommand(req, source_.revertSession());
        break;
    case SessionRequestKind::Open:
    {
        if (!dialogs_.chooseOpen)
        {
            problem(i18n::tr("app.shell.session.openUnavailable"));
            break;
        }
        if (dialogOpen_ || !gate_->acquire())
            break;
        dialogOpen_ = true;
        const auto alive = alive_;
        const auto gate = gate_;
        dialogs_.chooseOpen(sessionFileDialogSpec(documentsDir_).startDir,
                            [this, alive, gate](const std::string& chosen)
                            {
                                if (!*alive)
                                {
                                    gate->release(false);
                                    return;
                                }
                                dialogOpen_ = false;
                                gate->release(false);
                                // vacío = cancelado: no pasa nada; con un cierre de ventana en espera, el cierre manda
                                // y el archivo elegido no se abre
                                if (!chosen.empty() && !closeDeferred_)
                                    request({SessionRequestKind::OpenPath, chosen});
                                afterDialog();
                            });
        break;
    }
    case SessionRequestKind::Save:
        save();
        break;
    case SessionRequestKind::SaveAs:
        startSaveAsDialog();
        break;
    }
}

void CloseFlow::sendSessionCommand(const SessionRequest& req, CommandResult result)
{
    if (result == CommandResult::Ok)
    {
        awaiting_ = commandTypeOf(req.kind);
        inFlightSince_ = std::chrono::steady_clock::now();
        awaitingRequest_ = req;
        return; // sin aviso: el nombre, el punto y el título de la ventana son la confirmación
    }
    if (result == CommandResult::NoChange)
        return;
    const auto reason =
        result == CommandResult::Invalid ? i18n::tr("app.shell.session.reasonNoLink") : describeResult(result);
    problem(req.kind == SessionRequestKind::OpenPath
                ? textOpenFailed(req.path, SessionReason::catalog(reason))
                : textSessionActionFailed(req.kind, SessionReason::catalog(reason)));
}

// ---- Respuestas del motor
// ---------------------------------------------------------------------------------------------

bool CloseFlow::handleOutcome(const CommandOutcome& outcome)
{
    const bool consumed = consumeOutcome(outcome);
    if (consumed)
        settle();
    return consumed;
}

bool CloseFlow::consumeOutcome(const CommandOutcome& outcome)
{
    if (outcome.type == "session.save" && saveKind_ != SaveKind::None)
    {
        const auto kind = saveKind_;
        saveKind_ = SaveKind::None;
        if (outcome.result == CommandResult::Ok || outcome.result == CommandResult::NoChange)
        {
            if (saving_)
                finishPanelSave();
            return true; // sin aviso de «guardado»
        }
        // Sesión de una versión más nueva: sin ruta nueva el motor no la guarda; se ofrece «Guardar como…».
        if (kind == SaveKind::InPlace && outcome.errorCode == "session.readOnly")
        {
            startSaveAsDialog();
            return true;
        }
        if (saving_)
            fail(reasonOf(outcome));
        else
            problem(textSaveFailed(displaySessionName(source_.state().showName, source_.state().sessionPath),
                                   sessionReasonOf(outcome)));
        return true;
    }
    if (!awaiting_.empty() && outcome.type == awaiting_)
    {
        const auto request = awaitingRequest_;
        awaiting_.clear();
        if (outcome.result == CommandResult::Ok || outcome.result == CommandResult::NoChange)
            return true;
        problem(request.kind == SessionRequestKind::OpenPath
                    ? textOpenFailed(request.path, sessionReasonOf(outcome))
                    : textSessionActionFailed(request.kind, sessionReasonOf(outcome)));
        return true;
    }
    return false;
}

void CloseFlow::fail(const std::string& message)
{
    saving_ = false;
    shell_.showSaveFailure(message,
                           pending_ ? i18n::tr("app.shell.session.ask.discard") : i18n::tr("app.shell.close.discard"));
}
} // namespace backlinedsp::ui
