#pragma once

// WS-051 (b): lógica pura del informe de diagnóstico exportable (sin JUCE ni red): el aviso de privacidad, los textos
// del toast, la carpeta de una ruta, el nombre sugerido para "Guardar como…" y el análisis de las respuestas del motor
// (`diagnostics.save` -> {path, bytes, format}; `diagnostics.report` -> {format, text}). Probada sin ventanas.

#include "backlinedsp/ui/rack/RackState.h"

#include <ctime>
#include <string>
#include <string_view>

namespace backlinedsp::ui
{
/// Aviso que acompaña a todo botón de exportar: lo que el informe lleva y no es del instrumento. Pura.
[[nodiscard]] std::string diagnosticsPrivacyNotice();

/// Etiquetas de los botones (las mismas en I/O, Ajustes y remoto). Puras.
[[nodiscard]] std::string diagnosticsExportLabel();     ///< "Exportar informe de diagnóstico"
[[nodiscard]] std::string diagnosticsSaveAsLabel();     ///< "Guardar como…"
[[nodiscard]] std::string diagnosticsOpenFolderLabel(); ///< "Abrir carpeta"

/// Nombre sugerido: `backlinedsp-AAAAMMDD-HHMMSS.md` (`.json` con `json`). Pura: la hora se inyecta.
[[nodiscard]] std::string suggestedDiagnosticsFileName(const std::tm& when, bool json = false);

/// Carpeta que contiene el archivo (sin la barra final; acepta `/` y `\`). Vacía si la ruta no tiene carpeta. Pura.
[[nodiscard]] std::string diagnosticsFolderOf(const std::string& path);

/// Texto del toast cuando el guardado salió bien: "Informe guardado en <ruta>". Pura.
[[nodiscard]] std::string describeDiagnosticsSaved(const DiagnosticsState& state);
/// Texto del aviso si falló: "No se pudo exportar el informe: <motivo>". Pura.
[[nodiscard]] std::string describeDiagnosticsFailure(const DiagnosticsState& state);

/// Respuesta de `diagnostics.save`; `false` si no trae una ruta. Rellena path, bytes y format.
[[nodiscard]] bool parseDiagnosticsSaved(std::string_view json, DiagnosticsState& out);
/// Respuesta de `diagnostics.report`; `false` si no trae `text`. Rellena text y format.
[[nodiscard]] bool parseDiagnosticsReport(std::string_view json, DiagnosticsState& out);
} // namespace backlinedsp::ui
