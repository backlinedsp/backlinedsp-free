// WS-278: ver Scratch.h.
#include "protocol/Scratch.h"

#include "protocol/Env.h"
#include "protocol/PathText.h"

#include <iostream>
#include <system_error>

namespace fs = std::filesystem;

namespace backlinedsp
{
fs::path scratchDirectory(std::string* note, const fs::path& fallback)
{
    const auto usual = [&] { return fallback.empty() ? fs::temp_directory_path() : fallback; };
    // La variable se lee SIN pérdida (UTF-16 en Windows): una carpeta con «Иван» llega con su nombre exacto.
    const fs::path dir = getAppEnvPath("BACKLINEDSP_SCRATCH_DIR");
    if (dir.empty())
        return usual();

    std::error_code ec;
    fs::create_directories(dir, ec); // si ya existe no es error
    if (!ec && fs::is_directory(dir, ec))
        return dir;

    const std::string line = "BACKLINEDSP_SCRATCH_DIR=" + pathToUtf8(dir) +
                             " no existe y no se pudo crear; se usa la carpeta temporal del sistema";
    if (note != nullptr)
        *note = line;
    else
        std::cerr << "[scratch] " << line << "\n";
    return usual();
}
} // namespace backlinedsp
