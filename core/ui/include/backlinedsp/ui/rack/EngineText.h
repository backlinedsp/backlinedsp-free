#pragma once

// WS-334 (1b), ADR-0019 §9 (enmienda del 2026-12-10): el texto de un aviso del motor en el idioma de la interfaz.
// El motor manda `code` + `args` (JSON) y, como respaldo, `message` en español. Aquí se compone con el catálogo
// `engine.*` (`i18n::trJson`); si falta cualquier cosa —el motor es anterior y no manda `args`, el JSON es ilegible, la
// clave o la causa no existen, un marcador no tiene valor—, se muestra `message` tal cual (regla M2). Lo que viene de
// un plugin o de un driver va como argumento de texto y no se traduce. Lógica pura, sin JUCE.
// @thread message (el hilo dueño de `i18n`: el de red del protocolo sólo copia `args` como texto, WS-317)

#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
/// Canal del que viene el texto: decide el prefijo de la clave (`engine.notice.`, `engine.error.`, `engine.status.`).
enum class EngineTextKind : unsigned char
{
    Notice, ///< `notice` (fase 1)
    Error,  ///< `result.error` de una orden (fase 2)
    Status  ///< texto libre del estado (fase 3)
};

/// `args` vacío → `message`. Si no, `i18n::trJson("engine.<canal>." + code, args)` y, si falla, `message`. Nunca lanza.
[[nodiscard]] std::string composeEngineText(EngineTextKind kind, std::string_view code, std::string_view args,
                                            std::string_view message);

/// WS-334 (3b): el texto libre del ESTADO del motor (`engine.audio.lastError`, `error` de un dispositivo,
/// `engine.audio.loopback.error`, `control.lastError`) en el idioma de la interfaz. `fieldCode` es el `…Code` del campo
/// (`audio.lastError`, `audio.deviceError`, `audio.loopbackError`, `control.lastError`) y `causeJson` la causa que lo
/// acompaña, `{"code": c, "args": {…}}` (la plantilla `engine.status.<campo>` es sólo `{cause}`). Sin causa (un motor
/// anterior, o un texto del driver o del sistema), con una causa ilegible o desconocida, o si la composición falla →
/// `message` tal cual. `message` sigue siendo la identidad del texto: ninguna decisión ni deduplicación usa lo
/// compuesto.
/// @thread message (como `composeEngineText`)
[[nodiscard]] std::string composeStatusText(std::string_view fieldCode, std::string_view causeJson,
                                            std::string_view message);

/// WS-334 (4c): el elemento `index` de una lista de textos con su lista de causas en paralelo (`warnings` y
/// `warningCauses`). Si las listas no tienen el mismo tamaño, `index` no existe o la causa está vacía, el texto del
/// motor tal cual. Como `composeStatusText`, sólo para mostrar.
/// @thread message
[[nodiscard]] std::string composeStatusListItem(std::string_view fieldCode, const std::vector<std::string>& causes,
                                                const std::vector<std::string>& messages, std::size_t index);
} // namespace backlinedsp::ui
