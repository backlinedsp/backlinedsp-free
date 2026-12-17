#include "backlinedsp/ui/rack/EngineText.h"

#include "backlinedsp/i18n/I18n.h"

#include <optional>
#include <utility>

namespace backlinedsp::ui
{
/// WS-347: el literal del motor para una sesión sin ruta (`EngineImpl::publishedSessionName`, `newSession`: español,
/// sin `args`). Vive aquí, con los demás textos del motor, y no en `SessionLogic.cpp`, que no lleva texto en español
/// escrito (lint de WS-306). Declarada en `SessionLogic.h`.
std::string shownSessionName(const std::string& name, const std::string& sessionPath)
{
    if (sessionPath.empty() && name == "Sin t\xC3\xADtulo")
        return {};
    return name;
}

std::string displaySessionName(const std::string& name, const std::string& sessionPath)
{
    const auto shown = shownSessionName(name, sessionPath);
    if (shown.empty() && !name.empty())
        return i18n::tr("app.shell.session.untitled");
    return shown;
}

std::string composeEngineText(EngineTextKind kind, std::string_view code, std::string_view args,
                              std::string_view message)
{
    if (args.empty() || code.empty())
        return std::string(message);
    // i18n-keys: engine.notice.*
    // i18n-keys: engine.error.*
    // i18n-keys: engine.cause.*
    std::string key = kind == EngineTextKind::Error    ? "engine.error."
                      : kind == EngineTextKind::Status ? "engine.status."
                                                       : "engine.notice.";
    key += code;
    if (auto text = i18n::trJson(key, args))
        return std::move(*text);
    return std::string(message);
}

std::string composeStatusText(std::string_view fieldCode, std::string_view causeJson, std::string_view message)
{
    // Sin texto no hay fallo que enseñar, aunque una causa suelta (documento incoherente) diga otra cosa.
    if (message.empty() || causeJson.empty() || fieldCode.empty())
        return std::string(message);
    // i18n-keys: engine.status.*
    std::string args = R"({"cause":)";
    args += causeJson;
    args += '}';
    return composeEngineText(EngineTextKind::Status, fieldCode, args, message);
}

std::string composeStatusListItem(std::string_view fieldCode, const std::vector<std::string>& causes,
                                  const std::vector<std::string>& messages, std::size_t index)
{
    if (index >= messages.size())
        return {};
    if (causes.size() != messages.size())
        return messages[index];
    return composeStatusText(fieldCode, causes[index], messages[index]);
}
} // namespace backlinedsp::ui
