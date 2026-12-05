#pragma once

// Raíces simbólicas de rutas de plugins (ADR-0004 §4): "$VST3/Foo.vst3", "$CLAP_USER/Bar.clap", "$SESSION/ir.wav".
// Separador "/" siempre en el archivo. No es API pública: vive en core/src.

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace backlinedsp::session_detail
{
/// Raíz simbólica (sin "$") -> carpeta real en esta máquina.
using PathRootMap = std::map<std::string, std::filesystem::path, std::less<>>;

/// Raíces por defecto de la plataforma (VST3, VST3_USER, CLAP, CLAP_USER). `SESSION` la añade quien conoce la
/// carpeta de la sesión.
PathRootMap defaultPathRoots();

/// "$VST3/Foo.vst3" -> ruta real. nullopt si la raíz es desconocida, la ruta no empieza por "$" o intenta salir de la
/// raíz con "..".
std::optional<std::filesystem::path> resolveSymbolicPath(std::string_view symbolic, const PathRootMap& roots);

/// Ruta real -> simbólica con la raíz más específica que la contiene; nullopt si ninguna la contiene.
std::optional<std::string> toSymbolicPath(const std::filesystem::path& absolute, const PathRootMap& roots);
} // namespace backlinedsp::session_detail
