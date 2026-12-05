#pragma once

// Protocolo motor <-> clientes (WS-017, ADR-0003, docs/protocol.md): versión, constantes de transporte, tipos de
// cliente y códigos de error. WebSocket + JSON en v1; medidores binarios en v1.1.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace backlinedsp
{
/// Versión del protocolo; en JSON, "1.0". Si la mayor difiere, el cliente no opera (ADR-0003 §c.4).
/// @thread any @owner valor @blocking rt
struct ProtocolVersion
{
    int majorVersion = 1;
    int minorVersion = 0;

    friend constexpr bool operator==(const ProtocolVersion&, const ProtocolVersion&) noexcept = default;
};

/// Versión que habla este build.
inline constexpr ProtocolVersion kProtocolVersion{1, 0};

/// Puerto por defecto en 127.0.0.1 y último del rango de reintento (ADR-0003 §c.3). HTTP (/api/health, /api/state)
/// va en el mismo puerto que el WebSocket con ix::HttpServer (comprobado en WS-017): `httpPort` es siempre el puerto
/// WebSocket. kHttpPortFallbackOffset quedó sin uso. El puerto real se publica en engine.json.
inline constexpr std::uint16_t kDefaultPort = 9470;
inline constexpr std::uint16_t kLastPort = 9479;
inline constexpr std::uint16_t kHttpPortFallbackOffset = 1;

/// Latido de aplicación (SPIKE-ipc, recomendación 2): el cliente envía `ping` cada kPingIntervalMs y el motor
/// responde `pong` desde main (no desde el hilo de red), con la revisión y el contador de bloques de audio. Sin
/// `pong` en kMissedPingsBeforeDrop intervalos, el cliente da el motor por colgado; sin `ping`, el motor da el cliente
/// por caído (ADR-0003 §b: 3 pings, 1 s). Un crash se detecta antes, por el cierre del socket. El ping de
/// ixwebsocket no sirve: va en segundos enteros y lo contesta el hilo de red.
inline constexpr int kPingIntervalMs = 333;
inline constexpr int kMissedPingsBeforeDrop = 3;

/// Mensajes en cola por cliente; si se llena se descartan sus deltas y recibe `state.full` (ADR-0003). WS-007 no la
/// llenó (medidores a 30 Hz y deltas caben de sobra); revisar con el remoto por wifi (WS-037).
inline constexpr std::size_t kClientOutboxCapacity = 256;

/// WS-112: tope de órdenes recibidas y aún sin despachar por main, por cliente y en total. Lo que pasa del tope se
/// rechaza en el hilo de red con `engine.busy` (`details.reason = "commandQueueFull"`). Antes la cola no tenía tope:
/// con main saturado (WS-107) la memoria y la latencia crecían sin límite. Los clientes ya limitan sus `param.set`
/// (30 ms por parámetro en el remoto) y las ráfagas legítimas (plantillas, conexión) son de decenas de órdenes.
inline constexpr std::size_t kMaxPendingCommandsPerClient = 256;
inline constexpr std::size_t kMaxPendingCommands = 1024;

/// WS-112: tiempo máximo que un pump() de main dedica a despachar órdenes; lo que quede espera al siguiente (los `ping`
/// pendientes se contestan antes que las órdenes). Así una inundación no retrasa el latido ni el resto de main.
inline constexpr int kPumpCommandBudgetMs = 20;

/// WS-112: mientras main está en una operación larga declarada (instanciar un plugin en frío: 1,1 s medido en
/// WS-107), el hilo de red contesta los `ping` con `busy: true` durante como mucho este tiempo desde que empezó.
/// Pasado el tope deja de contestar y el cliente da el motor por colgado, como con cualquier otro bloqueo.
inline constexpr int kMainBusyPongMaxMs = 10000;

/// WS-219 (b2, ADR-0018): «Escuchar entrada». `channel.listenInput on:true` vale kInputListenLeaseMs; el cliente la
/// renueva cada kInputListenRenewMs desde su hilo de interfaz (nunca desde el de red, que es el del `ping`). Sin
/// renovar, el motor la suelta y avisa (`channel.listenExpired`).
inline constexpr int kInputListenLeaseMs = 2000;
inline constexpr int kInputListenRenewMs = 500;
/// WS-220 (a): `plugin.listenBypass` («Escuchar sin plugin») usa la misma retención y la misma cadencia de renovación.
/// Sin renovar, el motor la suelta y avisa (`plugin.listenExpired`).

/// Agregación de deltas de parámetros (un `delta` por intervalo con el último valor de cada parámetro). WS-007 midió
/// 0,5 ms de ida y vuelta por localhost: el intervalo domina la latencia del eco y puede bajar si la UI lo pide.
inline constexpr int kDeltaFlushIntervalMs = 20;

/// Reconexión del cliente con backoff (ADR-0003 §c.5) y arranque del motor desde la UI (ADR-0003 §c.2). WS-007:
/// reconexión al motor relanzado en 1,8-4,6 s, dominada por la apertura del dispositivo; 10 s deja margen.
inline constexpr int kReconnectBackoffMinMs = 100;
inline constexpr int kReconnectBackoffMaxMs = 2000;
inline constexpr int kEngineStartPollMs = 100;
inline constexpr int kEngineStartTimeoutMs = 10000;

/// Tipo de cliente declarado en `hello`. @thread any @owner valor @blocking rt
enum class ClientKind : std::uint8_t
{
    DesktopUi, ///< "desktop": UI de escritorio local; con el token de engine.json no cuenta en remoteClients
    Remote,    ///< "remote": remoto web (tablet)
    Cli,       ///< "cli": backlinedsp-cli y scripts
    Mirror     ///< "mirror": máquina espejo (Pro, post-v1)
};

/// Nombre en JSON de ClientKind. @thread any @owner valor @blocking rt
[[nodiscard]] constexpr std::string_view toString(ClientKind kind) noexcept
{
    constexpr std::array<std::string_view, 4> names{"desktop", "remote", "cli", "mirror"};
    return names[static_cast<std::size_t>(kind)];
}

/// Códigos de error de `result` y `error`; el texto JSON está en kErrorCodeNames.
/// @thread any @owner valor @blocking rt
enum class ErrorCode : std::uint8_t
{
    ProtocolBadMessage,
    ProtocolUnknownType,
    ProtocolVersionMismatch,
    ProtocolHandshakeRequired,
    AuthInvalidToken,
    AuthOriginRejected,
    LimitChannels,
    LimitPluginInstances,
    LimitRemoteClients,
    NotFoundNode,
    NotFoundChannel,
    NotFoundParam,
    NotFoundSnapshot,
    NotFoundPlugin,
    PluginLoadFailed,
    PluginLayoutUnsupported,
    PluginNoEditor,
    SessionIo,
    SessionReadOnly,
    AudioDeviceFailed,
    ShowLocked,
    EngineBusy,
    NotFoundEndpoint,     ///< WS-025: extremo de conexión inexistente (canal, plugin o nodo)
    NotFoundConnection,   ///< WS-025: la conexión que se quiere quitar no existe
    RoutingCycle,         ///< WS-025: la conexión o el envío crearía un ciclo
    RoutingNoSidechain,   ///< WS-025: el plugin se preparó sin bus de sidechain
    RoutingNotLinear,     ///< WS-025: el canal no es una cadena y no se puede volver a forma lineal
    RoutingBadEndpoint,   ///< WS-025: extremo con dirección o destino imposible
    ControlInvalidSource, ///< WS-025: origen MIDI de un binding no válido
    ControlNotFoundBinding,
    ControlDeviceNotFound,
    ControlOscPortBusy,
    NotFoundBlacklist,      ///< WS-025 (b): el archivo no está en la lista negra del escáner
    PluginNoThumbnail,      ///< WS-086 (b): no hay miniatura viva ni de catálogo
    ChannelInputNotAudible, ///< WS-219 (b2): la entrada del canal no llega a su salida; «Escuchar entrada» no hace nada
    RoutingListenOverlap, ///< WS-252 (b): una salida de escucha sería también la salida de un canal o bus (o al revés)
    SessionNothingToRevert, ///< WS-249 (a): `session.revert` sin una sesión recuperada de un autoguardado
    Internal
};

/// Texto JSON de cada ErrorCode, en el mismo orden que el enum (docs/protocol.md, "Códigos de error").
inline constexpr std::array<std::string_view, 38> kErrorCodeNames{"protocol.badMessage",
                                                                  "protocol.unknownType",
                                                                  "protocol.versionMismatch",
                                                                  "protocol.handshakeRequired",
                                                                  "auth.invalidToken",
                                                                  "auth.originRejected",
                                                                  "limit.channels",
                                                                  "limit.pluginInstances",
                                                                  "limit.remoteClients",
                                                                  "notFound.node",
                                                                  "notFound.channel",
                                                                  "notFound.param",
                                                                  "notFound.snapshot",
                                                                  "notFound.plugin",
                                                                  "plugin.loadFailed",
                                                                  "plugin.layoutUnsupported",
                                                                  "plugin.noEditor",
                                                                  "session.io",
                                                                  "session.readOnly",
                                                                  "audio.deviceFailed",
                                                                  "show.locked",
                                                                  "engine.busy",
                                                                  "notFound.endpoint",
                                                                  "notFound.connection",
                                                                  "routing.cycle",
                                                                  "routing.noSidechain",
                                                                  "routing.notLinear",
                                                                  "routing.badEndpoint",
                                                                  "control.invalidSource",
                                                                  "control.notFoundBinding",
                                                                  "control.deviceNotFound",
                                                                  "control.oscPortBusy",
                                                                  "notFound.blacklist",
                                                                  "plugin.noThumbnail",
                                                                  "channel.inputNotAudible",
                                                                  "routing.listenOverlap",
                                                                  "session.nothingToRevert",
                                                                  "internal"};

static_assert(kErrorCodeNames.size() == static_cast<std::size_t>(ErrorCode::Internal) + 1);

/// Texto JSON de un código. @thread any @owner valor @blocking rt
[[nodiscard]] constexpr std::string_view toString(ErrorCode code) noexcept
{
    return kErrorCodeNames[static_cast<std::size_t>(code)];
}

/// Inverso de toString(ErrorCode). @thread any @owner valor @blocking rt
[[nodiscard]] constexpr std::optional<ErrorCode> parseErrorCode(std::string_view text) noexcept
{
    for (std::size_t i = 0; i < kErrorCodeNames.size(); ++i)
        if (kErrorCodeNames[i] == text)
            return static_cast<ErrorCode>(i);
    return std::nullopt;
}
} // namespace backlinedsp
