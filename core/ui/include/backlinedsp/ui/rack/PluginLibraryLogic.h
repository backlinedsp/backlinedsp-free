#pragma once

// Lógica pura de la biblioteca de plugins (WS-033): búsqueda sin acentos, filtros, orden, favoritos y recientes
// persistidos, y textos del escáner. Sin JUCE.

#include "backlinedsp/ui/rack/PluginLibraryState.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
/// Minúsculas y sin acentos (UTF-8): "Dinámica" -> "dinamica". Los caracteres que no sabe plegar pasan tal cual.
[[nodiscard]] std::string foldText(std::string_view text);

/// Identidad estable de un plugin en la biblioteca: formato + uid (ADR-0004 §4).
struct PluginKey
{
    PluginFormatId format = PluginFormatId::Vst3;
    std::string uid;

    friend bool operator==(const PluginKey&, const PluginKey&) = default;
};

[[nodiscard]] PluginKey keyOf(const PluginRef& ref);

/// Categoría legible a partir de `category`/`isInstrument`: "Fx|EQ" -> "EQ", "Instrument|Synth" -> "Instrumento",
/// "audio-effect" -> "Efecto", vacío -> "Otros".
[[nodiscard]] std::string categoryLabel(const PluginDescription& plugin);

/// WS-048 (b): orden de la lista. Por nombre (por defecto) o por latencia ascendente (los de latencia desconocida, al
/// final; a igualdad, por nombre).
enum class LibrarySort : std::uint8_t
{
    Name,
    Latency
};

/// WS-048 (b): topes de latencia del filtro, en ms. "Cualquiera" = sin tope.
inline constexpr double kLatencyFilterChoicesMs[] = {1.0, 3.0, 10.0};

/// WS-083: un plugin dentro de una colección del usuario. `name` es el que tenía en el catálogo al añadirlo: sirve para
/// enseñarlo como «no instalado» cuando desaparece del catálogo.
struct CollectionItem
{
    PluginKey key;
    std::string name;

    friend bool operator==(const CollectionItem&, const CollectionItem&) = default;
};

/// WS-083: carpeta de usuario de plugins del catálogo («Voz», «Guitarra»…). Un plugin puede estar en varias.
struct Collection
{
    std::string id; ///< estable: "c1", "c2"… (no se reutiliza)
    std::string name;
    std::vector<CollectionItem> items; ///< en el orden en que se añadieron

    friend bool operator==(const Collection&, const Collection&) = default;
};

enum class CollectionResult : std::uint8_t
{
    Ok,
    Empty,     ///< nombre vacío (o sólo espacios)
    Duplicate, ///< ya hay otra colección con ese nombre (sin distinguir mayúsculas ni acentos)
    TooLong,
    NotFound, ///< la colección no existe
    NoChange  ///< ya estaba así (el plugin ya está en la colección, el nombre es el mismo)
};
inline constexpr std::size_t kMaxCollectionNameChars = 40;

/// Texto para el usuario: «Ya existe una colección con ese nombre», «Escribe un nombre»… Vacío con Ok y NoChange. Pura.
[[nodiscard]] std::string describeCollectionResult(CollectionResult result);

/// Filtros de la lista. Formato, fabricante y categoría de una sola elección; todo se combina con AND.
struct LibraryFilter
{
    std::string query; ///< palabras separadas por espacios; cada una debe estar en nombre o fabricante
    std::optional<PluginFormatId> format;
    std::string vendor;   ///< vacío = todos
    std::string category; ///< vacío = todas (valor de categoryLabel)
    bool favoritesOnly = false;
    bool recentOnly = false;
    /// WS-083: id de una colección del usuario; vacío = todas. Una colección que ya no existe no deja pasar nada.
    std::string collection;
    /// WS-048 (b): sólo plugins con latencia conocida <= tope (ms). Los de latencia desconocida ("?") quedan fuera.
    std::optional<double> maxLatencyMs;
    LibrarySort sort = LibrarySort::Name; ///< no cuenta como filtro activo

    [[nodiscard]] bool active() const noexcept
    {
        return !query.empty() || format || !vendor.empty() || !category.empty() || favoritesOnly || recentOnly ||
               !collection.empty() || maxLatencyMs.has_value();
    }

    friend bool operator==(const LibraryFilter&, const LibraryFilter&) = default;
};

/// WS-087: estado de una carpeta de escaneo del usuario.
enum class FolderStatus : std::uint8_t
{
    Ok,
    Missing,    ///< no existe (¿disco desconectado?)
    NotAFolder, ///< existe pero es un archivo
    Unreadable  ///< existe pero no se puede leer
};

/// WS-087: resultado de añadir una carpeta de escaneo.
enum class AddFolderResult : std::uint8_t
{
    Added,
    Duplicate,
    Empty,
    Missing,
    NotAFolder,
    Unreadable
};

/// Preferencias de usuario de la biblioteca (no de la sesión): favoritos, los últimos 20 usados y (WS-087) las
/// carpetas de escaneo extra. Con carpeta, se
/// guardan solas en `<carpeta>/plugin-library.json` tras cada cambio; sin carpeta viven sólo en memoria.
class LibraryPrefs
{
public:
    static constexpr std::size_t kMaxRecent = 20;
    static constexpr const char* kFileName = "plugin-library.json";

    explicit LibraryPrefs(std::filesystem::path directory = {});

    /// Lee el archivo; false si no existe o está dañado (las listas quedan vacías).
    bool load();
    /// Escribe el archivo de forma atómica (temporal + renombrar). Sin carpeta no hace nada y devuelve true.
    bool save() const;
    [[nodiscard]] bool persistent() const noexcept
    {
        return !directory_.empty();
    }
    [[nodiscard]] std::filesystem::path file() const;

    [[nodiscard]] bool isFavorite(const PluginKey& key) const;
    /// Devuelve el estado nuevo.
    bool toggleFavorite(const PluginKey& key);
    /// Lo pone el primero de los recientes (sin duplicados, máximo kMaxRecent).
    void markUsed(const PluginKey& key);
    /// 0 = el más reciente; -1 si no está entre los recientes.
    [[nodiscard]] int recentRank(const PluginKey& key) const;

    [[nodiscard]] const std::vector<PluginKey>& favorites() const noexcept
    {
        return favorites_;
    }
    [[nodiscard]] const std::vector<PluginKey>& recent() const noexcept
    {
        return recent_;
    }

    // ---- WS-083: colecciones de plugins del usuario. Preferencia de UI: valen en todos los racks y sesiones. Todo
    // cambio se guarda solo. Un archivo anterior (sin colecciones) se lee igual; una `collectionsVersion` desconocida
    // se ignora en esta parte (no se pierde el resto).
    static constexpr int kCollectionsVersion = 1;
    [[nodiscard]] const std::vector<Collection>& collections() const noexcept
    {
        return collections_;
    }
    [[nodiscard]] const Collection* findCollection(const std::string& id) const;
    /// Crea una colección vacía al final de la lista; `idOut` recibe su id.
    CollectionResult createCollection(const std::string& name, std::string* idOut = nullptr);
    CollectionResult renameCollection(const std::string& id, const std::string& name);
    bool removeCollection(const std::string& id);
    /// `name` = nombre del plugin en el catálogo (se recuerda para enseñarlo si desaparece).
    CollectionResult addToCollection(const std::string& id, const PluginKey& key, const std::string& name);
    bool removeFromCollection(const std::string& id, const PluginKey& key);
    [[nodiscard]] bool inCollection(const std::string& id, const PluginKey& key) const;
    /// Ids de las colecciones que contienen el plugin, en el orden de la lista.
    [[nodiscard]] std::vector<std::string> collectionsOf(const PluginKey& key) const;

    // ---- WS-087: carpetas de escaneo del usuario (se mandan como `extraPaths` en cada `scanner.start`)
    /// Rutas normalizadas (separador "/", sin barra final), en el orden en que se añadieron.
    [[nodiscard]] const std::vector<std::string>& scanFolders() const noexcept
    {
        return scanFolders_;
    }
    /// Añade la carpeta si existe y es legible; guarda sola. No añade duplicados (sin distinguir mayúsculas en
    /// Windows y macOS) ni rutas vacías, inexistentes o que no son carpeta.
    AddFolderResult addScanFolder(const std::string& path);
    /// Quita la carpeta (misma comparación que al añadir); false si no estaba. Guarda sola.
    bool removeScanFolder(const std::string& path);
    [[nodiscard]] bool hasScanFolder(const std::string& path) const;

    // ---- WS-074: perfil de "parámetros clave" por tipo de plugin (formato + uid). Preferencia de UI: vale en todos
    // los racks y sesiones. Los ids van en el orden en que el usuario los fijó (el primero es el más antiguo).
    static constexpr int kKeyParamsVersion = 1;
    /// El perfil guardado del usuario; nullptr si no hay (se usa la heurística). Una lista vacía es un perfil válido
    /// ("el usuario quitó todos").
    [[nodiscard]] const std::vector<ParamId>* keyParamsOf(const PluginKey& key) const;
    /// Guarda el perfil (sustituye al anterior); guarda sola.
    void setKeyParams(const PluginKey& key, std::vector<ParamId> params);
    /// Borra el perfil (vuelve a la heurística); false si no había. Guarda sola.
    bool clearKeyParams(const PluginKey& key);
    [[nodiscard]] std::size_t keyParamsProfileCount() const noexcept
    {
        return keyParams_.size();
    }

private:
    struct KeyProfile
    {
        PluginKey key;
        std::vector<ParamId> params;
    };
    std::vector<KeyProfile> keyParams_;
    std::vector<Collection> collections_;
    int nextCollectionNumber_ = 1;
    std::filesystem::path directory_;
    std::vector<PluginKey> favorites_;
    std::vector<PluginKey> recent_;
    std::vector<std::string> scanFolders_;
};

// --- WS-087: carpetas de escaneo ---------------------------------------------------------------------------------
/// Ruta con "/" como separador y sin barra final (salvo la raíz: "D:/" o "/"). Pura.
[[nodiscard]] std::string normalizeFolderPath(const std::string& path);
/// Comprueba el disco (existe, es carpeta, se puede abrir).
[[nodiscard]] FolderStatus scanFolderStatus(const std::string& path);
/// "" (Ok), "No se encuentra (¿disco desconectado?)", "No es una carpeta", "Sin permiso de lectura". Pura.
[[nodiscard]] std::string describeFolderStatus(FolderStatus status);
/// Mensaje tras intentar añadir: "Carpeta añadida", "Esa carpeta ya está en la lista", "La carpeta no existe"… Pura.
[[nodiscard]] std::string describeAddFolderResult(AddFolderResult result);
/// Las carpetas de `prefs` que se pueden escanear ahora (estado Ok), en orden. Lo que viaja como `extraPaths`.
[[nodiscard]] std::vector<std::string> usableScanFolders(const LibraryPrefs& prefs);

/// Carpeta que el motor escanea siempre, con los formatos que cubre ("VST3 · CLAP").
struct StandardScanFolder
{
    std::string path;
    std::string formats;
};
/// Carpetas estándar de este sistema (sólo lectura en la UI). El motor no publica las suyas: es la lista documentada.
[[nodiscard]] std::vector<StandardScanFolder> standardScanFolders();

/// Qué se encontró bajo la carpeta según el catálogo (por `absolutePath`): "12 VST3 · 3 CLAP" o "" si ninguno. Pura.
[[nodiscard]] std::string describeFolderFound(const std::vector<PluginDescription>& catalog, const std::string& folder);

/// Carpeta de datos del usuario: llama a `userDataDirectory()` de core (BACKLINEDSP_DATA_DIR,
/// %LOCALAPPDATA%\BacklineDSP,
/// ~/Library/Application Support/BacklineDSP o XDG); no hay una segunda copia de la regla.
[[nodiscard]] std::filesystem::path defaultLibraryPrefsDirectory();

/// Índices del catálogo que pasan el filtro, en orden estable: por nombre (sin acentos), luego fabricante, formato y
/// uid; con `recentOnly`, del más reciente al más antiguo.
[[nodiscard]] std::vector<std::size_t> filterPlugins(const std::vector<PluginDescription>& catalog,
                                                     const LibraryFilter& filter, const LibraryPrefs& prefs);

/// WS-083: los plugins de la colección que ya no están en el catálogo (formato + uid), en el orden de la colección.
[[nodiscard]] std::vector<CollectionItem> missingCollectionItems(const Collection& collection,
                                                                 const std::vector<PluginDescription>& catalog);
/// WS-083: «Voz (4)» o «Voz (3 de 4)» si alguno no está instalado.
[[nodiscard]] std::string collectionLabel(const Collection& collection, const std::vector<PluginDescription>& catalog);

/// Valores presentes en el catálogo, para los chips de filtro (orden alfabético sin acentos / orden de enumeración).
[[nodiscard]] std::vector<std::string> vendorsOf(const std::vector<PluginDescription>& catalog);
[[nodiscard]] std::vector<std::string> categoriesOf(const std::vector<PluginDescription>& catalog);
[[nodiscard]] std::vector<PluginFormatId> formatsOf(const std::vector<PluginDescription>& catalog);

// --- Escáner y lista negra ---
/// 0..1; 0 si no se sabe el total.
[[nodiscard]] double scanFraction(const ScannerState& state);
/// "Escaneando 12 de 40" / "Preparando el escaneo…".
[[nodiscard]] std::string describeScanProgress(const ScannerState& state);
/// "38 plugins · 21 de la caché · 2 fallaron" / "Escaneo cancelado: …".
[[nodiscard]] std::string describeScanSummary(const ScanSummaryView& summary);
/// "crashed" -> "Se cerró al cargarlo", "timedOut" -> "Tardó demasiado en responder".
[[nodiscard]] std::string describeBlacklistReason(const std::string& reason);
/// Último componente de una ruta con "/" o "\".
[[nodiscard]] std::string fileNameOf(const std::string& path);
/// Texto de canales del bus de sidechain: "Sin sidechain", "Sidechain mono", "Sidechain estéreo".
[[nodiscard]] std::string describeSidechain(int channels);

// --- WS-048 (b): latencia por plugin, aviso al insertar y presupuesto por canal
// ----------------------------------------
/// Latencia del plugin en ms (`latencySamples48k / 48`: en ms no depende de la tasa); nullopt si no se pudo medir (-1).
[[nodiscard]] std::optional<double> pluginLatencyMs(const PluginDescription& plugin);
/// Muestras a la tasa actual (`latencySamples48k * tasa / 48000`, redondeado); nullopt si no se pudo medir.
[[nodiscard]] std::optional<int> pluginLatencySamplesAt(const PluginDescription& plugin, double sampleRate);
/// Milisegundos con coma decimal y siempre una cifra (WS-140): "0,0 ms", "5,0 ms", "6,3 ms". Negativo = "?".
[[nodiscard]] std::string formatMs(double ms);
/// Etiqueta de la fila: "0,7 ms" o "?" si no se pudo medir.
[[nodiscard]] std::string latencyLabel(const PluginDescription& plugin);
/// Línea del detalle: "0,7 ms (32 muestras a 48 kHz)" + " · varía con el buffer"; "sin medir" si es desconocida.
[[nodiscard]] std::string latencyDetailText(const PluginDescription& plugin, double sampleRate);
/// Texto del chip del tope: "≤ 3 ms" / "Cualquiera" (nullopt).
[[nodiscard]] std::string latencyFilterText(std::optional<double> maxMs);

/// Latencia del canal que cuenta para el presupuesto: la ruta más larga de la cadena sin el retardo que el PDC añade
/// para alinearlo con otros canales (`totalLatencyMs - compensationMs`, nunca negativa).
[[nodiscard]] double channelOwnLatencyMs(const ChainState& chain);

/// Resultado de comprobar si insertar un plugin supera el presupuesto del canal.
struct InsertLatencyCheck
{
    bool known = false;   ///< la latencia del plugin se conoce (si no, no se puede avisar)
    bool exceeds = false; ///< presupuesto > 0 y el total supera el presupuesto (a la décima de ms que se enseña)
    double channelMs = 0.0;
    double pluginMs = 0.0;
    double totalMs = 0.0;
    double budgetMs = 0.0;

    friend bool operator==(const InsertLatencyCheck&, const InsertLatencyCheck&) = default;
};
/// `replacedMs` = latencia del plugin que se sustituye (modo "Sustituir"): se resta de la del canal. Pura.
[[nodiscard]] InsertLatencyCheck checkInsertLatency(float budgetMs, double channelMs, const PluginDescription& plugin,
                                                    double replacedMs = 0.0);
/// "Superará el presupuesto de 5 ms: 6,3 ms"; vacío si no se supera.
[[nodiscard]] std::string insertWarningText(const InsertLatencyCheck& check);
/// Línea de detalle con el cálculo: "Canal: 4,2 ms + 2,1 ms = 6,3 ms de 5 ms"; vacía sin presupuesto o sin dato.
[[nodiscard]] std::string insertPreviewText(const InsertLatencyCheck& check);

enum class BudgetLevel : std::uint8_t
{
    None,    ///< sin presupuesto: no se dibuja la barra
    Ok,      ///< hasta el 70 % del presupuesto
    Warning, ///< del 70 % al 100 %
    Over     ///< por encima (a la décima de ms que se enseña)
};
struct BudgetBar
{
    BudgetLevel level = BudgetLevel::None;
    float fraction = 0.0f; ///< 0..1 para el relleno
    std::string text;      ///< "4,2 / 5 ms"
    std::string word;      ///< "dentro", "cerca del límite", "excede": el nivel también va en texto, no sólo en color

    friend bool operator==(const BudgetBar&, const BudgetBar&) = default;
};
[[nodiscard]] BudgetBar budgetBar(float budgetMs, double usedMs);

/// Valores que ofrece el campo del presupuesto (0 = sin presupuesto), más el actual si no es uno de ellos. Ascendente.
[[nodiscard]] std::vector<float> latencyBudgetChoices(float current);
/// "Sin presupuesto" / "5 ms".
[[nodiscard]] std::string latencyBudgetChoiceText(float budgetMs);
} // namespace backlinedsp::ui
