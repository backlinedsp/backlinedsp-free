#pragma once

#include "backlinedsp/ui/DesignTokens.h"

#include <string>
#include <string_view>

// WS-072 (ADR-0010, anexo B y F): identidad visual de un plugin. Funciones puras, sin
// JUCE.
namespace backlinedsp::ui
{
/// Familia (color del glifo) a partir de la categoría del catálogo (VST3 `Fx|Dynamics`, rasgos CLAP en minúsculas) y,
/// si la categoría no la decide (AU, vacía, «audio-effect»), del nombre. Instrumentos y lo demás: `Other`.
[[nodiscard]] PluginFamily pluginFamily(std::string_view category, std::string_view name) noexcept;

/// Nombre de la familia para la galería y los lectores de pantalla (UTF-8).
[[nodiscard]] const char* familyName(PluginFamily f) noexcept;

/// Dos letras en mayúsculas para el glifo. Quita del nombre el fabricante inicial y los sufijos de formato o
/// arquitectura (VST3, AU, CLAP, x64, (mono), (stereo)). Con dos palabras o más toma la inicial de las dos primeras (el
/// guion separa palabras y los números sueltos no cuentan); con una, sus dos primeras letras. «Pro-Q 4» da PQ, «TDR
/// Nova» da TN, «Comp» da CO. Trabaja sobre UTF-8; sin letras devuelve «?».
[[nodiscard]] std::string glyphText(std::string_view pluginName, std::string_view vendor);
} // namespace backlinedsp::ui
