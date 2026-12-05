#pragma once

// Órdenes `editor.*` del protocolo sobre un PluginEditorHost (WS-014 b). Es el pegamento que necesita el motor (WS-056)
// para atender editor.open/show/hide/close con las instancias adoptadas, igual para VST3/AU y CLAP: el motor sólo
// comprueba que el nodo existe y que la instancia tiene editor y copia `error` y `data` al `result` del comando. Sin
// JUCE. No es API pública.

#include "backlinedsp/Ids.h"
#include "backlinedsp/plugins/PluginEditor.h"
#include "backlinedsp/protocol/Commands.h"
#include "backlinedsp/protocol/Messages.h"

#include <cstdint>
#include <functional>
#include <optional>

namespace backlinedsp::plugins_detail
{
/// Qué sabe el motor de un nodo. @thread main @owner valor @blocking no
struct EditorCommandContext
{
    std::function<bool(PluginId)> nodeExists; ///< el nodo existe en la sesión (si no, notFound.node)
    std::function<bool(PluginId)> hasEditor;  ///< la instancia existe y tiene editor (si no, plugin.noEditor)
    /// WS-086 (b): handle nativo de la ventana del editor como número (0 = ninguno) para `window` en el `result` de
    /// open y show. Vacío = no se publica (clientes remotos, fuera de Windows).
    std::function<std::uint64_t(PluginId)> windowHandle;
    /// WS-123: se acepta `ownerWindow` (sólo la UI local, como `window`); false = se ignora (clientes remotos: un HWND
    /// de otra máquina no significa nada aquí).
    bool ownerAllowed = false;
};

/// Resultado de una orden editor.*. @thread main @owner valor @blocking no
struct EditorCommandOutcome
{
    bool handled = false;           ///< false = no es una orden editor.* (el motor la despacha por otro camino)
    std::optional<ErrorInfo> error; ///< notFound.node o plugin.noEditor; sin valor = ok
    JsonText data; ///< {"foreground": bool} (+ "window" con windowHandle) en open y show con éxito; vacío en el resto
};

/// Aplica `command` si es editor.open, editor.show, editor.hide o editor.close. hide y close son idempotentes sobre un
/// editor ya oculto o cerrado; show sobre un editor cerrado es plugin.noEditor (hay que abrirlo antes).
/// @thread main @owner sin transferencia @blocking sí (crear o destruir el editor)
EditorCommandOutcome applyEditorCommand(PluginEditorHost& host, const Command& command,
                                        const EditorCommandContext& context);
} // namespace backlinedsp::plugins_detail
