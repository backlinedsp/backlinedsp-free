#include "backlinedsp/ui/rack/EyeLogic.h"

namespace backlinedsp::ui
{
EyeStatus eyeStatusFor(const EyeInput& input) noexcept
{
    if (!input.present)
        return EyeStatus::Hidden;
    if (input.open && input.panicHidden)
        return EyeStatus::PanicHidden;
    if (input.open && input.panicOver)
        return EyeStatus::PanicOver; // WS-179 (b): antes que `Open`: hay que poder recuperarla
    if (input.open)
        return EyeStatus::Open; // siempre se puede cerrar una ventana abierta
    if (input.missing || input.unavailable)
        return EyeStatus::Unavailable;
    if (input.editorKnown && !input.hasEditor)
        return EyeStatus::NoEditor;
    return EyeStatus::Closed;
}

bool eyeEnabled(EyeStatus status) noexcept
{
    return status == EyeStatus::Closed || status == EyeStatus::Open || status == EyeStatus::PanicHidden ||
           status == EyeStatus::PanicOver;
}

EyeOrder eyeOrderFor(EyeStatus status) noexcept
{
    switch (status)
    {
    case EyeStatus::Closed:
        return EyeOrder::Open;
    case EyeStatus::Open:
        return EyeOrder::Close;
    case EyeStatus::PanicHidden:
    case EyeStatus::PanicOver:
        return EyeOrder::Recover;
    case EyeStatus::Hidden:
    case EyeStatus::NoEditor:
    case EyeStatus::Unavailable:
        break;
    }
    return EyeOrder::None;
}

const char* eyeHelpId(EyeStatus status) noexcept
{
    switch (status)
    {
    case EyeStatus::NoEditor:
        return "plugin.eye-noeditor";
    case EyeStatus::Unavailable:
        return "plugin.eye-unavailable";
    case EyeStatus::PanicHidden:
        return "plugin.eye-panic-hidden";
    case EyeStatus::PanicOver:
        return "plugin.eye-panic-over";
    case EyeStatus::Hidden:
    case EyeStatus::Closed:
    case EyeStatus::Open:
        break;
    }
    return "plugin.eye";
}

std::string eyeAccessibleName(EyeStatus status, const std::string& pluginName)
{
    switch (status)
    {
    case EyeStatus::Open:
        return "Cerrar la ventana flotante de " + pluginName;
    case EyeStatus::NoEditor:
        return "Ver " + pluginName + " (sin editor propio)";
    case EyeStatus::Unavailable:
        return "Ver " + pluginName + " (no disponible)";
    case EyeStatus::PanicOver:
        return "Apartar la ventana de " + pluginName + " (está sobre PÁNICO, SHOW o los cues)";
    case EyeStatus::PanicHidden:
        return "Recolocar y mostrar la ventana de " + pluginName + " (se ocultó por tapar PÁNICO)";
    case EyeStatus::Closed:
    case EyeStatus::Hidden:
        break;
    }
    return "Ver " + pluginName + " en una ventana flotante";
}

int eyeTextMin(int textMin) noexcept
{
    return textMin * 5 / 8;
}

bool eyeFitsCard(int textRoom, int textMin) noexcept
{
    return textRoom >= eyeTextMin(textMin);
}
} // namespace backlinedsp::ui
