// Órdenes editor.* del protocolo (WS-014 b): ver EditorCommands.h.

#include "plugins/EditorCommands.h"

#include "protocol/EngineTexts.h"

#include <string>
#include <type_traits>
#include <utility>
#include <variant>

namespace backlinedsp::plugins_detail
{
namespace
{
/// WS-334 (2a2): el error con el texto y los `args` de una forma de EngineTexts.
ErrorInfo errorOf(ErrorCode code, const engine_texts::EngineText& text)
{
    ErrorInfo error;
    error.code = code;
    error.message = text.message;
    error.args = text.args;
    return error;
}

JsonText foregroundData(bool foreground, PluginId id, const EditorCommandContext& context)
{
    std::string text = foreground ? R"({"foreground":true)" : R"({"foreground":false)";
    if (context.windowHandle) // WS-086 (b): sólo UI local en Windows
        if (const auto window = context.windowHandle(id); window != 0)
            text += R"(,"window":)" + std::to_string(window);
    return text + "}";
}

/// notFound.node o plugin.noEditor si no se puede actuar sobre el editor de `id`; nullopt si sí.
std::optional<ErrorInfo> checkNode(PluginId id, const EditorCommandContext& context)
{
    if (!context.nodeExists || !context.nodeExists(id))
        return errorOf(ErrorCode::NotFoundNode, engine_texts::notFoundNode(toString(id)));
    if (!context.hasEditor || !context.hasEditor(id))
        return errorOf(ErrorCode::PluginNoEditor, engine_texts::pluginNoEditorNone(toString(id)));
    return std::nullopt;
}
} // namespace

EditorCommandOutcome applyEditorCommand(PluginEditorHost& host, const Command& command,
                                        const EditorCommandContext& context)
{
    return std::visit(
        [&](const auto& c) -> EditorCommandOutcome
        {
            using T = std::decay_t<decltype(c)>;
            EditorCommandOutcome outcome;
            if constexpr (std::is_same_v<T, EditorOpen> || std::is_same_v<T, EditorShow> ||
                          std::is_same_v<T, EditorHide> || std::is_same_v<T, EditorClose>)
            {
                outcome.handled = true;
                if (auto error = checkNode(c.nodeId, context))
                {
                    outcome.error = std::move(error);
                    return outcome;
                }
                if constexpr (std::is_same_v<T, EditorOpen> || std::is_same_v<T, EditorShow>)
                {
                    if (!context.ownerAllowed && c.focus.ownerWindow != 0)
                    {
                        auto withoutOwner = c; // WS-123: el dueño sólo lo fija la UI local
                        withoutOwner.focus.ownerWindow = 0;
                        return applyEditorCommand(host, Command{std::move(withoutOwner)}, context);
                    }
                }
                if constexpr (std::is_same_v<T, EditorOpen>)
                {
                    const auto shown = host.open(c.nodeId, c.placement, c.focus);
                    if (!shown.ok)
                        outcome.error = errorOf(ErrorCode::PluginNoEditor,
                                                engine_texts::pluginNoEditorCreateFailed(toString(c.nodeId)));
                    else
                        outcome.data = foregroundData(shown.foreground, c.nodeId, context);
                }
                else if constexpr (std::is_same_v<T, EditorShow>)
                {
                    const auto shown =
                        c.placement ? host.showAt(c.nodeId, *c.placement, c.focus) : host.show(c.nodeId, c.focus);
                    if (!shown.ok)
                        outcome.error =
                            errorOf(ErrorCode::PluginNoEditor, engine_texts::pluginNoEditorNotOpen(toString(c.nodeId)));
                    else
                        outcome.data = foregroundData(shown.foreground, c.nodeId, context);
                }
                else if constexpr (std::is_same_v<T, EditorHide>)
                {
                    host.hide(c.nodeId);
                }
                else
                {
                    host.close(c.nodeId);
                }
            }
            return outcome;
        },
        command);
}
} // namespace backlinedsp::plugins_detail
