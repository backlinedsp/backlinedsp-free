#pragma once

// Mensajes del protocolo que no son comandos: handshake, estado completo, deltas, respuestas, avisos, medidores y
// despedida. Sobre JSON común: {"type": "...", "id": <entero, opcional>, "data": {...}} (docs/protocol.md).
// Los fragmentos JSON libres (estado, valores de delta, datos de respuesta) viajan como texto ya serializado para que
// esta cabecera no dependa de la biblioteca JSON.

#include "backlinedsp/Ids.h"
#include "backlinedsp/audio/Meters.h"
#include "backlinedsp/edition/EditionLimits.h"
#include "backlinedsp/protocol/Protocol.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp
{
/// Texto JSON ya serializado (un valor JSON completo). @thread any @owner valor @blocking no
using JsonText = std::string;

/// `hello` (cliente -> motor), primer mensaje de toda conexión. @thread any @owner valor @blocking no
struct Hello
{
    static constexpr std::string_view type = "hello";
    ProtocolVersion protocolVersion = kProtocolVersion;
    ClientKind clientKind = ClientKind::DesktopUi;
    std::string clientName; ///< "BacklineDSP Free 0.1.0 (desktop)", "iPad de FOH"…
    std::string token;      ///< token de engine.json (local) o de emparejamiento (remoto, WS-037)
    /// WS-198: pid del proceso del cliente (`hello.pid`); 0 = no lo dice. El motor sólo lo acepta de un cliente
    /// `desktop` local (token de engine.json desde 127.0.0.1) y lo vigila para saber si su proceso muere.
    std::int64_t processId = 0;
};

/// `welcome` (motor -> cliente), respuesta a un `hello` aceptado. @thread any @owner valor @blocking no
struct Welcome
{
    static constexpr std::string_view type = "welcome";
    ProtocolVersion protocolVersion = kProtocolVersion;
    std::string engineVersion;
    std::string product;    ///< nombre visible que inyecta la app ("BacklineDSP Free"); el motor no decide la edición
    std::string instanceId; ///< el mismo de engine.json y /api/health
    std::uint32_t clientId = 0;
    std::vector<std::string> modules; ///< ModuleRegistry::ids()
    EditionLimits limits;
};

/// `state.full` (motor -> cliente): documento de estado completo en una revisión. @thread any @owner valor
/// @blocking no
struct StateFull
{
    static constexpr std::string_view type = "state.full";
    std::uint64_t revision = 0;
    JsonText state; ///< objeto JSON con la forma de docs/protocol.md, "Documento de estado"
};

/// Operación de un delta: subconjunto de JSON Patch (RFC 6902). @thread any @owner valor @blocking rt
enum class DeltaOpKind : std::uint8_t
{
    Add,
    Replace,
    Remove
};

/// Una operación sobre el documento de estado; `path` es un JSON Pointer ("/plugins/pl2/params/1001/value").
/// @thread any @owner valor @blocking no
struct DeltaOp
{
    DeltaOpKind op = DeltaOpKind::Replace;
    std::string path;
    JsonText value; ///< vacío en Remove
};

/// Comando que provocó un delta, para que su cliente lo empareje con la respuesta. @thread any @owner valor
/// @blocking rt
struct DeltaCause
{
    std::uint32_t clientId = 0;
    std::uint64_t requestId = 0;
    std::string source; ///< "midi" u "osc" (WS-018): el cambio lo provocó el control externo; sin clientId ni id
};

/// `delta` (motor -> clientes): revision = anterior + 1; un salto indica pérdida y el cliente pide `state.get`.
/// @thread any @owner valor @blocking no
struct Delta
{
    static constexpr std::string_view type = "delta";
    std::uint64_t revision = 0;
    std::optional<DeltaCause> cause; ///< sin valor si el cambio no vino de un comando (plugin, MIDI, xrun…)
    std::vector<DeltaOp> ops;
};

/// Error con código estable. @thread any @owner valor @blocking no
struct ErrorInfo
{
    ErrorCode code = ErrorCode::Internal;
    std::string message; ///< texto para el usuario, en el idioma del motor
    JsonText details;    ///< objeto opcional ({"used": 5, "max": 5}); vacío si no hay
    /// WS-260 (e1): código de un módulo del motor que no es de core ("license.required", "acme.diag.busy"). Si no está
    /// vacío viaja en `code` en lugar del código de core (`code` vale Internal); al leer, un `code` que no es de core
    /// se guarda aquí con `code` = Internal. Vacío en todo lo de core: su JSON no cambia.
    std::string moduleCode;
    /// WS-334 (fase 2a1, ADR-0019 §9): argumentos para componer `message` en el idioma del cliente
    /// (`i18n::trJson("engine.error." + code[.form], args)`): objeto JSON plano con las mismas reglas que
    /// `Notice::args` (datos como texto, enteros, `form`, como mucho una causa). Vacío = este error no tiene forma en
    /// los catálogos y todos los clientes muestran `message`, que siempre va en español como respaldo. Es propio:
    /// `details` sigue siendo dato para la lógica del cliente ({"used": 5, "max": 5}) y no se reutiliza. Opcional en el
    /// JSON: sólo se escribe si no está vacío y se lee como un objeto. Último miembro: hay inicializaciones por
    /// posición de `ErrorInfo`.
    JsonText args;
};

/// `result` (motor -> cliente): respuesta a un comando con `id`. Llega después de los deltas que provocó.
/// @thread any @owner valor @blocking no
struct Result
{
    static constexpr std::string_view type = "result";
    std::uint64_t requestId = 0;
    bool ok = false;
    std::uint64_t revision = 0; ///< revisión del estado tras aplicar el comando
    std::optional<ErrorInfo> error;
    JsonText data; ///< respuesta de consultas ({"nodeId": "pl3"}, lista de dispositivos…); vacío si no hay
};

/// `error` (motor -> cliente) fuera de un comando: handshake rechazado o mensaje ilegible. Tras uno de handshake el
/// motor cierra la conexión. @thread any @owner valor @blocking no
struct ErrorMessage
{
    static constexpr std::string_view type = "error";
    ErrorInfo error;
};

/// Gravedad de un aviso. @thread any @owner valor @blocking rt
enum class NoticeLevel : std::uint8_t
{
    Info,
    Warning,
    Error
};

/// `notice` (motor -> clientes): aviso para el usuario que no es estado (plugin faltante, dispositivo perdido…).
/// @thread any @owner valor @blocking no
struct Notice
{
    static constexpr std::string_view type = "notice";
    NoticeLevel level = NoticeLevel::Info;
    std::string code; ///< "audio.deviceLost", "session.pluginMissing"…
    std::string message;
    /// WS-195 (f): identificador de la carga de sesión cuyo aviso es (`session.foreignDataKept`,
    /// `session.inputGainClamped`…); crece con cada carga (`session.load`, sesión nueva, sesión de arranque). 0 = no es
    /// un aviso de carga. Es opcional en el JSON (sólo se escribe si no es 0): quien no lo conoce lo ignora. Con él, un
    /// cliente que se reconecta no vuelve a enseñar un aviso que ya enseñó (el motor se lo reenvía al reconectar: ver
    /// CommandHandler::noticesForNewClient).
    std::uint64_t loadId = 0;
    /// WS-252 (b): motivo del aviso para quien lo trate sin leer el texto (`solo.cleared`: "listenOutputsChanged",
    /// "deviceChanged"; "listenChanged" es el valor legado). Opcional en el JSON (sólo se escribe si no está vacío):
    /// quien no lo conoce lo ignora.
    std::string reason;
    /// WS-257: plugin del que habla el aviso; en el JSON `"nodeId": "pl3"` (el nombre que usan las órdenes). Opcional:
    /// sólo se escribe si es válido y quien no lo conoce lo ignora. Sin asignar (0) = el aviso no es de un plugin.
    PluginId nodeId;
    /// WS-257: canal o bus del que habla el aviso; en el JSON `"channelId": "ch2"`. Opcional, como `nodeId`. Un aviso
    /// lleva como mucho uno de los dos.
    ChannelId channelId;
    /// WS-334 (ADR-0019 §9, enmienda): argumentos para componer el texto en el idioma del cliente
    /// (`i18n::trJson("engine.notice." + code, args)`): objeto JSON plano con textos que son datos (nombre de plugin o
    /// de canal, texto de un plugin o de un driver), enteros, `form` y como mucho una causa `{"code", "args"}`. Vacío =
    /// este aviso no tiene forma en los catálogos y todos los clientes muestran `message`, que siempre va en español
    /// como respaldo (CLI, informe y clientes antiguos). Opcional en el JSON: sólo se escribe si no está vacío y al
    /// leer sólo se acepta un objeto. Último miembro: hay inicializaciones por posición de `Notice`.
    JsonText args;
};

/// `meters` (motor -> clientes suscritos), a la frecuencia pedida y como máximo kMeterRateHz.
/// @thread any @owner valor @blocking no
struct MetersFrame
{
    static constexpr std::string_view type = "meters";
    std::uint64_t seq = 0;
    std::vector<MeterReading> readings;
};

/// `ping` (cliente -> motor) cada kPingIntervalMs: latido de aplicación. @thread any @owner valor @blocking no
struct Ping
{
    static constexpr std::string_view type = "ping";
    std::uint64_t seq = 0;
};

/// `pong` (motor -> cliente), respondido desde main: si llega, el hilo de mensajes del motor está vivo. audioBlocks
/// distingue "motor colgado" (sin pong) de "audio parado" (pong con audioBlocks quieto).
/// @thread any @owner valor @blocking no
struct Pong
{
    static constexpr std::string_view type = "pong";
    std::uint64_t seq = 0;
    std::uint64_t revision = 0;
    std::uint64_t audioBlocks = 0; ///< DeviceBlock::blockIndex del último bloque procesado
    /// WS-050: reloj monótono del motor en ms desde su arranque (el de `engine.panic.since`): el cliente calcula con él
    /// cuánto lleva activo el pánico. 0 en motores anteriores.
    std::uint64_t clockMs = 0;
    /// WS-112: lo contestó el hilo de red porque main está en una operación larga declarada (cargar un plugin): la
    /// revisión y `audioBlocks` son los del momento en que empezó y `clockMs` avanza con el reloj. En JSON sólo
    /// aparece cuando es true.
    bool busy = false;
};

/// `bye` (cliente -> motor) antes de cerrar a propósito; sin él, el motor trata el cierre como caída (ADR-0003 §b).
/// @thread any @owner valor @blocking no
struct Bye
{
    static constexpr std::string_view type = "bye";
    std::string reason;
};
} // namespace backlinedsp
