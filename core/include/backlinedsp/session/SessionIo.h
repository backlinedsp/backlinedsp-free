#pragma once

// Lectura y escritura de `.backline` (WS-015): JSON UTF-8 sin BOM, LF, sangría de 2, orden de claves estable,
// nlohmann::ordered_json en la implementación (ADR-0004 §1). Escritura atómica: `.tmp`, flush y rename; el guardado
// manual deja `.bak` (ADR-0004 §7).

#include "backlinedsp/session/SessionModel.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp
{
/// Gravedad de un aviso de carga. @thread any @owner valor @blocking rt
enum class IssueSeverity : std::uint8_t
{
    Info,
    Warning, ///< se cargó con pérdidas recuperables (dispositivo distinto, blob con sha256 erróneo, plugin faltante)
    Error    ///< no se pudo cargar
};

/// Aviso de carga, con la ruta JSON Pointer del dato afectado. @thread any @owner valor @blocking no
struct SessionIssue
{
    IssueSeverity severity = IssueSeverity::Info;
    std::string code;    ///< "session.pluginStateHash", "session.newerSchema"…
    std::string message; ///< texto para el usuario
    std::string pointer; ///< "/plugins/1/state"
    /// WS-334 (2a3): forma de la causa en `engine.cause.<code>` si el aviso la tiene («open»/«read» en
    /// `session.fileUnreadable`); vacío = sin forma (el cliente enseña `message`).
    std::string causeForm = {};
    /// WS-334 (fase 4ab, C3): los `args` (JSON de un objeto, con su `form` si la forma lo lleva) con los que el cliente
    /// recompone `message` en su idioma: como aviso, `engine.notice.<code>`; si la incidencia es un error (el motivo de
    /// que la sesión no abra), `engine.cause.<code>`. Los sujetos van como piezas (causas `session.label.*`...). Vacío
    /// = sin forma (el cliente enseña `message`). Último miembro: los sitios que inicializan por posición siguen
    /// valiendo.
    std::string args = {};
};

/// Resultado de leer una sesión. @thread any @owner valor @blocking no
struct SessionParseResult
{
    std::optional<SessionModel> session; ///< sin valor si hubo un Error
    std::vector<SessionIssue> issues;
    bool readOnly = false; ///< schemaVersion mayor que kSessionSchemaVersion: obliga a "Guardar como"
    /// WS-230 (b): el archivo traía `format: "workstage.session"` (formato antiguo). Se abre igual; al guardar se
    /// escribe `backlinedsp.session` en un `.backline` nuevo.
    bool importedLegacyFormat = false;
};

/// JSON -> modelo, aplicando migraciones si schemaVersion es menor. Pura. @thread any @owner devuelve una copia
/// @blocking no (CPU)
SessionParseResult parseSession(std::string_view json);

/// WS-195: quita `key` de unas claves desconocidas (texto JSON de un objeto), respetando el orden de las demás; si no
/// queda ninguna, las deja vacías. Con un texto vacío o que no es un objeto, no cambia nada.
/// @thread main @owner modifica `unknown` @blocking no (CPU)
void eraseUnknownKey(UnknownKeys& unknown, std::string_view key);

/// WS-195 (d): vacía las claves desconocidas guardadas para envíos, nodos y conexiones del canal que ya no existen (se
/// llama tras cada edición: una conexión recreada igual nace sin las claves de la anterior). WS-195 (e): y marca como
/// descartadas, de forma permanente, las piezas enteras desconocidas del canal si su topología conocida ya no es la de
/// la carga. @thread main @owner modifica `channel.foreign` @blocking no
void pruneForeignRoutingKeys(ChannelModel& channel);

/// WS-195 (e): lo que un canal trae de una versión posterior en su ruteo (envíos, nodos y conexiones que esta versión
/// no sabe leer: no entran en el grafo ni en el estado, se guardan tal cual) y si se perderán al guardar. Es el dato
/// del aviso de la parte f. @thread any @owner valor @blocking no
struct ForeignRoutingStatus
{
    std::size_t sends = 0;   ///< envíos desconocidos
    std::size_t nodes = 0;   ///< nodos desconocidos
    std::size_t routing = 0; ///< conexiones desconocidas
    /// La topología conocida del canal ya no es la de la carga (D2): estas piezas no se escribirán al guardar.
    bool dropped = false;
};

/// Estado de las piezas desconocidas del ruteo de `channel`. @thread any @owner valor @blocking no (CPU)
[[nodiscard]] ForeignRoutingStatus foreignRoutingStatus(const ChannelModel& channel);

/// Modelo -> JSON con el formato de ADR-0004 §1 (sha256 y base64 de los blobs incluidos). Pura.
/// @thread any @owner devuelve una copia @blocking no (CPU)
std::string serializeSession(const SessionModel& session);

/// Lee y parsea un archivo. @thread main o disk @owner devuelve una copia @blocking sí (E/S de disco)
SessionParseResult loadSessionFile(const std::filesystem::path& file);

/// Resultado de una escritura. @thread any @owner valor @blocking no
struct SessionWriteResult
{
    bool ok = false;
    std::string error; ///< el motivo en español
    /// WS-334 (2a3): el motivo con forma (ver `AtomicWriteResult`); vacíos si no lo tiene.
    std::string causeCode = {};
    std::string causeDetail = {};
};

/// Escribe de forma atómica (`.tmp` + flush + rename, ReplaceFileW en Windows). `keepBackup` deja `.bak` del anterior.
/// @thread disk (autosave) o main (guardado manual) @owner sin transferencia @blocking sí (E/S de disco)
SessionWriteResult saveSessionFile(const std::filesystem::path& file, const SessionModel& session, bool keepBackup);
} // namespace backlinedsp
