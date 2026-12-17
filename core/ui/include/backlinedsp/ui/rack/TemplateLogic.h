#pragma once

// WS-083: plantillas de canal y copia de cadenas. Lógica pura, sin JUCE:
//  - respuesta de `chain.exportRfx` / `chain.importRfx` -> ChainTransferResult;
//  - plan de copiar una cadena (o aplicar una plantilla) a un canal: SHOW, cupo de la edición, presupuesto de latencia;
//  - ChainCopyJob: copia una cadena plugin a plugin con `plugin.copy`, en orden, esperando a que cada copia aterrice;
//  - TemplateStore: carpeta `<datos>/templates/` con los `.RfxChain` (con estado) y el índice `templates.json`.

#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
// ---------------------------------------------------------------------------------------------------------------------
// Respuestas del motor
// ---------------------------------------------------------------------------------------------------------------------
/// Lee la respuesta Ok de `chain.exportRfx` (`exported`, `path`, `warnings`) o de `chain.importRfx` (`imported`,
/// `missing`, `stateNotImported`, `substituted`, `warnings`) según `out.kind`. false si no es un objeto JSON válido.
[[nodiscard]] bool parseChainTransfer(std::string_view json, ChainTransferResult& out);

// ---------------------------------------------------------------------------------------------------------------------
// Plan de copiar / aplicar
// ---------------------------------------------------------------------------------------------------------------------
enum class TransferMode : std::uint8_t
{
    Append, ///< «Añadir al final»
    Replace ///< «Reemplazar»: se quitan antes los plugins del destino
};

enum class TransferBlock : std::uint8_t
{
    None,
    NotFound,    ///< el canal destino ya no existe
    SameChannel, ///< origen y destino son el mismo canal
    Empty,       ///< no hay nada que copiar
    ShowMode,    ///< el modo SHOW bloquea cargar plugins
    NotLinear,   ///< el destino tiene routing libre: se edita en la vista Cadena
    Inactive,    ///< el destino está fuera de la edición
    Limit        ///< no caben los plugins en el cupo de la edición
};

/// Lo que se va a copiar: una cadena de otro canal o una plantilla.
struct TransferSource
{
    int pluginCount = 0;
    double latencyMs = -1.0; ///< suma de latencias; < 0 = no se conoce (plantilla sin dato)
    ChannelId channel;       ///< canal de origen; inválido para una plantilla
    /// Cuántos de ellos gastan cupo de la edición; < 0 = todos. Los plugins que no están en el catálogo quedan como
    /// huecos y el motor no los cuenta (ActiveSet).
    int quotaCount = -1;
};

struct TransferPlan
{
    TransferBlock block = TransferBlock::NotFound;
    std::string blockReason; ///< vacío si se puede; si no, el motivo para el usuario («No permitido: …»)
    ChannelId destination;
    std::string destinationName; ///< «2 · Guitarra»
    TransferMode mode = TransferMode::Append;
    int incoming = 0;         ///< plugins que llegan
    int destinationCount = 0; ///< plugins que tiene el destino ahora
    bool needsChoice = false; ///< el destino ya tiene plugins: hay que elegir «Añadir al final» o «Reemplazar»
    int usedAfter = 0;        ///< plugins de la edición tras la operación
    int limit = 0;            ///< tope de plugins; EditionLimits::kUnlimited si no hay
    bool latencyKnown = false;
    bool exceedsBudget = false; ///< presupuesto > 0 y el total del destino lo supera (a la décima de ms que se enseña)
    double destinationMs = 0.0;
    double totalMs = 0.0;
    double budgetMs = 0.0;
    std::string budgetWarning; ///< «Superará el presupuesto de 5 ms: 6,3 ms»; vacío si no se supera

    [[nodiscard]] bool allowed() const noexcept
    {
        return block == TransferBlock::None;
    }
};

/// Suma de latencias de la cadena del canal (slots activos y sin bypass), en ms.
[[nodiscard]] double chainLatencyMs(const ChannelView& channel);
/// «1 plugin · 0,7 ms a 48 kHz» / «3 plugins · 4,1 ms a 48 kHz»; sin dato de latencia, «3 plugins». UTF-8.
[[nodiscard]] std::string transferSummary(int pluginCount, double latencyMs, double sampleRate);
/// Las piezas de `transferSummary` (WS-314): «1 plugin» y, con latencia, «0,7 ms a 48 kHz». El resumen es esas piezas
/// unidas con « · »; quien recorta el resumen pieza a pieza usa éstas y no parte el texto ya compuesto.
[[nodiscard]] std::vector<std::string> transferSummaryPieces(int pluginCount, double latencyMs, double sampleRate);

// ---------------------------------------------------------------------------------------------------------------------
// Recorte por palabra (WS-102): el texto que no cabe pierde palabras enteras y acaba en «…»; nunca se parte una
// palabra.
// ---------------------------------------------------------------------------------------------------------------------
/// Ancho en px de un texto UTF-8 con la tipografía del panel.
using TextMeasure = std::function<float(const std::string&)>;

/// `text` si cabe en `maxWidth`; si no, las primeras palabras que quepan seguidas de «…». Vacío si ni la primera
/// palabra cabe con el «…».
[[nodiscard]] std::string fitWords(const std::string& text, float maxWidth, const TextMeasure& measure);

/// Título de un panel con un nombre variable: `prefix + name + suffix`. El nombre se recorta por palabra; si ni una
/// palabra cabe se usa `fallback` (el título sin el nombre).
[[nodiscard]] std::string fitTitleWithName(const std::string& prefix, const std::string& name,
                                           const std::string& suffix, const std::string& fallback, float maxWidth,
                                           const TextMeasure& measure);

/// Igual que arriba, pero el título entero sale de `make(nombre)` (una clave del catálogo con el nombre como marcador):
/// el nombre pierde palabras y acaba en «…» hasta que el título cabe; si ni una palabra cabe, `fallback` (WS-314).
[[nodiscard]] std::string fitTitleWithName(const std::function<std::string(const std::string&)>& make,
                                           const std::string& name, const std::string& fallback, float maxWidth,
                                           const TextMeasure& measure);

/// Fila de la lista «Aplicar plantilla…»: «nombre  ·  resumen  ·  fecha». El ancho de la fecha se reserva siempre; lo
/// que se recorta es antes el resumen (pieza a pieza) y luego el nombre (por palabra). Sin fecha, «nombre · resumen».
[[nodiscard]] std::string fitTemplateRow(const std::string& name, const std::string& summary, const std::string& date,
                                         float maxWidth, const TextMeasure& measure);
/// Lo mismo con las piezas del resumen ya separadas (`transferSummaryPieces`), sin partir texto traducido (WS-314).
[[nodiscard]] std::string fitTemplateRow(const std::string& name, const std::vector<std::string>& pieces,
                                         const std::string& date, float maxWidth, const TextMeasure& measure);
/// La fuente que representa la cadena entera del canal (nullopt si no existe).
[[nodiscard]] std::optional<TransferSource> chainSource(const RackState& rack, ChannelId channel);
/// «2 · Guitarra» (sólo «2» si no tiene nombre). UTF-8.
[[nodiscard]] std::string channelDisplayName(const RackState& rack, ChannelId channel);
/// Destinos posibles de «Copiar cadena a…»: todos los canales menos el origen, en el orden del rack.
[[nodiscard]] std::vector<ChannelId> transferTargets(const RackState& rack, ChannelId source);

[[nodiscard]] TransferPlan planTransfer(const RackState& rack, const TransferSource& source, ChannelId destination,
                                        TransferMode mode);

// ---------------------------------------------------------------------------------------------------------------------
// Copiar la cadena plugin a plugin
// ---------------------------------------------------------------------------------------------------------------------
/// Copia los plugins de una cadena a otra con una `plugin.copy` por plugin, en orden. El motor real aplica cada copia
/// cuando llega el delta, así que el siguiente `copyPlugin` espera a verla (no se puede pedir un hueco que el estado
/// aún no tiene). Con una fuente síncrona (el mock) acaba en una sola llamada a `step()`.
class ChainCopyJob
{
public:
    enum class Phase : std::uint8_t
    {
        Running,
        Done,
        Failed
    };

    /// `sources` = ids de los plugins a copiar, en el orden de la cadena de origen.
    ChainCopyJob(std::vector<PluginId> sources, ChannelId destination, const RackState& state);

    /// Envía las copias que se puedan. Llamar tras cada cambio de estado y con el reloj (`nowMs`) para el plazo.
    Phase step(IRackSource& source, std::int64_t nowMs);

    [[nodiscard]] Phase phase() const noexcept
    {
        return phase_;
    }
    [[nodiscard]] CommandResult failure() const noexcept
    {
        return failure_;
    }
    [[nodiscard]] int copied() const noexcept
    {
        return static_cast<int>(landed_);
    }
    [[nodiscard]] int total() const noexcept
    {
        return static_cast<int>(sources_.size());
    }
    [[nodiscard]] ChannelId destination() const noexcept
    {
        return destination_;
    }
    /// Plugins del rack antes de empezar (para el deshacer).
    [[nodiscard]] const std::vector<PluginId>& before() const noexcept
    {
        return before_;
    }

    /// Plazo sin que aterrice la copia que se espera.
    static constexpr std::int64_t kStallMs = 8000;

private:
    std::vector<PluginId> sources_;
    ChannelId destination_;
    std::vector<PluginId> before_;
    std::size_t startCount_ = 0; ///< plugins del destino al empezar
    std::size_t sent_ = 0;       ///< copias enviadas
    std::size_t landed_ = 0;     ///< copias ya visibles en el estado
    std::int64_t lastProgressMs_ = -1;
    Phase phase_ = Phase::Running;
    CommandResult failure_ = CommandResult::Ok;
};

// ---------------------------------------------------------------------------------------------------------------------
// Plantillas guardadas
// ---------------------------------------------------------------------------------------------------------------------
struct TemplatePlugin
{
    PluginKey key;
    std::string name; ///< etiqueta del slot al guardar (o el nombre que trae el .RfxChain importado)
    bool known =
        true; ///< false: importada de un .RfxChain, sin formato ni uid (no se puede comprobar contra el catálogo)

    friend bool operator==(const TemplatePlugin&, const TemplatePlugin&) = default;
};

struct TemplateInfo
{
    std::string name;        ///< único (sin distinguir mayúsculas ni acentos)
    std::string description; ///< opcional
    std::string file;        ///< nombre del archivo dentro de `templates/` («Voz · 2026-11-06.RfxChain»)
    std::string created;     ///< «2026-11-06 12:30» (hora local); lo pone quien guarda
    std::vector<TemplatePlugin> plugins;
    double latencyMs = -1.0; ///< estimada al guardar; < 0 = no se conoce
    double sampleRate = 48000.0;

    friend bool operator==(const TemplateInfo&, const TemplateInfo&) = default;
};

enum class TemplateResult : std::uint8_t
{
    Ok,
    Empty,     ///< nombre vacío
    Duplicate, ///< ya hay una plantilla con ese nombre
    TooLong,
    NotFound,
    NoChange,
    IoError,  ///< no se pudo escribir / copiar / borrar
    NotAChain ///< el archivo elegido no parece un .RfxChain
};
inline constexpr std::size_t kMaxTemplateNameChars = 60;
[[nodiscard]] std::string describeTemplateResult(TemplateResult result);

/// Plantillas del usuario. Con carpeta, el índice se guarda solo tras cada cambio; sin ella vive en memoria.
class TemplateStore
{
public:
    static constexpr int kIndexVersion = 1;
    static constexpr const char* kFolderName = "templates";
    static constexpr const char* kIndexName = "templates.json";
    static constexpr const char* kExtension = ".RfxChain";

    explicit TemplateStore(std::filesystem::path dataDirectory = {});

    /// Lee `templates.json`; false si no existe o está dañado (la lista queda vacía).
    bool load();
    [[nodiscard]] bool persistent() const noexcept
    {
        return !dataDirectory_.empty();
    }
    /// `<datos>/templates`
    [[nodiscard]] std::filesystem::path folder() const;
    [[nodiscard]] std::filesystem::path indexFile() const;
    /// Ruta del `.RfxChain` de la plantilla.
    [[nodiscard]] std::filesystem::path fileOf(const TemplateInfo& info) const;
    /// Ruta con `/` (lo que viaja al motor).
    [[nodiscard]] std::string pathOf(const TemplateInfo& info) const;

    [[nodiscard]] const std::vector<TemplateInfo>& templates() const noexcept
    {
        return templates_;
    }
    [[nodiscard]] const TemplateInfo* find(const std::string& name) const;

    /// Comprueba un nombre nuevo (`ignore` = la plantilla que se renombra).
    [[nodiscard]] TemplateResult checkName(const std::string& name, const std::string& ignore = {}) const;
    /// «<canal> · <fecha>», único («… (2)» si ya existe).
    [[nodiscard]] std::string suggestName(const std::string& channelName, const std::string& date) const;
    /// Nombre de archivo libre y válido en Windows y macOS para ese nombre de plantilla.
    [[nodiscard]] std::string freeFileName(const std::string& name) const;

    /// Crea la carpeta `templates/` (hay que llamarla antes de pedirle al motor que exporte).
    bool ensureFolder() const;
    /// Registra una plantilla cuyo archivo ya escribió el motor. Comprueba nombre y que el archivo exista.
    TemplateResult add(TemplateInfo info);
    TemplateResult rename(const std::string& name, const std::string& newName);
    TemplateResult setDescription(const std::string& name, const std::string& description);
    /// Quita la plantilla y borra su archivo.
    TemplateResult remove(const std::string& name);
    /// Copia un `.RfxChain` de fuera a `templates/` y lo registra. `name` vacío = el nombre del archivo.
    TemplateResult importFile(const std::filesystem::path& source, const std::string& name, std::string created,
                              std::string* nameOut = nullptr);

    /// Guarda el índice (atómico). Sin carpeta, true sin hacer nada.
    bool save() const;

private:
    std::filesystem::path dataDirectory_;
    std::vector<TemplateInfo> templates_;
};

/// Nombres (y formato) de los plugins que una plantilla pide y el catálogo no tiene. Los de una plantilla importada
/// (sin formato ni uid) no se pueden comprobar y no cuentan.
[[nodiscard]] std::vector<std::string> missingTemplatePlugins(const TemplateInfo& info,
                                                              const std::vector<PluginDescription>& catalog);
/// La fuente que representa aplicar la plantilla.
[[nodiscard]] TransferSource templateSource(const TemplateInfo& info);
/// Plugins de un `.RfxChain` de Reaper (texto): el primer texto entre comillas de cada bloque `<VST`, `<AU`, `<CLAP`,
/// `<JS`. Lo usa «Importar .RfxChain…» para enseñar qué trae la plantilla.
[[nodiscard]] std::vector<std::string> pluginNamesInRfxChain(std::string_view text);
/// Fecha y hora local «2026-11-06 12:30».
[[nodiscard]] std::string currentDateTimeText();
/// Solo la fecha «2026-11-06».
[[nodiscard]] std::string currentDateText();
} // namespace backlinedsp::ui
