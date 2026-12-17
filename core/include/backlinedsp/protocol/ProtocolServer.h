#pragma once

// Servidor del protocolo en el motor (WS-017) y descubrimiento del motor por la UI (ADR-0003 §c). La E/S de red corre
// en el hilo Network; todo lo que toca el modelo corre en main: el servidor encola lo entrante y main lo despacha con
// pump(). Network y main no son de tiempo real: entre ellos valen colas con mutex.

#include "backlinedsp/protocol/Commands.h"
#include "backlinedsp/protocol/Messages.h"
#include "backlinedsp/protocol/Protocol.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace backlinedsp
{
// --- WS-179 (c) ---
/// `panic.set` no ocupa hueco en la cola de órdenes (kMaxPendingCommandsPerClient) y se despacha antes que ella; tiene
/// la suya, con este tope por cliente (muy por encima de un humano). Por encima, y sólo entonces, `engine.busy` con
/// `reason: "panicQueueFull"`: así un cliente que inunda no puede llenar la memoria ni dejar a main sin servicio. Las
/// 16 encoladas se aplican en orden; la rechazada se puede reintentar. El rechazo cuenta en
/// CommandQueueStats::rejectedClient.
inline constexpr std::size_t kMaxPendingPanicPerClient = 16;
// --- fin WS-179 (c) ---

/// Configuración del servidor. @thread main @owner valor @blocking no
struct ServerConfig
{
    std::uint16_t firstPort = kDefaultPort;
    std::uint16_t lastPort = kLastPort;
    bool allowLan = false;                   ///< false = sólo 127.0.0.1; la LAN se abre al activar el remoto (WS-037)
    std::string localToken;                  ///< el de engine.json
    std::string instanceId;                  ///< el de engine.json; lo devuelve /api/health
    std::string engineVersion;               ///< lo devuelve /api/health
    std::vector<std::string> allowedOrigins; ///< `Origin` de navegador permitidos (remoto web)
    std::filesystem::path staticRoot;        ///< build de remote-ui/ que sirve el motor; vacío = no sirve
    std::function<bool(std::string_view)> isPairingTokenValid; ///< tokens de emparejamiento (WS-037); vacío = ninguno
    std::function<void()> wakeMain; ///< llamado desde Network cuando hay algo para pump(); p. ej. callAsync en JUCE
    // --- WS-179 (c) ---
    /// Pánico urgente: el hilo de red lo llama al recibir `panic.set {on: true}` de un cliente que ya recibió
    /// `welcome`, antes de encolar la orden, para que el audio entre en pánico sin esperar a main
    /// (UrgentPanic::request). Debe volver enseguida, sin bloquear ni asignar. Vacío = sin atajo (la orden sólo se
    /// adelanta en la cola).
    std::function<void()> urgentPanic;
    /// Main, una vez por cada llamada a urgentPanic, siempre después de entregar esa orden a CommandHandler::onCommand,
    /// que aplica PanicSet dentro de la llamada (UrgentPanic::acknowledge). Invariante «contado ⇒ aplicado»: la orden
    /// se entrega aunque su cliente se haya desconectado, aunque el servidor no pudiera reatar el puerto y también al
    /// parar (stop() la entrega antes de descartar el resto de la cola).
    std::function<void()> urgentPanicDone;
    // --- fin WS-179 (c) ---
    // --- WS-260 (e1) ---
    /// Prefijos "<id>." de los módulos activos que atienden órdenes (ADR-0015 I2). Un ExtensionCommand cuyo `name` no
    /// empieza por ninguno se contesta en el hilo de red exactamente como un `type` desconocido, sin ocupar la cola ni
    /// llegar a main. Vacío (la Free) = toda orden de módulo es un tipo desconocido. Fijo desde start().
    std::vector<std::string> extensionPrefixes;
    // --- fin WS-260 (e1) ---
};

/// Cliente conectado y autenticado. @thread main @owner valor @blocking no
struct ClientInfo
{
    std::uint32_t clientId = 0;
    ClientKind kind = ClientKind::DesktopUi;
    std::string name;
    std::string address;  ///< "127.0.0.1:53122"
    bool localUi = false; ///< token de engine.json desde localhost: no cuenta en EditionLimits::remoteClients
};

/// Respuesta diferida a un comando: llamar una sola vez, en main. @thread main @owner valor @blocking no
using ReplyFn = std::function<void(Result result)>;

/// Lo que el motor hace con lo que llega por el protocolo. Lo implementa el composition root del rol motor.
/// @thread main @owner composition root del motor; el servidor sólo lo toma prestado @blocking ver métodos
class CommandHandler
{
public:
    virtual ~CommandHandler() = default;

    /// Cliente con token válido: datos de `welcome`, o error para rechazarlo (versión mayor distinta,
    /// limit.remoteClients…). @thread main @owner devuelve una copia @blocking no
    virtual std::variant<Welcome, ErrorInfo> onHello(const ClientInfo& client, const Hello& hello) = 0;

    /// Respuesta al latido de un cliente, con la revisión actual y DeviceBlock::blockIndex del último bloque. Que se
    /// llame demuestra que main está vivo. @thread main @owner devuelve una copia @blocking no
    virtual Pong makePong(std::uint64_t seq) = 0;

    /// Estado completo actual (al conectar, con `state.get` o tras desbordar la cola de un cliente).
    /// @thread main @owner devuelve una copia @blocking no
    virtual StateFull makeStateFull() = 0;

    /// Ejecuta un comando: valida, aplica, publica deltas con ProtocolServer::broadcast() y responde con `reply`,
    /// dentro de la llamada o más tarde (p. ej. plugin.load al terminar de instanciar).
    /// @thread main @owner `reply` pasa al handler @blocking puede (p. ej. session.load lee disco)
    virtual void onCommand(const ClientInfo& client, const CommandEnvelope& command, ReplyFn reply) = 0;

    /// WS-195 (f): avisos que un cliente recién conectado debe recibir tras su `state.full`, sólo él: los de la ÚLTIMA
    /// carga de sesión (la de arranque con `--session` se carga antes de que haya clientes). Cada conexión los recibe
    /// una vez; los clientes ya conectados los recibieron en su momento. Por defecto ninguno. @thread main @owner
    /// devuelve una copia
    /// @blocking no
    virtual std::vector<Notice> noticesForNewClient(const ClientInfo& client)
    {
        (void)client;
        return {};
    }

    /// Cliente desconectado; saidBye = false es una caída (ADR-0003 §b: relanzar la UI de escritorio).
    /// @thread main @owner sin transferencia @blocking no
    virtual void onDisconnected(const ClientInfo& client, bool saidBye) = 0;
};

/// WS-112: cola de órdenes red -> main (diagnóstico). @thread main @owner valor @blocking no
struct CommandQueueStats
{
    std::size_t pending = 0;          ///< órdenes recibidas aún sin despachar
    std::size_t peakPending = 0;      ///< máximo de `pending` desde el arranque
    std::uint64_t dispatched = 0;     ///< órdenes despachadas a main desde el arranque
    std::uint64_t rejectedClient = 0; ///< rechazadas con `engine.busy` por el tope de su cliente (`commandQueueFull` y,
                                      ///< WS-179 c, `panicQueueFull`)
    std::uint64_t rejectedEngine = 0; ///< rechazadas con `engine.busy` por el tope global
    std::int64_t maxWaitMs = 0;       ///< mayor espera de una orden en la cola desde el arranque
    std::uint64_t busyPongs = 0;      ///< `pong` contestados desde el hilo de red con main ocupado
    std::size_t limitPerClient = kMaxPendingCommandsPerClient;
    std::size_t limit = kMaxPendingCommands;
};

/// Resultado de ProtocolServer::start(). @thread main @owner valor @blocking no
struct ServerStartResult
{
    bool ok = false;
    std::uint16_t port = 0;     ///< puerto WebSocket real dentro de [firstPort, lastPort]
    std::uint16_t httpPort = 0; ///< igual a port si HTTP comparte puerto; si no, port + kHttpPortFallbackOffset
    std::string error;
    /// WS-334 (fase 4): `args` (JSON de un objeto) con los que el cliente compone `error` en su idioma
    /// (`engine.notice.network.lanFailed[.<forma>]`); vacío = sin forma. Sólo lo rellena `setAllowLan`.
    std::string errorArgs;
};

/// Servidor WebSocket + HTTP (/api/health, /api/state y estáticos del remoto). Biblioteca: ixwebsocket v12.1.0 con
/// USE_TLS=OFF y USE_ZLIB=OFF, que compila sin avisos en MSVC (SPIKE-ipc); sus cabeceras sólo en el .cpp de la capa de
/// red (incluyen winsock2.h, que debe ir antes que windows.h). Atiende él mismo hello/bye, token, `Origin`, latido
/// (`ping` se contesta en pump(), en main), `meters.subscribe`, `meters.unsubscribe` y `state.get`; el resto de
/// comandos va al CommandHandler.
/// @thread main salvo lo indicado (E/S en su hilo Network) @owner composition root del motor @blocking ver métodos
class ProtocolServer
{
public:
    virtual ~ProtocolServer() = default;

    /// Abre el primer puerto libre del rango y arranca el hilo Network. Se llama antes de abrir el dispositivo de
    /// audio, para que la UI conecte enseguida y vea `engine.audio.state = "starting"` (SPIKE-ipc, recomendación 4).
    /// @thread main @owner no toma la propiedad de `handler` (debe vivir hasta stop()) @blocking sí (bind)
    virtual ServerStartResult start(const ServerConfig& config, CommandHandler& handler) = 0;

    /// Cierra conexiones y une el hilo Network. @thread main @owner sin transferencia @blocking sí (join)
    virtual void stop() = 0;

    /// Despacha al handler lo recibido desde la última llamada y contesta los `ping` con CommandHandler::makePong().
    /// @thread main @owner sin transferencia @blocking no
    virtual void pump() = 0;

    /// Encola un delta para todos los clientes. Si la cola de uno se llena, se descartan sus deltas y se le envía
    /// `state.full`. @thread main @owner sin transferencia @blocking no
    virtual void broadcast(const Delta& delta) = 0;

    /// Encola medidores para los clientes suscritos. @thread main @owner sin transferencia @blocking no
    virtual void sendMeters(const MetersFrame& frame) = 0;

    /// WS-211: ¿hay algún cliente listo y suscrito al medidor de etapa (`channelIn`; WS-215: `chainOut` ya no cuenta)?
    /// El motor enciende con esto la medición bajo demanda del grafo y la apaga cuando devuelve false. @thread main
    /// @owner valor @blocking no
    virtual bool stageMetersRequested() const
    {
        return false;
    }

    /// Encola un aviso para todos los clientes. @thread main @owner sin transferencia @blocking no
    virtual void sendNotice(const Notice& notice) = 0;

    /// Clientes conectados. @thread main @owner devuelve una copia @blocking no
    virtual std::vector<ClientInfo> clients() const = 0;

    // --- WS-037 ---
    /// Cambia la escucha entre 127.0.0.1 (`false`) y 0.0.0.0 (`true`) conservando el puerto. ixwebsocket no permite
    /// reatar un servidor en marcha, así que se cierra y se vuelve a abrir: TODOS los clientes se cortan (la UI local
    /// reconecta sola) y reciben su cierre normal en pump(). Antes se esperan hasta 500 ms a que las colas de salida
    /// se vacíen, para que el `result` de `network.set` llegue. Si el puerto no se puede reatar se restaura la escucha
    /// anterior y devuelve ok = false. @thread main @owner sin transferencia @blocking sí (sockets)
    virtual ServerStartResult setAllowLan(bool allow) = 0;

    /// ¿Escucha en la LAN (0.0.0.0)? @thread main @owner valor @blocking no
    virtual bool allowLan() const = 0;
    // --- fin WS-037 ---

    // --- WS-112 ---
    /// Estado de la cola de órdenes red -> main (topes kMaxPendingCommandsPerClient y kMaxPendingCommands).
    /// @thread main @owner devuelve una copia @blocking no
    virtual CommandQueueStats commandQueueStats() const
    {
        return {};
    }

    /// main entra (`true`) o sale (`false`) de una operación larga declarada, como instanciar un plugin en frío.
    /// Mientras dure, y como mucho kMainBusyPongMaxMs desde que empezó, el hilo de red contesta él mismo los `ping` de
    /// los clientes listos con `busy: true` y la revisión y `audioBlocks` del momento del aviso, para que el latido (≈
    /// 1 s en el remoto web) no dé el motor por colgado. Sin anidamiento: cada `true` reinicia el tope.
    /// @thread main @owner sin transferencia @blocking no
    virtual void setMainBusy(bool busy)
    {
        (void)busy;
    }
    // --- fin WS-112 ---
};

/// Crea el servidor (WS-017). @thread main @owner el llamante recibe la propiedad @blocking no
std::unique_ptr<ProtocolServer> createProtocolServer();

/// Contenido de `engine.json` en la carpeta de datos del usuario, legible sólo por él (ADR-0003 §c.1).
/// @thread any @owner valor @blocking no
struct EngineDiscoveryInfo
{
    std::int64_t pid = 0;
    std::uint16_t port = kDefaultPort; ///< WebSocket
    std::uint16_t httpPort = kDefaultPort;
    std::string token;
    ProtocolVersion protocolVersion = kProtocolVersion;
    std::string instanceId;
    /// WS-198: rol del motor que lo escribió: "engine" (de la aplicación) o "headless" (independiente). Ausente en
    /// motores anteriores a WS-198, que las interfaces tratan como independientes.
    std::optional<std::string> role;
};

/// Nombre de la variable que sustituye a la carpeta de datos. El alias antiguo `WORKSTAGE_DATA_DIR` se acepta (manda
/// la nueva si están las dos). WS-230 (b). @thread any @owner valor @blocking no
inline constexpr const char* kDataDirEnvVar = "BACKLINEDSP_DATA_DIR";

/// Carpeta de datos por defecto del sistema y la que usaba Workstage (de donde migra WS-230 b). Ninguna se crea.
/// @thread any @owner valor @blocking no
struct DataDirectories
{
    std::filesystem::path
        current; ///< %LOCALAPPDATA%\BacklineDSP, ~/Library/Application Support/BacklineDSP, $XDG_DATA_HOME/BacklineDSP
    std::filesystem::path legacy; ///< la misma ruta con `Workstage`
};
DataDirectories defaultDataDirectories();

/// Carpeta de datos del usuario: BACKLINEDSP_DATA_DIR si está definida; si no, `defaultDataDirectories().current`.
/// Es la ÚNICA función que la decide (WS-017, WS-230 b); no migra nada: ver DataMigration.h.
/// @thread any @owner devuelve una copia @blocking no
std::filesystem::path userDataDirectory();

/// Escribe `engine.json` con permisos sólo del usuario. @thread main @owner sin transferencia @blocking sí (disco)
bool writeDiscoveryFile(const EngineDiscoveryInfo& info);

/// Lee `engine.json`; nullopt si no existe o es ilegible. @thread main @owner devuelve una copia @blocking sí (disco)
std::optional<EngineDiscoveryInfo> readDiscoveryFile();

/// Bloqueo exclusivo del SO sobre `engine.lock`: un solo motor por usuario; el SO lo libera si el proceso muere.
/// @thread main @owner el proceso motor, hasta su salida @blocking no
class EngineInstanceLock
{
public:
    virtual ~EngineInstanceLock() = default;

    /// Ruta del archivo de lock. @thread any @owner referencia prestada, misma vida que el lock @blocking no
    virtual const std::filesystem::path& file() const noexcept = 0;
};

/// Intenta tomar el lock; nullptr si otro proceso lo tiene. Implementa WS-017.
/// @thread main @owner el llamante recibe la propiedad (soltarlo libera el lock) @blocking no
std::unique_ptr<EngineInstanceLock> tryAcquireEngineLock();

/// ¿Hay un motor vivo con el bloqueo de ESE `engine.lock`? Falso si el archivo no existe (no lo crea). Lo usa la
/// migración de datos para detectar un motor de Workstage en marcha. @thread main @owner valor @blocking no
bool isEngineLockHeldAt(const std::filesystem::path& lockFile);

/// ¿Hay un motor vivo que tiene el lock? Lo usa la UI antes de conectar (ADR-0003 §c.2).
/// @thread main @owner valor @blocking no
bool isEngineLockHeld();
} // namespace backlinedsp
