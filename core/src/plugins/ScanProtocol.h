#pragma once

// Formato común del escáner (WS-013): JSON de PluginDescription (línea del proceso hijo y caché), firma de archivo y
// claves de ruta. No es API pública: vive en core/src. nlohmann/json solo se ve aquí y en los .cpp.

#include "backlinedsp/plugins/PluginScanner.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace backlinedsp::scan_detail
{
inline constexpr std::string_view kLinePrefix = "WSSCAN ";

/// Fecha + tamaño de un archivo o bundle: si cambia, la caché deja de valer.
struct FileSignature
{
    std::int64_t size = 0;
    std::int64_t modifiedMs = 0;
    bool exists = false;

    bool operator==(const FileSignature& other) const noexcept
    {
        return size == other.size && modifiedMs == other.modifiedMs;
    }
};

/// Fecha de archivo en milisegundos Unix (desde 1970-01-01 UTC), igual en MSVC (clock_cast) y en libc++
/// (file_clock::to_sys, WS-240). @thread any @owner valor @blocking no
std::int64_t fileTimeToUnixMs(std::filesystem::file_time_type time);

/// Firma de un archivo; para un bundle (carpeta), suma de tamaños y fecha más reciente de su contenido.
/// @thread any @owner valor @blocking sí (disco)
FileSignature fileSignature(const std::filesystem::path& file);

/// Clave de comparación de rutas: separador "/" y, en Windows, sin distinguir mayúsculas.
std::string pathKey(const std::filesystem::path& file);

std::string toUtf8(const std::filesystem::path& file);
std::filesystem::path fromUtf8(const std::string& text);

nlohmann::json descriptionToJson(const PluginDescription& description);
std::optional<PluginDescription> descriptionFromJson(const nlohmann::json& object);

std::string failureName(ScanFailure failure);
std::optional<ScanFailure> parseFailure(std::string_view name);

/// Extensión de archivo o bundle de cada formato (".vst3", ".clap", ".component"); vacío si no se escanea por archivo.
std::string extensionFor(PluginFormatId format);
std::optional<PluginFormatId> formatForFile(const std::filesystem::path& file);
} // namespace backlinedsp::scan_detail
