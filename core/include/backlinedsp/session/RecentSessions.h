#pragma once

// WS-249 (a): lista de sesiones recientes. Vive en un archivo de la carpeta de datos (no dentro de ninguna sesión) y
// guarda las 8 últimas rutas abiertas o guardadas, la más reciente primero, cada una con el instante de su último uso.
// Sin JUCE.

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace backlinedsp
{
/// Las sesiones recientes del usuario. @thread main @owner composition root del motor (EngineImpl) @blocking sí (disco)
class RecentSessions
{
public:
    /// Cuántas rutas se recuerdan.
    static constexpr std::size_t kMaxEntries = 8;

    /// Reloj con el que se anota cuándo se usó cada ruta (los tests inyectan uno propio).
    using Clock = std::function<std::chrono::system_clock::time_point()>;

    /// `file` es el archivo de la lista (p. ej. `<datos>/recent-sessions.json`). No lo lee: llama a load().
    explicit RecentSessions(std::filesystem::path file, Clock clock = {});

    /// Lee el archivo. Ausente, ilegible o con otro formato = lista vacía (nunca lanza ni impide arrancar). Uno con
    /// contenido que no es una lista se aparta como `<archivo>.corrupto` (si ya hay uno, `.corrupto.2`, `.corrupto.3`…:
    /// nunca se pisa una copia anterior) antes de que se sobrescriba. Un archivo antiguo con rutas sueltas (sin fecha)
    /// se lee igual: esas entradas quedan sin fecha.
    void load();

    /// Pone `session` la primera (si ya estaba, sube sin duplicarse y su fecha se renueva), anota ahora como fecha de
    /// uso, recorta a kMaxEntries y guarda. Una ruta vacía no hace nada. Devuelve false si no se pudo escribir el
    /// archivo (la lista en memoria sí cambia).
    bool add(const std::filesystem::path& session);

    /// Quita la ruta (se compara como rutas, no como texto) y guarda. false si no estaba o no se pudo escribir.
    bool remove(const std::filesystem::path& session);

    /// Vacía la lista y guarda. false si no se pudo escribir.
    bool clear();

    /// Rutas en UTF-8, la más reciente primero.
    [[nodiscard]] const std::vector<std::string>& paths() const noexcept
    {
        return paths_;
    }

    /// Cuándo se abrió o guardó por última vez cada ruta (UTC, ISO 8601: `2026-11-24T10:00:00Z`), en el mismo orden y
    /// con el mismo tamaño que paths(). Cadena vacía = sin fecha (entrada de un archivo antiguo): no se inventa.
    [[nodiscard]] const std::vector<std::string>& usedAt() const noexcept
    {
        return usedAt_;
    }

    /// Instante → `YYYY-MM-DDTHH:MM:SSZ` (UTC, a segundos).
    [[nodiscard]] static std::string toIsoUtc(std::chrono::system_clock::time_point time);

    /// ¿Son la misma ruta? Normalizada (`..`, `.`, barra final, relativa) y, en Windows, sin distinguir mayúsculas.
    /// No toca el disco.
    [[nodiscard]] static bool samePath(const std::filesystem::path& a, const std::filesystem::path& b);

    /// Ruta ⇄ texto UTF-8 (el formato del archivo y del protocolo).
    [[nodiscard]] static std::string toUtf8(const std::filesystem::path& path);
    [[nodiscard]] static std::filesystem::path fromUtf8(const std::string& text);

private:
    bool save() const;
    void erasePath(const std::filesystem::path& session);

    std::filesystem::path file_;
    std::vector<std::string> paths_;
    std::vector<std::string> usedAt_; ///< paralelo a paths_; "" = sin fecha
    Clock clock_;
};
} // namespace backlinedsp
