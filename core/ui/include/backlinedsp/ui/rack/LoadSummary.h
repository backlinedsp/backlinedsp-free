#pragma once

// WS-223 (b): resumen de lo que pasó al abrir una sesión. El motor emite unos cuarenta avisos de carga
// (`Notice::loadId`): aquí se agrupan por carga y se componen el resumen («Al abrir «X» se corrigieron 3 cosas y falta
// 1 plugin.») y las líneas de «Ver detalles» (etiqueta + texto del motor TAL CUAL). Lógica pura y sin JUCE; los textos
// viven AQUÍ, en un único sitio (irán a traducción en WS-221).
//
// Qué cuenta: «corregido» = aviso de carga Warning que no es `session.foreignDataKept` (el motor cambió, descartó o
// conservó algo). En el detalle cada línea lleva la etiqueta de lo que PASÓ (CORREGIDO / DESCARTADO / CONSERVADO) según
// su código (`outcomeOf`); un código que no está en la tabla se etiqueta CORREGIDO. El texto de cada línea se compone
// con los `args` del aviso en el idioma de la interfaz (WS-334 4c; sin `args`, o si la composición falla, el texto del
// motor tal cual). Los Error se cuentan aparte; «falta» = plugin de la sesión sin instalar (lo dice el estado:
// `missing`); «otra versión» = `session.foreignDataKept`.
// @thread main

#include <cstdint>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
struct LoadNotice
{
    std::string code;    ///< "session.gainOutOfRange", "session.foreignDataKept"…
    std::string message; ///< texto del motor (ya nombra el canal o el cue)
    bool error = false;  ///< nivel Error (no es una corrección: se cuenta aparte)
    /// WS-334 (4c): `args` del aviso (JSON como texto; vacío = motor anterior). Sólo compone el texto de la línea en el
    /// idioma de la interfaz; la identidad (reentregas) sigue por `code` y `message`.
    std::string args = {};
};

struct MissingPlugin
{
    std::string name;   ///< etiqueta del plugin
    std::string format; ///< "VST3", "CLAP", "AU"
    friend bool operator==(const MissingPlugin&, const MissingPlugin&) = default;
};

enum class DetailKind : std::uint8_t
{
    Error,
    Missing,
    Corrected, ///< el motor cambió algo (un valor fuera de rango, un alcance no soportado…)
    Discarded, ///< el motor quitó algo (una referencia que no existe, un envío sin destino…)
    Kept,      ///< el motor no lo entiende y lo conserva tal cual (tipo de canal desconocido…)
    OtherVersion
};

struct DetailLine
{
    DetailKind kind = DetailKind::Corrected;
    std::string label; ///< «ERROR», «FALTA», «CORREGIDO», «DESCARTADO», «CONSERVADO», «OTRA VERSIÓN»
    std::string text;
};

struct LoadReport
{
    std::string sessionName;
    std::vector<DetailLine> lines; ///< en orden estable: faltan, corregido, otra versión
    int errors = 0;
    int missing = 0;
    int corrected = 0; ///< corregido + descartado + conservado: «se corrigieron N cosas» las cuenta todas
    bool foreign = false;
};

/// Qué hizo el motor con lo que avisa un código de carga (Corrected, Discarded o Kept). Un código desconocido:
/// Corrected.
[[nodiscard]] DetailKind outcomeOf(const std::string& code);
/// El resumen de una línea; vacío si la carga no dio nada que contar.
[[nodiscard]] std::string summaryText(const LoadReport& report);
/// «Al abrir «X»» (título del panel de detalles).
[[nodiscard]] std::string detailsTitle(const LoadReport& report);
/// Todo el listado como texto para pegar (nombre de la sesión, fecha y una línea por aviso).
[[nodiscard]] std::string copyText(const LoadReport& report, const std::string& dateText);

/// Agrupa por carga lo que va llegando y mantiene el informe de la carga ACTUAL. Una carga nueva (otro `loadId` mayor,
/// o otra sesión) vacía el informe y sube `serial()`. Reentregas del mismo aviso (el motor reenvía los de la última
/// carga al reconectar) no se cuentan dos veces.
class LoadTracker
{
public:
    /// Un aviso de carga. true si el informe cambió.
    bool onNotice(std::uint64_t loadId, const LoadNotice& notice);
    /// La sesión que muestra la ventana (otro `id` = otra carga). true si cambió algo.
    bool setSession(const std::string& sessionId, const std::string& name);
    /// Los plugins de la sesión sin instalar, según el estado. true si cambió.
    bool setMissing(const std::vector<MissingPlugin>& missing);

    [[nodiscard]] const LoadReport& report() const noexcept
    {
        return report_;
    }
    /// Crece con cada carga (la primera sesión vista cuenta como la 1).
    [[nodiscard]] std::uint64_t serial() const noexcept
    {
        return serial_;
    }

private:
    void beginLoad();
    void rebuild();
    std::string sessionId_;
    std::uint64_t loadId_ = 0;
    std::uint64_t serial_ = 0;
    bool pendingSession_ = false; ///< una carga se abrió por sus avisos y falta el estado de su sesión
    std::vector<MissingPlugin> missing_;
    std::vector<LoadNotice> notices_;
    LoadReport report_;
};
} // namespace backlinedsp::ui
