#include "backlinedsp/ui/rack/EyeLogic.h"

#include "backlinedsp/i18n/I18n.h"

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
        return i18n::tr("app.plugin.eye.close", {{"name", pluginName}});
    case EyeStatus::NoEditor:
        return i18n::tr("app.plugin.eye.noEditor", {{"name", pluginName}});
    case EyeStatus::Unavailable:
        return i18n::tr("app.plugin.eye.unavailable", {{"name", pluginName}});
    case EyeStatus::PanicOver:
        return i18n::tr("app.plugin.eye.panicOver", {{"name", pluginName}});
    case EyeStatus::PanicHidden:
        return i18n::tr("app.plugin.eye.panicHidden", {{"name", pluginName}});
    case EyeStatus::Closed:
    case EyeStatus::Hidden:
        break;
    }
    return i18n::tr("app.plugin.eye.show", {{"name", pluginName}});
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
