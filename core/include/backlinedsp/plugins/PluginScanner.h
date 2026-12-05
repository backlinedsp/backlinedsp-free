#pragma once

// Catálogo y escáner de plugins (WS-013). El escaneo corre siempre en un proceso aparte (el propio ejecutable con un
// rol de escaneo) para que un plugin que crashea al cargar no tire la app. El catálogo es una caché firmada por ruta +
// fecha + tamaño, con lista negra.

#include "backlinedsp/plugins/PluginTypes.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace backlinedsp
{
/// Tiempo máximo por archivo antes de matar al proceso escáner y poner el archivo en la lista negra.
/// Ajustar tras WS-003.
inline constexpr int kScanTimeoutPerFileSeconds = 30;

/// Qué escanear. @thread main @owner valor @blocking no
struct ScanRequest
{
    std::vector<PluginFormatId> formats;           ///< vacío = todos los registrados
    std::vector<std::filesystem::path> extraPaths; ///< además de las carpetas estándar
    std::vector<std::filesystem::path> onlyFiles;  ///< si no está vacío, sólo estos (resolver el `path` de una sesión)
    /// Ignora la caché, no la lista negra. Además (WS-089), con carpetas (sin `onlyFiles`) y sin cancelar, el catálogo
    /// se reconstruye sólo con lo encontrado en las carpetas estándar más `extraPaths`: los plugins de carpetas
    /// quitadas desaparecen y la lista negra conserva sólo archivos que siguen existiendo. Con `formats` no vacío sólo
    /// se purgan esos formatos. El escaneo incremental (false) nunca purga por carpeta.
    bool rescanAll = false;
};

/// Carpeta estándar de un formato que escanea el motor (WS-089), tal como se publica en `state.full.scanner.roots`.
/// @thread main @owner valor @blocking no
struct ScanRoot
{
    PluginFormatId format = PluginFormatId::Vst3;
    std::string path; ///< UTF-8
};

/// Progreso del escaneo; también se publica en `state.full.scanner`. @thread main @owner valor @blocking no
struct ScanProgress
{
    int filesDone = 0;
    int filesTotal = 0;
    std::string currentFile;
};

/// Motivo por el que un archivo no se pudo describir. @thread any @owner valor @blocking rt
enum class ScanFailure : std::uint8_t
{
    Crashed,    ///< el proceso escáner murió: el archivo entra en la lista negra
    TimedOut,   ///< superó kScanTimeoutPerFileSeconds: lista negra
    NotAPlugin, ///< no contiene plugins del formato
    LoadError   ///< el formato informó de un error
};

/// Fin del escaneo. @thread main @owner valor @blocking no
struct ScanSummary
{
    int found = 0;
    int fromCache = 0;
    std::vector<std::pair<std::filesystem::path, ScanFailure>> failures;
    bool cancelled = false;
};

/// Avisos del escáner.
/// @thread main @owner quien llama a PluginScanner::start(); debe vivir hasta onScanFinished() @blocking no
class ScanListener
{
public:
    virtual ~ScanListener() = default;

    /// Avance. @thread main @owner `progress` prestado durante la llamada @blocking no
    virtual void onScanProgress(const ScanProgress& progress) = 0;

    /// Fin, también tras cancel(). @thread main @owner `summary` prestado durante la llamada @blocking no
    virtual void onScanFinished(const ScanSummary& summary) = 0;
};

/// Archivo de la lista negra tal como lo publica `scanner.blacklist` (WS-025). @thread any @owner valor @blocking no
struct BlacklistedFile
{
    std::string path;   ///< UTF-8
    std::string reason; ///< "crashed" o "timedOut"
    std::string when;   ///< ISO 8601 UTC
};

/// Caché de plugins conocidos y lista negra, persistida en la carpeta de datos del usuario.
/// @thread main @owner composition root del motor @blocking ver métodos
class PluginCatalog
{
public:
    virtual ~PluginCatalog() = default;

    /// Carga la caché desde disco. @thread main @owner sin transferencia @blocking sí (disco)
    virtual bool load() = 0;

    /// Todas las descripciones válidas. @thread main @owner devuelve una copia @blocking no
    virtual std::vector<PluginDescription> all() const = 0;

    /// Busca por formato + uid: primer paso al cargar un plugin de una sesión (ADR-0004 §4).
    /// @thread main @owner devuelve una copia @blocking no
    virtual std::optional<PluginDescription> find(PluginFormatId format, std::string_view uid) const = 0;

    /// Candidatos para sustituir un plugin que falta: mismo fabricante y nombre en otro formato o versión.
    /// @thread main @owner devuelve una copia @blocking no
    virtual std::vector<PluginDescription> substitutesFor(const PluginRef& missing) const = 0;

    /// ¿Está en la lista negra? @thread main @owner valor @blocking no
    virtual bool isBlacklisted(const std::filesystem::path& file) const = 0;

    /// Archivos de la lista negra, por orden de ruta (WS-025). @thread main @owner devuelve una copia @blocking no
    virtual std::vector<BlacklistedFile> blacklisted() const = 0;

    /// Saca de la lista negra para reintentar. @thread main @owner sin transferencia @blocking sí (disco)
    virtual void unblacklist(const std::filesystem::path& file) = 0;

    /// WS-115: guarda en la caché el tamaño del editor que midió el motor para `format` + `uid` en `version` (si el
    /// catálogo tiene otra versión no hace nada) y la persiste. false si no lo guardó. Por defecto no guarda nada.
    /// @thread main @owner sin transferencia @blocking sí (disco)
    virtual bool rememberEditorSize(PluginFormatId format, std::string_view uid, std::string_view version,
                                    const EditorSize& size)
    {
        (void)format;
        (void)uid;
        (void)version;
        (void)size;
        return false;
    }
};

/// Lanza y vigila el proceso escáner y vuelca los resultados en el PluginCatalog.
/// @thread main @owner composition root del motor @blocking no
class PluginScanner
{
public:
    virtual ~PluginScanner() = default;

    /// Empieza en segundo plano; false si ya hay un escaneo en curso.
    /// @thread main @owner no toma la propiedad de `listener` @blocking no (lanza el proceso)
    virtual bool start(const ScanRequest& request, ScanListener& listener) = 0;

    /// Cancela; onScanFinished() llega igualmente con cancelled = true.
    /// @thread main @owner sin transferencia @blocking no
    virtual void cancel() = 0;

    /// ¿Hay un escaneo en curso? @thread main @owner valor @blocking no
    virtual bool isRunning() const = 0;

    /// Entrega en main lo que ocurrió en segundo plano: aplica los resultados al catálogo y llama al ScanListener.
    /// Llamar desde Engine::pump() (o en bucle en los tests) mientras isRunning().
    /// @thread main @owner sin transferencia @blocking sí (guarda la caché al terminar)
    virtual void pump() = 0;

    /// Carpetas estándar que escanea, por formato (WS-089): las de cada PluginFormat más `CLAP_PATH`. Vacío por
    /// defecto. @thread main @owner devuelve una copia @blocking no
    virtual std::vector<ScanRoot> searchRoots() const
    {
        return {};
    }
};

/// Crea el catálogo con su caché en `dataDirectory`. Implementa WS-013.
/// @thread main @owner el llamante recibe la propiedad @blocking no
std::unique_ptr<PluginCatalog> createPluginCatalog(const std::filesystem::path& dataDirectory);

/// Crea el escáner que alimenta `catalog`. Implementa WS-013.
/// @thread main @owner el llamante recibe la propiedad; `catalog` debe vivir más que el escáner @blocking no
std::unique_ptr<PluginScanner> createPluginScanner(PluginCatalog& catalog);
} // namespace backlinedsp
