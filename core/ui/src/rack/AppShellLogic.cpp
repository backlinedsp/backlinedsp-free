#include "backlinedsp/ui/rack/AppShellLogic.h"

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
        view.title = "Iniciando BacklineDSP";
        view.detail = "Arrancando el motor de audio\xE2\x80\xA6";
        break;
    case ShellPhase::Reconnecting:
        view.kind = NoticeKind::Warning;
        view.title = "Reconectando, el audio sigue";
        break;
    case ShellPhase::Lost:
        view.kind = NoticeKind::Error;
        view.actionLabel = inputs.hasState ? "Relanzar motor" : "Reintentar";
        if (inputs.hasState)
        {
            view.title = "Motor perdido";
            view.detail = "El motor no responde; el audio puede haberse detenido.";
        }
        else
        {
            view.title = "El motor no arranc\xC3\xB3";
            view.detail = "No hay respuesta del motor de audio.";
        }
        break;
    case ShellPhase::Failed:
        view.kind = NoticeKind::Error;
        view.actionLabel = inputs.hasState ? "Relanzar motor" : "Reintentar";
        view.title = inputs.hasState ? "Motor detenido" : "El motor no arranc\xC3\xB3";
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
    const std::string name = in.sessionName.empty() ? "La sesión" : "«" + in.sessionName + "»";
    std::string unsaved;
    if (in.dirty)
        unsaved = name + " tiene cambios sin guardar.";
    if (in.dirty && !in.hasPath && canSave)
        unsaved += " Aún no tiene archivo: te pedirá el nombre y la carpeta."; // WS-249 (b), S3
    else if (in.dirty && in.readOnly && canSave)
        unsaved += " Es de una versión más nueva: se guardará con otro nombre.";
    if (in.dirty && !canSave)
        unsaved += " Se perdió el enlace con el motor: ahora no se puede guardar.";

    if (in.showMode)
    {
        view.title = "Modo SHOW activo";
        view.detail = "Cerrar ahora detiene el audio del show.";
        if (in.dirty)
            view.detail += " " + unsaved;
        view.kind = NoticeKind::Error;
    }
    else
    {
        view.title = "¿Guardar los cambios antes de salir?";
        view.detail = unsaved;
    }

    if (in.dirty)
    {
        if (canSave)
            view.choices.push_back({CloseAction::SaveAndQuit, "Guardar y salir"});
        view.choices.push_back({CloseAction::DiscardAndQuit, "Salir sin guardar"});
    }
    else
    {
        view.choices.push_back({CloseAction::Quit, "Salir"});
    }
    view.choices.push_back({CloseAction::Cancel, "Cancelar"});
    // La opción segura: en SHOW, no cerrar; si no, guardar (o, sin poder guardar, no cerrar).
    view.focus = (in.showMode || !canSave || !in.dirty) ? view.choices.size() - 1 : 0;
    return view;
}

CloseView describeSaving(bool closing)
{
    CloseView view;
    view.confirm = true;
    view.kind = NoticeKind::Info;
    view.title = "Guardando la sesión…";
    view.detail = closing ? "Se cerrará en cuanto el motor termine." : "Seguirá en cuanto el motor termine.";
    return view;
}

CloseView describeSaveFailure(const std::string& message, const std::string& discardLabel)
{
    CloseView view;
    view.confirm = true;
    view.kind = NoticeKind::Error;
    view.title = "No se pudo guardar la sesión";
    view.detail = message.empty() ? "El motor no pudo guardar." : message;
    view.choices = {{CloseAction::SaveAndQuit, "Reintentar"},
                    {CloseAction::DiscardAndQuit, discardLabel},
                    {CloseAction::Cancel, "Cancelar"}};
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
        name = "Sesión";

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
    spec.openFilterName = "Sesiones de BacklineDSP (.backline)";
    return spec;
}

std::string windowTitle(const std::string& product, const std::string& version)
{
    const std::string name = product.empty() ? "BacklineDSP" : product;
    return version.empty() ? name : name + " " + version;
}
} // namespace backlinedsp::ui
