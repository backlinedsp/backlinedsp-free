#pragma once

// WS-278: carpeta de trabajo del producto para sus archivos temporales (selftest, lista del escáner, reserva de
// Discovery). No es API pública: vive en core/src.

#include <filesystem>
#include <string>

namespace backlinedsp
{
/// Carpeta donde el producto crea sus archivos de trabajo temporales.
///   - Si `BACKLINEDSP_SCRATCH_DIR` (o su alias `WORKSTAGE_SCRATCH_DIR`) está definida y no vacía, es esa carpeta; si
///   no
///     existe se intenta crear. Es una opción del producto: no se restringe a rutas del repositorio.
///   - Si no está definida, o la carpeta no existe y no se puede crear, es la carpeta temporal del sistema
///   (comportamiento
///     de siempre). Nunca aborta: en la caída deja una línea en `*note` si se pasa, o en stderr si no.
/// El producto sólo borra lo que creó él en esa ejecución, esté donde esté la carpeta. @thread any (no el de audio)
/// @owner devuelve una copia @blocking sí (E/S de disco)
/// `fallback` es la carpeta de siempre del llamador si no se usa la variable (vacía = `temp_directory_path()`); la
/// interfaz pasa la de JUCE para no cambiar nada en macOS.
std::filesystem::path scratchDirectory(std::string* note = nullptr, const std::filesystem::path& fallback = {});
} // namespace backlinedsp
