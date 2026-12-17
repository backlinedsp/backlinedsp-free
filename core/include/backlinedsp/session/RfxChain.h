#pragma once

// Export e import de cadenas `.RfxChain` de Reaper (WS-038). Texto plano: bloque `<FXCHAIN ... >` con un `<VST ...>`
// por plugin y el estado en base64. El formato se implementa sin Reaper a mano: qué está verificado y qué no consta en
// la tarea WS-038. Sin JUCE; todo corre en main (ADR-0003).

#include "backlinedsp/Ids.h"
#include "backlinedsp/edition/EditionLimits.h"
#include "backlinedsp/edition/LimitChecks.h"
#include "backlinedsp/plugins/PluginScanner.h"
#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/session/SessionModel.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp
{
/// Códec del estado que se guarda cuando el estado de Reaper no se entiende (bytes en bruto, sin aplicar).
inline constexpr std::string_view kReaperRawStateCodec = "reaper-raw";

/// Un plugin de la cadena. @thread any @owner valor @blocking no
struct RfxChainPlugin
{
    std::string type;   ///< "VST3", "VST", "AU", "CLAP" (sin la `i` de instrumento)
    std::string name;   ///< "Pro-Q 3"
    std::string vendor; ///< "FabFilter"
    std::string file;   ///< nombre de archivo ("FabFilter Pro-Q 3.vst3"); vacío en AU y CLAP
    std::string uid;    ///< VST3: class ID canónico (32 hex); CLAP: id; vacío si no hay
    std::string label;  ///< nombre personalizado en la cadena; vacío = el del plugin
    bool bypass = false;
    bool offline = false;
    std::string fxid;                ///< GUID `{...}`; vacío = el escritor genera uno determinista
    std::vector<std::byte> rawState; ///< chunk binario tal cual (ya sin base64)
    bool stateUnderstood = false;    ///< true si `rawState` lleva la cabecera reconocida y `state` es el payload
    std::vector<std::byte> state;    ///< estado de JUCE extraído de `rawState` si `stateUnderstood`

    friend bool operator==(const RfxChainPlugin&, const RfxChainPlugin&) = default;
};

/// Cadena completa. @thread any @owner valor @blocking no
struct RfxChain
{
    std::vector<RfxChainPlugin> plugins;
    std::vector<std::string> warnings; ///< avisos de export (canal no lineal, CLAP como comentario...)
    /// WS-334 (fase 4ab, L3): la causa con forma de cada aviso (`engine_texts::causeToText`; vacío = sin forma), del
    /// mismo tamaño y orden que `warnings`. El cliente compone cada elemento con `engine.status.chain.warning`.
    std::vector<std::string> warningCauses;

    friend bool operator==(const RfxChain&, const RfxChain&) = default;
};

/// Aviso de lectura. @thread any @owner valor @blocking no
struct RfxIssue
{
    IssueSeverity severity = IssueSeverity::Warning;
    std::string message;
    int line = 0; ///< 1-based; 0 = no aplica
    /// OJO (R3 de la revisión): a diferencia de `SessionIssue::args` (los `args` del texto), aquí se guarda la CAUSA
    /// entera. WS-334 (fase 4ab, L3): la causa con forma de `message` (`{"code": "chain.parse…", "args": {…}}`, el
    /// texto que da `engine_texts::causeToText`) que el cliente compone con `engine.cause.<código>`; vacío = sin forma.
    /// Último miembro.
    std::string args = {};
};

/// Resultado de leer. Sin `chain` = el texto no es una cadena. @thread any @owner valor @blocking no
struct RfxParseResult
{
    std::optional<RfxChain> chain;
    std::vector<RfxIssue> issues;
};

/// Opciones del escritor. @thread any @owner valor @blocking no
struct RfxWriteOptions
{
    bool fxchainWrapper = true; ///< envolver en `<FXCHAIN ... >`; los `.RfxChain` de Reaper puede que no lo lleven
};

/// Opciones de export. @thread any @owner valor @blocking no
struct RfxExportOptions
{
    /// Escribir el estado con la cabecera provisional (no verificada con Reaper). Apagado por defecto.
    bool embedState = false;
};

/// Texto -> cadena, tolerante: lo desconocido se ignora con un aviso. Pura. @thread any @owner devuelve una copia
/// @blocking no (CPU)
RfxParseResult parseRfxChain(std::string_view text);

/// Cadena -> texto UTF-8 con LF. Determinista. Pura. @thread any @owner devuelve una copia @blocking no (CPU)
std::string writeRfxChain(const RfxChain& chain, const RfxWriteOptions& options = {});

/// Cadena lineal de un canal -> RfxChain. nullopt si el canal no existe. Un canal con routing libre exporta sólo
/// `chain` en orden y deja un aviso. @thread main @owner devuelve una copia @blocking no
std::optional<RfxChain> exportChannelChain(const SessionModel& session, ChannelId channel, const PluginCatalog* catalog,
                                           const RfxExportOptions& options = {});

/// Resultado de importar. @thread any @owner valor @blocking no
struct ImportReport
{
    enum class Status : std::uint8_t
    {
        Ok,
        ChannelNotFound,
        ChannelInactive, ///< el canal está fuera de la edición (límite de canales)
        LimitReached     ///< algún plugin no cabe: la sesión queda intacta
    };

    Status status = Status::Ok;
    int imported = 0;
    std::vector<std::string> missing;          ///< plugins sin binario en esta máquina (quedan como `missing`)
    std::vector<std::string> stateNotImported; ///< plugins cuyo estado no se pudo aplicar (se guarda en bruto)
    std::vector<std::string> substituted;      ///< "Original -> Sustituto"
    std::vector<std::string> warnings;
    std::vector<std::string>
        warningCauses; ///< WS-334 (L3): la causa de cada aviso, paralela a `warnings` (como en `RfxChain`)
    std::optional<LimitError> limit; ///< con Status::LimitReached
};

/// Añade los plugins a `chain` del canal: al final, o desde la posición `slot` (WS-099; fuera de rango = al final).
/// Resuelve por `uid` (catálogo) y si no por nombre+fabricante
/// (`substitutesFor`); si no, queda `missing`. Con `limits` respeta limit.pluginInstances y canales activos; atómica.
/// @thread main @owner modifica `session` @blocking no
ImportReport importChainIntoChannel(SessionModel& session, ChannelId channel, const RfxChain& chain,
                                    const PluginCatalog* catalog, const EditionLimits* limits,
                                    std::optional<int> slot = std::nullopt);
} // namespace backlinedsp
