#pragma once

// WS-278: conversión explícita ruta <-> texto UTF-8 (en Windows `fs::path::string()` es ANSI y pierde los caracteres
// que no están en la página de códigos). Un solo sitio para el escáner, la interfaz y la carpeta de trabajo. No es API
// pública: vive en core/src.

#include <filesystem>
#include <string>

namespace backlinedsp
{
/// Ruta como texto UTF-8 (sin pérdida). @thread any @owner devuelve una copia @blocking no
inline std::string pathToUtf8(const std::filesystem::path& path)
{
    const auto utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

/// Ruta desde texto UTF-8 (sin pérdida). @thread any @owner devuelve una copia @blocking no
inline std::filesystem::path pathFromUtf8(const std::string& text)
{
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}
} // namespace backlinedsp
