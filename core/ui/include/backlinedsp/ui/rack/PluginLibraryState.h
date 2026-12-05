#pragma once

// Biblioteca de plugins (WS-033). Datos puros, sin JUCE, e interfaz aparte de IRackSource: la UI lee el catálogo, el
// estado del escáner y la lista negra, y manda comandos por IPluginLibrarySource. Hoy la implementa MockEngine; con
// WS-039 (b) la implementará la fuente del protocolo (`plugins.catalog`, `scanner.*`, `plugin.load`).

#include "backlinedsp/Ids.h"
#include "backlinedsp/plugins/PluginTypes.h"
#include "backlinedsp/session/PluginPlacement.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Fin de un escaneo tal como lo publica `state.full.scanner.lastSummary` (los archivos fallidos van en la lista
/// negra).
struct ScanSummaryView
{
    int found = 0;
    int fromCache = 0;
    int failed = 0;
    bool cancelled = false;

    friend bool operator==(const ScanSummaryView&, const ScanSummaryView&) = default;
};

/// Estado del escáner (`state.full.scanner`): `running`, `filesDone`, `filesTotal`, `currentFile`, `lastSummary`.
struct ScannerState
{
    bool running = false;
    int filesDone = 0;
    int filesTotal = 0;
    std::string currentFile;
    std::optional<ScanSummaryView> lastSummary;

    friend bool operator==(const ScannerState&, const ScannerState&) = default;
};

/// Un archivo de la lista negra (`scanner.blacklist`). `reason`: "crashed" o "timedOut"; `when`: ISO 8601 UTC.
struct BlacklistEntry
{
    std::string path;
    std::string reason;
    std::string when;

    friend bool operator==(const BlacklistEntry&, const BlacklistEntry&) = default;
};

/// Fuente de la biblioteca de plugins. La UI no toca el motor ni el escáner directamente. Todo en el hilo de mensajes.
class IPluginLibrarySource
{
public:
    virtual ~IPluginLibrarySource() = default;

    /// Catálogo completo (`plugins.catalog`). La referencia vale hasta el siguiente aviso del oyente.
    virtual const std::vector<PluginDescription>& catalog() const = 0;
    virtual const ScannerState& scanner() const = 0;
    virtual std::vector<BlacklistEntry> blacklist() const = 0;

    /// Lanza el escaneo en segundo plano. NoChange si ya hay uno en curso. No lo bloquea el modo SHOW.
    virtual CommandResult startScan(bool rescanAll) = 0;
    /// WS-087: carpetas del usuario que se mandan como `extraPaths` en cada `startScan` (además de las estándar). La UI
    /// la fija con las carpetas válidas justo antes de lanzar el escaneo. Por defecto no hace nada.
    virtual void setExtraScanPaths(std::vector<std::string> paths)
    {
        (void)paths;
    }
    /// Cancela el escaneo en curso (el resumen llega con `cancelled`). NoChange si no hay ninguno.
    virtual CommandResult cancelScan() = 0;
    /// Saca el archivo de la lista negra para reintentarlo en el próximo escaneo. NotFound si no estaba.
    virtual CommandResult unblacklist(const std::string& path) = 0;
    /// Carga el plugin en el hueco `gapIndex` (0..n) de la cadena del canal. Locked en SHOW, LimitReached si
    /// sobrepasa el límite de la edición, NotFound si el canal no existe, Invalid si el hueco no es válido.
    virtual CommandResult addPlugin(ChannelId channel, const PluginRef& plugin, int gapIndex) = 0;
    /// WS-203: carga el plugin y lo conecta según `place` (ADR-0013 anexo A): detrás de un plugin o de una unión, o en
    /// paralelo con un plugin (el motor crea la unión). Una sola orden. Locked en SHOW, NotFound si el canal o el ancla
    /// no existen, Invalid si el ancla no sirve, LimitReached si sobrepasa el límite. Por defecto Unsupported.
    virtual CommandResult addPluginPlaced(ChannelId channel, const PluginRef& plugin, const PluginPlace& place)
    {
        (void)channel;
        (void)plugin;
        (void)place;
        return CommandResult::Unsupported;
    }

    // ---- WS-078: miniaturas de catálogo (`plugins.catalog[].thumbnail`, `plugin.thumbnail {ref, maxWidth}`). Por
    // defecto no hay ninguna: la tarjeta de biblioteca enseña el glifo.
    /// Revisión de la miniatura de catálogo de ese tipo de plugin; 0 = no hay imagen publicada.
    virtual std::uint64_t catalogThumbnailRevision(const PluginRef& plugin) const
    {
        (void)plugin;
        return 0;
    }
    /// Pide la imagen de catálogo (nunca bloquea; vale en SHOW). La respuesta llega por `catalogThumbnail` y avisa al
    /// oyente de la biblioteca. Unsupported si la fuente no sirve miniaturas de catálogo.
    virtual CommandResult requestCatalogThumbnail(const PluginRef& plugin, int maxWidth)
    {
        (void)plugin;
        (void)maxWidth;
        return CommandResult::Unsupported;
    }
    /// La última respuesta de `requestCatalogThumbnail` para ese plugin (nullptr si no se pidió).
    virtual std::shared_ptr<const ThumbnailPayload> catalogThumbnail(const PluginRef& plugin) const
    {
        (void)plugin;
        return nullptr;
    }

    /// Un único oyente (la vista): catálogo, escáner o lista negra cambiaron. Se llama en el hilo de mensajes.
    virtual void setLibraryListener(std::function<void()> listener) = 0;
};
} // namespace backlinedsp::ui
