#pragma once

// Almacén de miniaturas de los editores de plugin (WS-086 b, ADR-0009 decisiones 1, 3 y 5). Main entrega capturas
// (CapturedFrame) y pide imágenes; un hilo de trabajo de prioridad baja hace todo lo caro: reducir y codificar a JPEG,
// derivar otros anchos, leer y escribir el disco y cargar el índice. Main recoge los resultados en poll().
//  - Imagen maestra: JPEG de calidad 80 con 640 px de ancho como mucho; si pasa de 96 KB se recodifica a calidad 60 y,
//    si aun así no cabe, se reduce el ancho. Al codificar se deja hecha también la de 320 px (el tamaño por defecto) y
//    una firma de 32x24 celdas: una captura igual a la anterior de la misma instancia no crea revisión.
//  - Otros anchos se derivan bajo pedido de la maestra, sin ampliar nunca (el ancho servido es <= el pedido). Para
//    decodificar en el hilo de trabajo se usa WIC en Windows (JUCE 8 decodifica a imágenes Direct2D, que no deben
//    crearse fuera de main) y JUCE en el resto.
//  - En memoria sólo hay JPEG: maestras vivas por PluginId, variantes y JPEG de catálogo, con un tope de 8 MB y LRU
//    (primero variantes, después JPEG de catálogo, al final maestras vivas, cuya entrada desaparece).
//  - Catálogo: la última imagen vista de cada tipo de plugin (formato + uid). Con `directory` se guarda en
//    `<directory>/<formato>-<uid>.jpg` (escritura atómica) con un tope de 32 MB que purga las más antiguas por fecha de
//    modificación, y se recupera al arrancar (índice cargado en el hilo de trabajo).
//  - `revision` es un contador del almacén que sube con cada imagen nueva (viva o de catálogo); empieza en el reloj
//    Unix en ms para no repetirse entre arranques del motor.
// Nunca toca el hilo de audio. Sin cabeceras de JUCE. No es API pública.

#include "backlinedsp/Ids.h"
#include "backlinedsp/plugins/PluginTypes.h"
#include "plugins/EditorCapture.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace backlinedsp::plugins_detail
{
inline constexpr std::size_t kThumbnailMaxImageBytes = 96 * 1024;
inline constexpr std::size_t kThumbnailMemoryCapBytes = 8 * 1024 * 1024;
inline constexpr std::size_t kThumbnailDiskCapBytes = 32 * 1024 * 1024;
inline constexpr int kThumbnailMasterMaxWidth = 640;
inline constexpr int kThumbnailDefaultWidth = 320;
inline constexpr int kThumbnailMinRequestWidth = 32;
inline constexpr int kThumbnailMaxRequestWidth = 1280;
inline constexpr int kThumbnailJpegQuality = 80;         ///< por ciento
inline constexpr int kThumbnailJpegFallbackQuality = 60; ///< si la de 80 pasa de kThumbnailMaxImageBytes
/// Lo que el destructor espera a que el hilo de trabajo termine lo pendiente (las capturas al cerrar llegan al disco).
inline constexpr int kThumbnailDrainTimeoutMs = 2000;

using JpegBytes = std::vector<std::uint8_t>;
using SharedJpeg = std::shared_ptr<const JpegBytes>;

/// Metadatos de una miniatura: los de `plugins[id].thumbnail` y `plugins.catalog[].thumbnail`. width y height son los
/// de la imagen maestra. @thread any @owner valor @blocking rt
struct ThumbnailMeta
{
    std::uint64_t revision = 0;
    int width = 0;
    int height = 0;

    friend bool operator==(const ThumbnailMeta&, const ThumbnailMeta&) = default;
};

/// De dónde sale una imagen servida. @thread any @owner valor @blocking rt
enum class ThumbnailSource : std::uint8_t
{
    Live,   ///< "live": de esta instancia
    Catalog ///< "catalog": la última vista de ese tipo de plugin
};

/// "live" o "catalog". @thread any @owner valor @blocking rt
const char* toString(ThumbnailSource source) noexcept;

/// Una imagen servida a `plugin.thumbnail`. @thread main @owner valor (JPEG compartido, inmutable) @blocking no
struct ThumbnailImage
{
    std::uint64_t revision = 0; ///< la de la imagen maestra de la que sale
    int width = 0;              ///< de esta imagen (<= maxWidth)
    int height = 0;
    ThumbnailSource source = ThumbnailSource::Live;
    SharedJpeg jpeg;
};

/// Nombre de archivo, sin extensión, de la miniatura de catálogo de un tipo: `<formato en minúsculas>-<uid>`, con lo
/// que no sea `[A-Za-z0-9._-]` cambiado por `_` y, si hubo cambios o el uid es muy largo, un hash FNV-1a del uid.
/// @thread any @owner valor @blocking no
std::string thumbnailFileStem(PluginFormatId format, std::string_view uid);

/// Ancho y alto de un JPEG leídos de su cabecera (marcador SOF); nullopt si no lo es. @thread any @owner valor
/// @blocking no
std::optional<std::pair<int, int>> jpegDimensions(const std::uint8_t* data, std::size_t size) noexcept;

/// Base64 estándar (RFC 4648, con relleno) para el `data` de plugin.thumbnail. @thread any @owner valor @blocking no
std::string base64Encode(const std::uint8_t* data, std::size_t size);

/// @thread main @owner valor @blocking no
struct ThumbnailStoreOptions
{
    std::filesystem::path directory; ///< carpeta del catálogo en disco; vacía = sólo en memoria
    std::size_t memoryCapBytes = kThumbnailMemoryCapBytes;
    std::size_t diskCapBytes = kThumbnailDiskCapBytes;
    std::size_t imageCapBytes = kThumbnailMaxImageBytes;
    int masterMaxWidth = kThumbnailMasterMaxWidth;
    int defaultWidth = kThumbnailDefaultWidth;
    std::uint64_t revisionSeed = 0; ///< primera revisión - 1; 0 = el reloj Unix en ms
    std::chrono::milliseconds drainTimeout{kThumbnailDrainTimeoutMs};
};

/// Contadores (diagnóstico, tests y evidencia). @thread main @owner valor @blocking no
struct ThumbnailStats
{
    std::size_t memoryBytes = 0; ///< JPEG en memoria (cada búfer una vez aunque lo compartan vivo y catálogo)
    std::size_t liveEntries = 0;
    std::size_t catalogEntries = 0;
    std::uint64_t encoded = 0;    ///< capturas codificadas
    std::uint64_t unchanged = 0;  ///< capturas iguales a la anterior (sin revisión nueva)
    std::uint64_t derived = 0;    ///< anchos derivados bajo pedido
    std::uint64_t evicted = 0;    ///< búferes expulsados por el tope de memoria
    std::uint64_t diskWrites = 0; ///< archivos escritos
    std::uint64_t diskPurged = 0; ///< archivos borrados por el tope de disco
    std::uint64_t reencoded = 0;  ///< imágenes que pasaron de imageCapBytes con calidad 80
    std::size_t largestImageBytes = 0;
    double lastEncodeMs = 0.0; ///< hilo de trabajo: convertir + reducir + JPEG (maestra y 320) + firma
    double maxEncodeMs = 0.0;
};

/// @thread main (salvo lo que se indique) @owner AudioHost (rol motor) o tests @blocking ver métodos
class ThumbnailStore
{
public:
    using ImageCallback = std::function<void(std::optional<ThumbnailImage>)>;

    /// Arranca el hilo de trabajo y, con `directory`, la carga del índice del disco. @blocking no
    explicit ThumbnailStore(ThumbnailStoreOptions options = {});

    /// Termina lo pendiente (como mucho `drainTimeout`), también las escrituras de disco de las capturas aún no
    /// aplicadas, y para el hilo. No llama a las callbacks pendientes. @blocking sí (con tope)
    ~ThumbnailStore();

    ThumbnailStore(const ThumbnailStore&) = delete;
    ThumbnailStore& operator=(const ThumbnailStore&) = delete;

    /// Captura nueva de `plugin`, del tipo `format` + `uid`. Se codifica en el hilo de trabajo y se aplica en un poll()
    /// posterior: revisión nueva si la imagen cambió y, si es distinta de la del catálogo, también ésta y el disco.
    /// `applied` se llama en ese poll(), haya o no revisión nueva. @owner toma el DIB @blocking no
    void submit(PluginId plugin, PluginFormatId format, std::string_view uid, CapturedFrame frame,
                std::function<void()> applied = {});

    /// Imagen viva de `plugin` de ancho <= `maxWidth`; nullopt si no hay. Si la variante está en memoria, `done` se
    /// llama ya; si no, en un poll() posterior. @blocking no
    void requestLive(PluginId plugin, int maxWidth, ImageCallback done);

    /// Imagen de catálogo del tipo; si no está en memoria se lee del disco en el hilo de trabajo. @blocking no
    void requestCatalog(PluginFormatId format, std::string_view uid, int maxWidth, ImageCallback done);

    /// Aplica lo que terminó el hilo de trabajo y llama a las callbacks. true si cambió algún metadato (vivo o de
    /// catálogo). @blocking no (sólo copia punteros)
    bool poll();

    /// La instancia de `plugin` se retiró: olvida su imagen viva; una captura suya aún en vuelo sólo actualiza el
    /// catálogo de su tipo. @blocking no
    void forget(PluginId plugin);

    /// Metadatos de la imagen viva de `plugin`. @owner valor @blocking no
    [[nodiscard]] std::optional<ThumbnailMeta> live(PluginId plugin) const;

    /// Metadatos de la imagen de catálogo del tipo. @owner valor @blocking no
    [[nodiscard]] std::optional<ThumbnailMeta> catalog(PluginFormatId format, std::string_view uid) const;

    /// Índice del catálogo por thumbnailFileStem(): copia inmutable que sólo cambia al cambiar el catálogo.
    using CatalogIndex = std::map<std::string, ThumbnailMeta>;
    [[nodiscard]] std::shared_ptr<const CatalogIndex> catalogIndex() const;

    /// Imágenes vivas por PluginId::value. @owner valor @blocking no
    [[nodiscard]] std::map<std::uint32_t, ThumbnailMeta> liveIndex() const;

    /// Tests y apagado: espera a que el hilo de trabajo no tenga nada pendiente (los resultados quedan para poll()).
    /// false si se agotó el tiempo. @blocking sí (con tope)
    bool waitIdle(std::chrono::milliseconds timeout);

    /// ¿Se cargó ya el índice del disco (o no hay disco)? @blocking no
    [[nodiscard]] bool indexLoaded() const;

    [[nodiscard]] ThumbnailStats stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace backlinedsp::plugins_detail
