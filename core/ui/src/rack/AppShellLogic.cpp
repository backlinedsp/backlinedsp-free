#include "backlinedsp/ui/rack/AppShellLogic.h"

#include "backlinedsp/i18n/I18n.h"

#include "backlinedsp/ui/rack/RackLogic.h"

namespace backlinedsp::ui
{
ShellView describeShell(const ShellInputs& inputs)
{
    ShellView view;
    view.showRack = inputs.hasState;

    if (inputs.connection == ConnectionStatus::Connected && inputs.hasState)
    {
        view.phase = ShellPhase::Running;
        return view;
    }

    const bool failed = !inputs.launchError.empty();
    if (failed)
        view.phase = ShellPhase::Failed;
    else if (inputs.connection == ConnectionStatus::Lost)
        view.phase = ShellPhase::Lost;
    else if (inputs.hasState)
        view.phase = ShellPhase::Reconnecting;
    else
        view.phase = ShellPhase::Starting;

    view.showPanel = !inputs.hasState;
    view.showBanner = inputs.hasState;

    switch (view.phase)
    {
    case ShellPhase::Starting:
        view.kind = NoticeKind::Info;
        view.title = i18n::tr("app.shell.engine.starting.title");
        view.detail = i18n::tr("app.shell.engine.starting.detail");
        break;
    case ShellPhase::Reconnecting:
        view.kind = NoticeKind::Warning;
        view.title = i18n::tr("app.shell.engine.reconnecting");
        break;
    case ShellPhase::Lost:
        view.kind = NoticeKind::Error;
        view.actionLabel = inputs.hasState ? i18n::tr("app.shell.engine.relaunch") : i18n::tr("app.shell.action.retry");
        if (inputs.hasState)
        {
            view.title = i18n::tr("app.shell.engine.lost.title");
            view.detail = i18n::tr("app.shell.engine.lost.detail");
        }
        else
        {
            view.title = i18n::tr("app.shell.engine.notStarted.title");
            view.detail = i18n::tr("app.shell.engine.notStarted.detail");
        }
        break;
    case ShellPhase::Failed:
        view.kind = NoticeKind::Error;
        view.actionLabel = inputs.hasState ? i18n::tr("app.shell.engine.relaunch") : i18n::tr("app.shell.action.retry");
        view.title =
            inputs.hasState ? i18n::tr("app.shell.engine.stopped") : i18n::tr("app.shell.engine.notStarted.title");
        view.detail = inputs.launchError;
        break;
    case ShellPhase::Running:
        break;
    }
    return view;
}

std::optional<ShellNotice> noticeForOutcome(CommandResult result, const std::string& message)
{
    if (result == CommandResult::Ok || result == CommandResult::NoChange)
        return std::nullopt;
    ShellNotice notice;
    // Un modo SHOW activo, un límite alcanzado o una acción que aún no existe son avisos esperables; el resto, un error
    // del comando.
    notice.kind = (result == CommandResult::Locked || result == CommandResult::LimitReached ||
                   result == CommandResult::Unsupported)
                      ? NoticeKind::Warning
                      : NoticeKind::Error;
    notice.text = message.empty() ? describeResult(result) : message;
    return notice;
}

CloseView describeClose(const CloseInputs& in)
{
    CloseView view;
    if (!in.hasState || in.connection == ConnectionStatus::Lost)
        return view; // no hay nada que guardar ni a quién preguntárselo
    if (!in.dirty && !in.showMode)
        return view;

    view.confirm = true;
    const bool canSave = in.connection == ConnectionStatus::Connected;
    // Una frase completa por caso (nombre o sin nombre × qué más hay que decir), nunca trozos unidos en el código.
    std::string unsaved;
    if (in.dirty)
    {
        const std::string_view name = in.sessionName;
        const bool named = !name.empty();
        if (!canSave)
            unsaved = named ? i18n::tr("app.shell.close.unsaved.namedLinkLost", {{"name", name}})
                            : i18n::tr("app.shell.close.unsaved.unnamedLinkLost");
        else if (!in.hasPath) // WS-249 (b), S3
            unsaved = named ? i18n::tr("app.shell.close.unsaved.namedNoFile", {{"name", name}})
                            : i18n::tr("app.shell.close.unsaved.unnamedNoFile");
        else if (in.readOnly)
            unsaved = named ? i18n::tr("app.shell.close.unsaved.namedReadOnly", {{"name", name}})
                            : i18n::tr("app.shell.close.unsaved.unnamedReadOnly");
        else
            unsaved = named ? i18n::tr("app.shell.close.unsaved.named", {{"name", name}})
                            : i18n::tr("app.shell.close.unsaved.unnamed");
    }

    if (in.showMode)
    {
        view.title = i18n::tr("app.shell.close.show.title");
        view.detail = in.dirty ? i18n::tr("app.shell.close.show.detailDirty", {{"unsaved", std::string_view(unsaved)}})
                               : i18n::tr("app.shell.close.show.detail");
        view.kind = NoticeKind::Error;
    }
    else
    {
        view.title = i18n::tr("app.shell.close.save.title");
        view.detail = unsaved;
    }

    if (in.dirty)
    {
        if (canSave)
            view.choices.push_back({CloseAction::SaveAndQuit, i18n::tr("app.shell.close.saveAndQuit")});
        view.choices.push_back({CloseAction::DiscardAndQuit, i18n::tr("app.shell.close.discard")});
    }
    else
    {
        view.choices.push_back({CloseAction::Quit, i18n::tr("app.shell.close.quit")});
    }
    view.choices.push_back({CloseAction::Cancel, i18n::tr("app.shell.action.cancel")});
    // La opción segura: en SHOW, no cerrar; si no, guardar (o, sin poder guardar, no cerrar).
    view.focus = (in.showMode || !canSave || !in.dirty) ? view.choices.size() - 1 : 0;
    return view;
}

CloseView describeSaving(bool closing)
{
    CloseView view;
    view.confirm = true;
    view.kind = NoticeKind::Info;
    view.title = i18n::tr("app.shell.saving.title");
    view.detail = closing ? i18n::tr("app.shell.saving.closing") : i18n::tr("app.shell.saving.continuing");
    return view;
}

CloseView describeSaveFailure(const std::string& message, const std::string& discardLabel)
{
    CloseView view;
    view.confirm = true;
    view.kind = NoticeKind::Error;
    view.title = i18n::tr("app.shell.saveFailed.title");
    view.detail = message.empty() ? i18n::tr("app.shell.saveFailed.detail") : message;
    view.choices = {
        {CloseAction::SaveAndQuit, i18n::tr("app.shell.action.retry")},
        {CloseAction::DiscardAndQuit, discardLabel.empty() ? i18n::tr("app.shell.close.discard") : discardLabel},
        {CloseAction::Cancel, i18n::tr("app.shell.action.cancel")}};
    view.focus = 2;
    return view;
}

std::string defaultSessionFilePath(const std::string& documentsDir, const std::string& sessionName)
{
    std::string name;
    for (const char c : sessionName)
    {
        const auto u = static_cast<unsigned char>(c);
        const bool forbidden = u < 0x20 || c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' ||
                               c == '<' || c == '>' || c == '|';
        name += forbidden ? '-' : c;
    }
    const auto first = name.find_first_not_of(" .");
    const auto last = name.find_last_not_of(" .");
    name = first == std::string::npos ? std::string{} : name.substr(first, last - first + 1);
    if (name.empty())
        name = i18n::tr("app.shell.session.defaultName");

    std::string dir = documentsDir;
    while (!dir.empty() && (dir.back() == '/' || dir.back() == '\\'))
        dir.pop_back();
    return (dir.empty() ? std::string() : dir + "/") + "BacklineDSP/" + name + ".backline"; // WS-230 (b)
}

SessionFileDialogSpec sessionFileDialogSpec(const std::string& documentsDir)
{
    std::string dir = documentsDir;
    while (!dir.empty() && (dir.back() == '/' || dir.back() == '\\'))
        dir.pop_back();
    SessionFileDialogSpec spec;
    spec.startDir = (dir.empty() ? std::string() : dir + "/") + "BacklineDSP";
    spec.openFilters = "*.backline;*.wstage";
    spec.saveFilters = "*.backline";
    spec.saveExtension = ".backline";
    spec.openFilterName = i18n::tr("app.shell.dialog.sessionFilter");
    return spec;
}

std::string windowTitle(const std::string& product, const std::string& version)
{
    const std::string name = product.empty() ? "BacklineDSP" : product;
    return version.empty() ? name : name + " " + version;
}
} // namespace backlinedsp::ui
