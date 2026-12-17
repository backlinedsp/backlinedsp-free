#pragma once

// Escritura atómica de archivos (ADR-0004 §7): `.tmp`, flush, copia `.bak` opcional y rename. No es API pública.

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace backlinedsp::session_detail
{
/// Punto de inyección de fallos para tests: simula un corte entre escribir el temporal y renombrarlo.
struct AtomicWriteFaults
{
    /// Se llama con el temporal ya escrito. Si devuelve false la escritura se abandona sin renombrar y sin limpiar el
    /// temporal, como haría un crash real.
    std::function<bool(const std::filesystem::path& tmp)> beforeRename;
};

struct AtomicWriteResult
{
    bool ok = false;
    std::string error; ///< el motivo en español (registro, CLI y clientes antiguos)
    /// WS-334 (2a3): el mismo motivo con forma, para que el cliente lo componga en su idioma
    /// (`engine_texts::causeIo(causeCode, causeDetail, error)`). `causeDetail` es el texto del sistema (no se traduce).
    std::string causeCode;
    std::string causeDetail;
};

/// Ruta del temporal de `file` ("a.wstage" -> "a.wstage.tmp").
std::filesystem::path tempPathFor(const std::filesystem::path& file);
/// Ruta de la copia de seguridad de `file` ("a.wstage" -> "a.wstage.bak").
std::filesystem::path backupPathFor(const std::filesystem::path& file);

/// Fuerza a disco el contenido de un archivo (FlushFileBuffers en Windows, fsync en POSIX). false si falla.
bool flushFileToDisk(const std::filesystem::path& file);

/// WS-193: copia `file` (que existe pero no se pudo leer) junto a él como "<nombre>.damaged-AAAAMMDD-HHMMSS" (hora
/// local; si ese nombre ya existe se añade "-2", "-3"...). Devuelve la ruta de la copia, o "" y el motivo en `error`.
std::filesystem::path copyDamagedFile(const std::filesystem::path& file, std::string& error);

/// Escribe `content` en `file` sin dejarlo nunca a medias: el destino sólo cambia con el rename final.
AtomicWriteResult writeFileAtomic(const std::filesystem::path& file, std::string_view content, bool keepBackup,
                                  const AtomicWriteFaults* faults = nullptr);
} // namespace backlinedsp::session_detail
