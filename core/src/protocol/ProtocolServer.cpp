// Servidor WebSocket + HTTP del protocolo (WS-017, ADR-0003) sobre ixwebsocket v12.1.0.
//
// Hilos: la E/S de red corre en los hilos de ixwebsocket (uno por conexión); cada cliente tiene además un hilo
// escritor que vacía su cola de salida acotada, para que un cliente lento no bloquee a main. Todo lo que toca el modelo
// (hello, ping, comandos, deltas) se encola desde red y se despacha en main con pump().

// ixwebsocket incluye winsock2.h, que debe ir antes que windows.h.
#include <ixwebsocket/IXHttpServer.h>
#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>
#include <ixwebsocket/IXWebSocketServer.h>

#include "protocol/ProtocolServerImpl.h"

#include "backlinedsp/protocol/Codec.h"
#include "protocol/ClientOutbox.h"
#include "protocol/EngineTexts.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <thread>

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace backlinedsp
{
namespace
{
using json = nlohmann::json;
using namespace std::chrono_literals;

std::int64_t nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

#if !defined(_WIN32)
/// WS-240 (POSIX): ¿hay alguien aceptando conexiones en host:port? Connect no bloqueante con plazo corto; en loopback
/// un puerto sin oyente se rechaza al instante (ECONNREFUSED). Ante la duda (plazo vencido, error raro), ocupado.
bool acceptsConnections(const sockaddr_in& address)
{
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return true;
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    bool listening = true;
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0)
        listening = true; // conectado sin esperar: hay oyente
    else if (errno == ECONNREFUSED)
        listening = false;
    else if (errno == EINPROGRESS)
    {
        pollfd waiter{fd, POLLOUT, 0};
        if (::poll(&waiter, 1, 250) == 1)
        {
            int error = 0;
            socklen_t length = sizeof(error);
            if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) == 0 && error == ECONNREFUSED)
                listening = false;
        }
    }
    ::close(fd);
    return listening;
}

/// WS-240 (POSIX): bind de prueba, con o sin SO_REUSEADDR. Devuelve 0 si se pudo enlazar o el errno del fallo.
int tryBind(const sockaddr_in& address, bool reuseAddress)
{
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return 0; // sin socket no se puede sondear: decide el bind de ixwebsocket, como antes
    if (reuseAddress)
    {
        const int reuse = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    }
    const int result = ::bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0 ? 0 : errno;
    ::close(fd);
    return result;
}
#endif

/// ¿Está ocupado host:port? En Windows ixwebsocket abre el socket con SO_REUSEADDR, que permite a un segundo proceso
/// enlazar el mismo puerto: sin esta sonda, el reintento del rango (9470-9479) no vería el puerto ocupado y dos
/// servidores compartirían puerto. Se prueba un bind exclusivo (SO_EXCLUSIVEADDRUSE) antes del bind de ixwebsocket.
/// Un connect de sondeo sería más simple, pero en Windows un puerto cerrado en localhost tarda ~2 s en rechazar.
///
/// WS-240 (POSIX): un bind sin SO_REUSEADDR también falla con el puerto en TIME_WAIT (la conexión de un proceso que
/// acaba de cerrar), que no está ocupado: ixwebsocket enlaza con SO_REUSEADDR y lo abriría. Pero SO_REUSEADDR solo no
/// basta como sonda: en macOS/BSD deja enlazar 127.0.0.1:N aunque otro proceso escuche en 0.0.0.0:N (el motor con la
/// red local activada) y los dos servidores compartirían puerto. Por eso, en orden: bind sin SO_REUSEADDR (libre si
/// va); otro error que no sea EADDRINUSE → ocupado; bind con SO_REUSEADDR que falla → ocupado (alguien escucha en esa
/// misma dirección); si va, el puerto está ocupado sólo si alguien acepta conexiones en él (connect de sondeo).
bool isPortInUse(const std::string& host, int port)
{
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<unsigned short>(port));
    if (inet_pton(AF_INET, host.c_str(), &address.sin_addr) != 1)
        return false;
#if defined(_WIN32)
    const auto fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd == INVALID_SOCKET)
        return false;
    const BOOL exclusive = TRUE;
    ::setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
    const bool busy = ::bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0;
    ::closesocket(fd);
#else
    const int plain = tryBind(address, false);
    if (plain == 0)
        return false;
    if (plain != EADDRINUSE)
        return true;
    if (tryBind(address, true) != 0)
        return true;
    const bool busy = acceptsConnections(address);
#endif
    return busy;
}

// --- WS-037: estáticos del remoto web ---
/// Decodifica %XX; ok = false si la secuencia está truncada o no es hexadecimal.
std::string percentDecode(std::string_view text, bool& ok)
{
    const auto hex = [](char c) -> int
    {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        return -1;
    };
    ok = true;
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] != '%')
        {
            out += text[i];
            continue;
        }
        if (i + 2 >= text.size())
        {
            ok = false;
            return {};
        }
        const int high = hex(text[i + 1]);
        const int low = hex(text[i + 2]);
        if (high < 0 || low < 0)
        {
            ok = false;
            return {};
        }
        out += static_cast<char>(high * 16 + low);
        i += 2;
    }
    return out;
}

const char* mimeFor(const std::filesystem::path& file)
{
    auto ext = file.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == ".html" || ext == ".htm")
        return "text/html; charset=utf-8";
    if (ext == ".js" || ext == ".mjs")
        return "text/javascript; charset=utf-8";
    if (ext == ".css")
        return "text/css; charset=utf-8";
    if (ext == ".json" || ext == ".map")
        return "application/json; charset=utf-8";
    if (ext == ".webmanifest")
        return "application/manifest+json; charset=utf-8";
    if (ext == ".svg")
        return "image/svg+xml";
    if (ext == ".png")
        return "image/png";
    if (ext == ".jpg" || ext == ".jpeg")
        return "image/jpeg";
    if (ext == ".ico")
        return "image/x-icon";
    if (ext == ".woff2")
        return "font/woff2";
    if (ext == ".txt")
        return "text/plain; charset=utf-8";
    return "application/octet-stream";
}

constexpr std::uintmax_t kMaxStaticFileBytes = 8u * 1024u * 1024u;
// --- fin WS-037 ---

std::string errorText(ErrorCode code, std::string message)
{
    return serialize(ServerMessage{ErrorMessage{ErrorInfo{code, std::move(message), {}}}});
}

/// `id` del sobre de un mensaje que no pasó el parseo, para contestar con un `result` de error en vez de un `error`.
std::optional<std::uint64_t> extractRequestId(std::string_view text)
{
    const auto root = json::parse(text, nullptr, false);
    if (root.is_object() && root.contains("id") && root.at("id").is_number_unsigned())
        if (const auto id = root.at("id").get<std::uint64_t>(); id > 0)
            return id;
    return std::nullopt;
}
} // namespace

struct ProtocolServerImpl::State
{
    enum class Phase : int
    {
        AwaitingHello,
        HelloPending,
        Rejected
    };

    struct Conn
    {
        Conn(std::uint32_t id, std::size_t capacity) : clientId(id), outbox(capacity)
        {
        }

        const std::uint32_t clientId;
        std::string address;
        std::weak_ptr<ix::WebSocket> ws;
        ClientOutbox outbox;
        std::thread writer;
        std::atomic<bool> writerDone{false};
        std::atomic<bool> closePosted{false}; // WS-037: el evento Close ya se encoló (real o sintético)

        // Hilo de red.
        std::atomic<Phase> phase{Phase::AwaitingHello};
        std::atomic<bool> pinged{false};
        std::atomic<std::int64_t> lastPingMs{0};
        ClientInfo info;
        Hello hello;
        std::atomic<std::size_t> pendingCommands{0}; // WS-112: órdenes en cola (red suma, main resta al despachar)
        std::atomic<bool> netReady{false};           // WS-112: copia de `ready` legible desde red
        std::atomic<std::size_t> pendingPanic{0};    // WS-179 (c): `panic.set` en cola (red suma, main resta)
        std::atomic<std::uint64_t> textsRead{0};     // WS-179 (c) ronda 3: mensajes leídos por red (diagnóstico)

        // Sólo main.
        bool ready = false;
        bool saidBye = false;
        bool meters = false;
        std::vector<MeterPoint> meterPoints;
    };
    using ConnPtr = std::shared_ptr<Conn>;

    struct InEvent
    {
        enum class Kind
        {
            Hello,
            Ping,
            Bye,
            Command,
            Close
        };
        Kind kind = Kind::Close;
        ConnPtr conn;
        std::uint64_t seq = 0;
        CommandEnvelope command;
        std::int64_t queuedAtMs = 0; // WS-112: órdenes: cuándo entró en la cola
        bool priority = false;       // WS-179 (c): `panic.set`: sin hueco en la cola, despachada antes que nada
        bool urgent = false;         // WS-179 (c): pidió ServerConfig::urgentPanic(); main confirma al despacharla
    };

    struct HttpJob
    {
        std::promise<std::string> body;
    };

    // --- configuración y recursos ---
    ServerConfig config;
    CommandHandler* handler = nullptr;
    std::unique_ptr<ix::HttpServer> server;
    std::uint16_t port = 0;                    // WS-037: puerto real, para reatar al cambiar la escucha
    std::filesystem::path staticRootCanonical; // WS-037: vacío = no sirve estáticos
    bool netInitialised = false;
    std::atomic<std::size_t> outboxCapacity{kClientOutboxCapacity};
    std::atomic<std::uint32_t> nextClientId{1};
    std::uint64_t lastRevision = 0; // sólo main

    // --- compartido red <-> main ---
    std::mutex mutex;
    std::vector<InEvent> inbox;
    std::vector<std::shared_ptr<HttpJob>> httpJobs;
    std::map<std::uint32_t, ConnPtr> conns;
    std::vector<ConnPtr> retired;
    std::atomic<bool> stopping{false};

    // --- WS-112: tope de la cola de órdenes y latido con main ocupado ---
    std::atomic<std::size_t> limitPerClient{kMaxPendingCommandsPerClient};
    std::atomic<std::size_t> limitTotal{kMaxPendingCommands};
    std::atomic<std::size_t> pendingTotal{0};
    std::atomic<std::size_t> peakPending{0};
    std::atomic<std::uint64_t> rejectedClient{0};
    std::atomic<std::uint64_t> rejectedEngine{0};
    std::atomic<std::uint64_t> busyPongs{0};
    std::atomic<std::uint64_t> sharedRevision{0}; // copia de lastRevision para los `result` que contesta red
    std::atomic<bool> mainBusy{false};
    std::atomic<std::int64_t> busySinceMs{0};
    std::atomic<std::uint64_t> busyRevision{0};
    std::atomic<std::uint64_t> busyAudioBlocks{0};
    std::atomic<std::uint64_t> busyClockMs{0};
    std::atomic<std::int64_t> busyPongMaxMs{kMainBusyPongMaxMs};
    // Sólo main.
    std::deque<InEvent> backlog; // lo recibido que pump() aún no despachó (presupuesto agotado)
    std::atomic<std::int64_t> pumpBudgetMs{kPumpCommandBudgetMs}; // atómico: los tests lo cambian con main en marcha
    std::atomic<std::uint64_t> dispatched{0}; // los escribe main; atómicos para leerlos desde cualquier hilo
    std::atomic<std::int64_t> maxWaitMs{0};
    std::atomic<bool> failListenForTests{false}; // WS-179 (c)

    void setLastRevision(std::uint64_t revision)
    {
        lastRevision = revision;
        sharedRevision.store(revision, std::memory_order_relaxed);
    }
    // --- fin WS-112 ---

    void wakeMain()
    {
        if (config.wakeMain)
            config.wakeMain();
    }

    void post(InEvent event)
    {
        {
            std::lock_guard lock(mutex);
            inbox.push_back(std::move(event));
        }
        wakeMain();
    }

    std::vector<ConnPtr> snapshotConns()
    {
        std::lock_guard lock(mutex);
        std::vector<ConnPtr> result;
        result.reserve(conns.size());
        for (auto& [id, conn] : conns)
            result.push_back(conn);
        return result;
    }

    // ----------------------------------------------------------------------------------------------------------
    // Hilo de red: WebSocket

    static void writerLoop(const ConnPtr& conn)
    {
        ClientOutbox::Item item;
        while (true)
        {
            if (!conn->outbox.pop(item, 100ms))
            {
                if (conn->outbox.isClosed() && conn->outbox.size() == 0)
                    break;
                continue;
            }
            const auto ws = conn->ws.lock();
            if (!ws)
                break;
            if (!item.text.empty())
                ws->sendText(item.text);
            conn->outbox.markSent();
            if (item.closeAfter)
            {
                ws->close(1008, "closed by engine");
                break;
            }
        }
        conn->writerDone = true;
    }

    void onConnection(std::weak_ptr<ix::WebSocket> weakWs, const std::shared_ptr<ix::ConnectionState>& state)
    {
        auto conn = std::make_shared<Conn>(nextClientId.fetch_add(1), outboxCapacity.load());
        conn->ws = weakWs;
        conn->address = state->getRemoteIp() + ":" + std::to_string(state->getRemotePort());
        conn->info.clientId = conn->clientId;
        conn->info.address = conn->address;
        {
            std::lock_guard lock(mutex);
            conns[conn->clientId] = conn;
        }
        conn->writer = std::thread([conn] { writerLoop(conn); });

        if (const auto ws = weakWs.lock())
            ws->setOnMessageCallback([this, conn](const ix::WebSocketMessagePtr& msg) { onSocketEvent(conn, *msg); });
    }

    /// Un `Origin` pasa si el motor lo permite expresamente (remoto web, WS-037) o si es de loopback: ixwebsocket y la
    /// UI local lo envian con su propio host. Una pagina web ajena (evil.example) queda fuera, y ademas necesita token.
    /// WS-037: también pasa el origen "mismo sitio": el `Host` de la petición coincide con la autoridad del `Origin`,
    /// que es lo que envía el navegador de la tablet que cargó la app desde este mismo motor
    /// (http://192.168.1.20:9470). Una página ajena (evil.example) no puede falsear ese par; un rebinding de DNS sí lo
    /// cumpliría, pero sigue sin token.
    bool originAllowed(const std::string& origin, const std::string& requestHost = {}) const
    {
        if (std::find(config.allowedOrigins.begin(), config.allowedOrigins.end(), origin) !=
            config.allowedOrigins.end())
            return true;
        const auto schemeEnd = origin.find("://");
        if (schemeEnd == std::string::npos)
            return false;
        const auto host = origin.substr(schemeEnd + 3);
        const auto scheme = origin.substr(0, schemeEnd);
        if (!requestHost.empty() && host == requestHost && (scheme == "http" || scheme == "https"))
            return true;
        for (const char* loopback : {"127.0.0.1", "localhost", "[::1]"})
        {
            const std::string name = loopback;
            if (host.rfind(name, 0) == 0 && (host.size() == name.size() || host[name.size()] == ':'))
                return true;
        }
        return false;
    }

    static void rejectAndClose(const ConnPtr& conn, ErrorCode code, std::string message)
    {
        conn->phase = Phase::Rejected;
        conn->outbox.pushReliable(errorText(code, std::move(message)), true);
    }

    void onSocketEvent(const ConnPtr& conn, const ix::WebSocketMessage& msg)
    {
        switch (msg.type)
        {
        case ix::WebSocketMessageType::Open:
        {
            // Un navegador siempre envía Origin: sin esta comprobación cualquier página web podría abrir ws://127.0.0.1
            // (aun así necesitaría el token).
            const auto origin = msg.openInfo.headers.find("Origin");
            const auto requestHost = msg.openInfo.headers.find("Host");
            if (origin != msg.openInfo.headers.end() &&
                !originAllowed(origin->second, requestHost != msg.openInfo.headers.end() ? requestHost->second : ""))
                rejectAndClose(conn, ErrorCode::AuthOriginRejected, "Origen no permitido: " + origin->second);
            break;
        }
        case ix::WebSocketMessageType::Message:
            if (msg.binary)
                conn->outbox.pushReliable(
                    errorText(ErrorCode::ProtocolBadMessage, "Solo se admiten mensajes de texto"));
            else
            {
                conn->textsRead.fetch_add(1, std::memory_order_relaxed);
                onText(conn, msg.str);
            }
            break;
        case ix::WebSocketMessageType::Close:
        {
            if (conn->closePosted.exchange(true))
                break;
            InEvent event;
            event.kind = InEvent::Kind::Close;
            event.conn = conn;
            post(std::move(event));
            break;
        }
        default:
            break;
        }
    }

    /// WS-260 (e1): ¿empieza `name` por el prefijo "<id>." de algún módulo activo? @thread network
    bool hasExtensionPrefix(const std::string& name) const
    {
        for (const auto& prefix : config.extensionPrefixes)
            if (name.size() > prefix.size() && name.compare(0, prefix.size(), prefix) == 0)
                return true;
        return false;
    }

    void onText(const ConnPtr& conn, const std::string& text)
    {
        if (conn->phase == Phase::Rejected)
            return;

        ErrorInfo error;
        auto parsed = parseClientMessage(text, error);
        // WS-260 (e1): una orden de módulo sin módulo activo con su prefijo es un tipo desconocido, por el mismo camino
        // (sin cola ni main); el texto es el del códec (Codec.cpp, parseClientMessage).
        if (parsed)
            if (const auto* envelope = std::get_if<CommandEnvelope>(&*parsed))
                if (const auto* extension = std::get_if<ExtensionCommand>(&envelope->command);
                    extension && !hasExtensionPrefix(extension->name))
                {
                    error = ErrorInfo{
                        ErrorCode::ProtocolUnknownType, "tipo de mensaje desconocido: " + extension->name, {}};
                    parsed.reset();
                }
        const bool awaiting = conn->phase == Phase::AwaitingHello;

        if (!parsed)
        {
            if (awaiting)
                return rejectAndClose(conn, ErrorCode::ProtocolHandshakeRequired,
                                      "El primer mensaje debe ser hello (" + error.message + ")");
            if (const auto id = extractRequestId(text))
            {
                Result result;
                result.requestId = *id;
                result.error = error;
                conn->outbox.pushReliable(serialize(ServerMessage{result}));
            }
            else
                conn->outbox.pushReliable(serialize(ServerMessage{ErrorMessage{error}}));
            return;
        }

        if (awaiting)
        {
            const auto* hello = std::get_if<Hello>(&*parsed);
            if (!hello)
                return rejectAndClose(conn, ErrorCode::ProtocolHandshakeRequired,
                                      "Falta el handshake: envía hello primero");
            return onHello(conn, *hello);
        }

        InEvent event;
        event.conn = conn;
        if (std::holds_alternative<Hello>(*parsed))
        {
            conn->outbox.pushReliable(errorText(ErrorCode::ProtocolBadMessage, "hello duplicado"));
            return;
        }
        if (const auto* ping = std::get_if<Ping>(&*parsed))
        {
            conn->lastPingMs = nowMs();
            conn->pinged = true;
            if (answerPingWhileMainBusy(*conn, ping->seq)) // WS-112
                return;
            event.kind = InEvent::Kind::Ping;
            event.seq = ping->seq;
        }
        else if (std::holds_alternative<Bye>(*parsed))
            event.kind = InEvent::Kind::Bye;
        else
        {
            event.kind = InEvent::Kind::Command;
            event.command = std::get<CommandEnvelope>(*parsed);
            if (const auto* panic = std::get_if<PanicSet>(&event.command.command)) // WS-179 (c)
            {
                if (!admitPanic(*conn, *panic, event))
                    return;
            }
            else if (!admitCommand(*conn, event.command.requestId)) // WS-112: cola llena -> engine.busy, sin main
                return;
            event.queuedAtMs = nowMs();
        }
        post(std::move(event));
    }

    // --- WS-112 -----------------------------------------------------------------------------------------------------

    /// Reserva un hueco para una orden en la cola de main (por cliente y global). Sin hueco, contesta aquí mismo un
    /// `result` con `engine.busy`: el rechazo no espera a main, que es justo quien va retrasado. @thread red
    bool admitCommand(Conn& conn, std::uint64_t requestId)
    {
        const auto perClient = limitPerClient.load(std::memory_order_relaxed);
        const auto total = limitTotal.load(std::memory_order_relaxed);
        const char* scope = nullptr;
        std::size_t limit = 0;
        if (conn.pendingCommands.fetch_add(1, std::memory_order_acq_rel) >= perClient)
        {
            scope = "client";
            limit = perClient;
            rejectedClient.fetch_add(1, std::memory_order_relaxed);
        }
        else if (const auto before = pendingTotal.fetch_add(1, std::memory_order_acq_rel); before >= total)
        {
            pendingTotal.fetch_sub(1, std::memory_order_acq_rel);
            scope = "engine";
            limit = total;
            rejectedEngine.fetch_add(1, std::memory_order_relaxed);
        }
        else
        {
            auto peak = peakPending.load(std::memory_order_relaxed);
            while (before + 1 > peak && !peakPending.compare_exchange_weak(peak, before + 1, std::memory_order_relaxed))
            {
            }
            return true;
        }
        conn.pendingCommands.fetch_sub(1, std::memory_order_acq_rel);
        Result result;
        result.requestId = requestId;
        result.ok = false;
        result.revision = sharedRevision.load(std::memory_order_relaxed);
        result.error = ErrorInfo{ErrorCode::EngineBusy,
                                 std::string("El motor tiene demasiadas órdenes pendientes ") +
                                     (std::string_view(scope) == "client" ? "de este cliente" : "en total") + " (" +
                                     std::to_string(limit) + "): espera a sus respuestas antes de enviar más",
                                 json{{"reason", "commandQueueFull"}, {"scope", scope}, {"limit", limit}}.dump()};
        conn.outbox.pushReliable(serialize(ServerMessage{result}));
        return false;
    }

    /// Con main en una operación larga declarada (setMainBusy), contesta el `ping` desde aquí con `busy: true`, durante
    /// como mucho busyPongMaxMs desde que empezó. false = lo contestará main en pump(). @thread red
    bool answerPingWhileMainBusy(Conn& conn, std::uint64_t seq)
    {
        if (!mainBusy.load(std::memory_order_acquire) || !conn.netReady.load(std::memory_order_acquire))
            return false;
        const auto elapsed = nowMs() - busySinceMs.load(std::memory_order_relaxed);
        if (elapsed > busyPongMaxMs.load(std::memory_order_relaxed))
            return false; // el tope: un main colgado de verdad se tiene que notar
        Pong pong;
        pong.seq = seq;
        pong.revision = busyRevision.load(std::memory_order_relaxed);
        pong.audioBlocks = busyAudioBlocks.load(std::memory_order_relaxed);
        pong.clockMs = busyClockMs.load(std::memory_order_relaxed) +
                       static_cast<std::uint64_t>(std::max<std::int64_t>(0, elapsed));
        pong.busy = true;
        conn.outbox.pushReliable(serialize(ServerMessage{pong}));
        busyPongs.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    // --- fin WS-112 ---

    // --- WS-179 (c): el pánico siempre entra y va el primero ---------------------------------------------------------

    /// `panic.set` no ocupa hueco en la cola de órdenes ni recibe `engine.busy` por ella. Su única cola es la suya, con
    /// tope kMaxPendingPanicPerClient por cliente: por encima (sólo un cliente que inunda; las 16 encoladas se aplican
    /// en orden y la rechazada se puede reintentar) responde aquí `engine.busy` con `reason: "panicQueueFull"`, sin
    /// atajo, y cuenta en `rejectedClient` (junto con los `commandQueueFull`; ronda 3, R5). `on: true`
    /// de un cliente ya listo pide además el pánico urgente antes de encolarse: el audio lo aplica en el bloque
    /// siguiente aunque main esté ocupado. `off` nunca usa el atajo: apagar por error es peor que tardar. Un cliente
    /// sin `welcome` tampoco (su orden espera detrás de su `hello`). false = rechazada (ya contestada). @thread red
    bool admitPanic(Conn& conn, const PanicSet& panic, InEvent& event)
    {
        if (conn.pendingPanic.fetch_add(1, std::memory_order_acq_rel) >= kMaxPendingPanicPerClient)
        {
            conn.pendingPanic.fetch_sub(1, std::memory_order_acq_rel);
            rejectedClient.fetch_add(1, std::memory_order_relaxed);
            Result result;
            result.requestId = event.command.requestId;
            result.ok = false;
            result.revision = sharedRevision.load(std::memory_order_relaxed);
            result.error = ErrorInfo{
                ErrorCode::EngineBusy,
                "Este cliente tiene " + std::to_string(kMaxPendingPanicPerClient) +
                    " órdenes de pánico sin contestar: espera a sus respuestas",
                json{{"reason", "panicQueueFull"}, {"scope", "client"}, {"limit", kMaxPendingPanicPerClient}}.dump()};
            conn.outbox.pushReliable(serialize(ServerMessage{result}));
            return false;
        }
        event.priority = true;
        if (!panic.on || !conn.netReady.load(std::memory_order_acquire) || !config.urgentPanic)
            return true;
        config.urgentPanic();
        event.urgent = true;
        return true;
    }

    /// Main: confirma una sola vez la orden que pidió el pánico urgente, al salir del ámbito, también si `dispatch`
    /// lanza: si el handler ya aplicó el pánico (es lo que hace con PanicSet), confirmar es lo correcto; si lanzó
    /// antes, dejar el audio forzado para siempre con `engine.panic = false` sería peor. (H-c1 de la QA.)
    class UrgentGuard
    {
    public:
        UrgentGuard(State& state, InEvent& event) : state_(state), event_(event)
        {
        }
        ~UrgentGuard()
        {
            if (!event_.urgent)
                return;
            event_.urgent = false;
            if (state_.config.urgentPanicDone)
                state_.config.urgentPanicDone();
        }
        UrgentGuard(const UrgentGuard&) = delete;
        UrgentGuard& operator=(const UrgentGuard&) = delete;

    private:
        State& state_;
        InEvent& event_;
    };

    /// ¿Se despacha ya, antes que nada? `panic.set` de un cliente listo; y siempre el que pidió el pánico urgente,
    /// aunque su conexión ya no esté lista: llegó autenticada y lo contado se aplica (invariante «contado ⇒ aplicado»).
    static bool panicNow(const InEvent& event, bool urgentOnly)
    {
        return event.priority && (event.urgent || (!urgentOnly && event.conn->ready));
    }

    /// Despacha primero las órdenes `panic.set` (en su orden de llegada y sin presupuesto: como mucho
    /// kMaxPendingPanicPerClient por cliente). No esperan detrás de los `ping` ni de la cola. Una de un cliente aún sin
    /// `welcome` sigue en su sitio, detrás de su `hello`. Con `urgentOnly` (al parar) sólo las que pidieron el atajo.
    /// Se apartan antes de despachar (sin efectos dentro de un predicado) y, si el handler lanza, las que faltan
    /// vuelven al principio de la cola, en su orden. @thread main
    void dispatchPanicFirst(bool urgentOnly = false)
    {
        if (std::none_of(backlog.begin(), backlog.end(),
                         [urgentOnly](const InEvent& event) { return panicNow(event, urgentOnly); }))
            return; // lo normal: ninguna, sin asignar
        std::vector<InEvent> batch;
        std::deque<InEvent> rest;
        for (auto& event : backlog)
        {
            if (panicNow(event, urgentOnly))
                batch.push_back(std::move(event));
            else
                rest.push_back(std::move(event));
        }
        backlog.swap(rest);
        std::size_t next = 0;
        struct Requeue
        {
            std::deque<InEvent>& backlog;
            std::vector<InEvent>& batch;
            const std::size_t& next;
            ~Requeue()
            {
                for (auto i = batch.size(); i > next; --i)
                    backlog.push_front(std::move(batch[i - 1]));
            }
        } requeue{backlog, batch, next};
        while (next < batch.size())
        {
            InEvent& event = batch[next++];
            event.conn->pendingPanic.fetch_sub(1, std::memory_order_acq_rel);
            dispatched.fetch_add(1, std::memory_order_relaxed);
            const UrgentGuard guard(*this, event);
            dispatch(event);
        }
    }
    // --- fin WS-179 (c) ---

    void onHello(const ConnPtr& conn, const Hello& hello)
    {
        if (hello.protocolVersion.majorVersion != kProtocolVersion.majorVersion)
            return rejectAndClose(conn, ErrorCode::ProtocolVersionMismatch,
                                  "Versión de protocolo " + std::to_string(hello.protocolVersion.majorVersion) + "." +
                                      std::to_string(hello.protocolVersion.minorVersion) +
                                      " no admitida; el motor habla " + std::to_string(kProtocolVersion.majorVersion) +
                                      "." + std::to_string(kProtocolVersion.minorVersion));

        const bool isLocalToken = !config.localToken.empty() && hello.token == config.localToken;
        const bool isPairingToken =
            !isLocalToken && config.isPairingTokenValid && config.isPairingTokenValid(hello.token);
        if (!isLocalToken && !isPairingToken)
            return rejectAndClose(conn, ErrorCode::AuthInvalidToken, "Token no válido");

        conn->hello = hello;
        conn->info.kind = hello.clientKind;
        conn->info.name = hello.clientName;
        // Token de engine.json desde localhost: la UI local no cuenta en EditionLimits::remoteClients. WS-037: un
        // cliente que se declara `remote` (la app web) cuenta siempre, aunque abra el navegador en la misma máquina.
        conn->info.localUi =
            isLocalToken && conn->address.rfind("127.0.0.1", 0) == 0 && hello.clientKind != ClientKind::Remote;
        conn->phase = Phase::HelloPending;

        InEvent event;
        event.kind = InEvent::Kind::Hello;
        event.conn = conn;
        post(std::move(event));
    }

    // ----------------------------------------------------------------------------------------------------------
    // Hilo de red: HTTP

    static ix::HttpResponsePtr makeResponse(int status, const char* description, const json& body)
    {
        ix::WebSocketHttpHeaders headers;
        headers["Content-Type"] = "application/json; charset=utf-8";
        headers["Cache-Control"] = "no-store";
        headers["Connection"] = "close";
        return std::make_shared<ix::HttpResponse>(status, description, ix::HttpErrorCode::Ok, headers,
                                                  body.dump(-1, ' ', false, json::error_handler_t::replace));
    }

    ix::HttpResponsePtr onHttp(const ix::HttpRequestPtr& request)
    {
        auto path = request->uri;
        if (const auto query = path.find('?'); query != std::string::npos)
            path.resize(query);

        if (request->method != "GET")
            return makeResponse(405, "Method Not Allowed", {{"ok", false}, {"error", "method"}});

        if (path == "/api/health")
        {
            // Sin token: sólo identifica al motor (instanceId) para que la UI decida si se conecta (ADR-0003 §c.2).
            return makeResponse(200, "OK",
                                {{"ok", true},
                                 {"instanceId", config.instanceId},
                                 {"protocolVersion", std::to_string(kProtocolVersion.majorVersion) + "." +
                                                         std::to_string(kProtocolVersion.minorVersion)},
                                 {"engineVersion", config.engineVersion}});
        }

        if (path == "/api/state")
        {
            const auto origin = request->headers.find("Origin");
            const auto requestHost = request->headers.find("Host");
            if (origin != request->headers.end() &&
                !originAllowed(origin->second, requestHost != request->headers.end() ? requestHost->second : ""))
                return makeResponse(403, "Forbidden",
                                    {{"ok", false}, {"error", std::string(toString(ErrorCode::AuthOriginRejected))}});

            std::string token;
            if (const auto auth = request->headers.find("Authorization"); auth != request->headers.end())
                if (auth->second.rfind("Bearer ", 0) == 0)
                    token = auth->second.substr(7);
            const bool valid = !token.empty() && ((!config.localToken.empty() && token == config.localToken) ||
                                                  (config.isPairingTokenValid && config.isPairingTokenValid(token)));
            if (!valid)
                return makeResponse(401, "Unauthorized",
                                    {{"ok", false}, {"error", std::string(toString(ErrorCode::AuthInvalidToken))}});

            // El modelo sólo se toca en main: se encola la petición y se espera a pump().
            auto job = std::make_shared<HttpJob>();
            auto future = job->body.get_future();
            {
                std::lock_guard lock(mutex);
                httpJobs.push_back(job);
            }
            wakeMain();
            if (future.wait_for(2s) != std::future_status::ready)
                return makeResponse(503, "Service Unavailable",
                                    {{"ok", false}, {"error", std::string(toString(ErrorCode::EngineBusy))}});
            const auto body = future.get();
            if (body.empty())
                return makeResponse(503, "Service Unavailable",
                                    {{"ok", false}, {"error", std::string(toString(ErrorCode::EngineBusy))}});
            ix::WebSocketHttpHeaders headers;
            headers["Content-Type"] = "application/json; charset=utf-8";
            headers["Cache-Control"] = "no-store";
            headers["Connection"] = "close";
            return std::make_shared<ix::HttpResponse>(200, "OK", ix::HttpErrorCode::Ok, headers, body);
        }

        if (path.rfind("/api/", 0) == 0)
            return makeResponse(404, "Not Found", {{"ok", false}, {"error", "notFound"}});
        return serveStatic(path); // WS-037
    }

    // --- WS-037: estáticos del remoto web (build de remote-ui/) ---
    /// `GET /` y `/assets/*`. Rutas normalizadas: un segmento `..` o que empiece por `.`, una barra invertida, `:` o
    /// NUL se rechazan con 400, y el archivo resuelto (con enlaces simbólicos) debe seguir dentro de la carpeta. Nunca
    /// lista directorios. `index.html` se sirve tal cual: no lleva nada secreto (el token lo teclea o lo pasa la
    /// persona en la URL).
    ix::HttpResponsePtr serveStatic(const std::string& path) const
    {
        const auto notFound = [] { return makeResponse(404, "Not Found", {{"ok", false}, {"error", "notFound"}}); };
        const auto badPath = [] { return makeResponse(400, "Bad Request", {{"ok", false}, {"error", "badPath"}}); };
        if (staticRootCanonical.empty())
            return notFound();
        bool decodedOk = true;
        const auto decoded = percentDecode(path, decodedOk);
        if (!decodedOk || decoded.empty() || decoded[0] != '/' ||
            decoded.find_first_of(std::string("\\:\0", 3)) != std::string::npos)
            return badPath();

        std::filesystem::path relative;
        std::size_t pos = 1;
        while (pos <= decoded.size())
        {
            auto next = decoded.find('/', pos);
            if (next == std::string::npos)
                next = decoded.size();
            const auto segment = decoded.substr(pos, next - pos);
            pos = next + 1;
            if (segment.empty())
                continue;
            if (segment.front() == '.')
                return badPath();
            relative /= std::filesystem::path(std::u8string(segment.begin(), segment.end()));
        }
        if (relative.empty())
            relative = "index.html";

        std::error_code ec;
        const auto file = std::filesystem::canonical(staticRootCanonical / relative, ec);
        if (ec)
            return notFound();
        const auto inside = file.lexically_relative(staticRootCanonical);
        if (inside.empty() || *inside.begin() == "..")
            return badPath();
        if (!std::filesystem::is_regular_file(file, ec) || ec)
            return notFound(); // un directorio no se lista
        const auto size = std::filesystem::file_size(file, ec);
        if (ec || size > kMaxStaticFileBytes)
            return notFound();

        std::ifstream in(file, std::ios::binary);
        if (!in)
            return notFound();
        std::string body(static_cast<std::size_t>(size), '\0');
        in.read(body.data(), static_cast<std::streamsize>(size));
        body.resize(static_cast<std::size_t>(in.gcount()));

        const bool isHtml = file.extension() == ".html";
        ix::WebSocketHttpHeaders headers;
        headers["Content-Type"] = mimeFor(file);
        headers["Cache-Control"] = isHtml ? "no-cache" : "public, max-age=60";
        headers["X-Content-Type-Options"] = "nosniff";
        headers["Referrer-Policy"] = "no-referrer";
        if (isHtml)
            headers["Content-Security-Policy"] =
                "default-src 'self'; connect-src 'self' ws: wss:; img-src 'self' data:; style-src 'self' "
                "'unsafe-inline'; frame-ancestors 'none'";
        headers["Connection"] = "close";
        return std::make_shared<ix::HttpResponse>(200, "OK", ix::HttpErrorCode::Ok, headers, std::move(body));
    }

    /// Espera a que las colas de salida se vacíen (p. ej. el result de engine.shutdown o de network.set).
    void flushOutboxes(std::chrono::milliseconds limit)
    {
        const auto deadline = std::chrono::steady_clock::now() + limit;
        while (std::chrono::steady_clock::now() < deadline)
        {
            const auto all = snapshotConns();
            if (std::all_of(all.begin(), all.end(), [](const ConnPtr& conn) { return conn->outbox.isIdle(); }))
                break;
            std::this_thread::sleep_for(2ms);
        }
    }

    /// Abre un servidor ixwebsocket en host:port y lo deja en `server`.
    bool listenOn(const std::string& host, int listenPort, std::string& error)
    {
        if (failListenForTests.load(std::memory_order_relaxed)) // WS-179 (c): reatado fallido (H1)
        {
            error = "fallo de escucha forzado por el test";
            return false;
        }
        auto candidate = std::make_unique<ix::HttpServer>(listenPort, host, ix::SocketServer::kDefaultTcpBacklog,
                                                          ix::SocketServer::kDefaultMaxConnections,
                                                          ix::SocketServer::kDefaultAddressFamily);
        // HttpServer es un WebSocketServer: las peticiones con `Upgrade: websocket` van al callback de WebSocket y el
        // resto al de HTTP, en el mismo puerto (decisión de ADR-0003 §c.3, probada en WS-017).
        candidate->setOnConnectionCallback([this](ix::HttpRequestPtr request, std::shared_ptr<ix::ConnectionState>)
                                           { return onHttp(request); });
        static_cast<ix::WebSocketServer&>(*candidate)
            .setOnConnectionCallback(
                [this](std::weak_ptr<ix::WebSocket> ws, std::shared_ptr<ix::ConnectionState> connection)
                { onConnection(std::move(ws), connection); });
        const auto listening = candidate->listen();
        if (!listening.first)
        {
            error = listening.second;
            return false;
        }
        candidate->start();
        server = std::move(candidate);
        port = static_cast<std::uint16_t>(listenPort);
        return true;
    }

    /// Tras parar el servidor, encola el Close de los clientes cuyo cierre no llegó por su callback.
    void postMissingCloses()
    {
        for (const auto& conn : snapshotConns())
        {
            if (conn->closePosted.exchange(true))
                continue;
            InEvent event;
            event.kind = InEvent::Kind::Close;
            event.conn = conn;
            post(std::move(event));
        }
    }
    // --- fin WS-037 ---

    // ----------------------------------------------------------------------------------------------------------
    // Main

    void sendStateFull(Conn& conn)
    {
        const auto full = handler->makeStateFull();
        setLastRevision(full.revision);
        conn.outbox.pushReliable(serialize(ServerMessage{full}));
    }

    void reply(Conn& conn, std::uint64_t requestId, bool ok = true)
    {
        Result result;
        result.requestId = requestId;
        result.ok = ok;
        result.revision = lastRevision;
        conn.outbox.pushReliable(serialize(ServerMessage{result}));
    }

    void dispatchHello(const ConnPtr& conn)
    {
        auto answer = handler->onHello(conn->info, conn->hello);
        if (auto* error = std::get_if<ErrorInfo>(&answer))
        {
            conn->phase = Phase::Rejected;
            conn->outbox.pushReliable(serialize(ServerMessage{ErrorMessage{*error}}), true);
            return;
        }
        auto welcome = std::get<Welcome>(answer);
        welcome.clientId = conn->clientId;
        conn->outbox.pushReliable(serialize(ServerMessage{welcome}));
        sendStateFull(*conn);
        // WS-195 (f): los avisos de la última carga de sesión (p. ej. la de arranque) a esta conexión, tras su
        // `state.full`.
        for (const auto& notice : handler->noticesForNewClient(conn->info))
            conn->outbox.pushReliable(serialize(ServerMessage{notice}));
        conn->ready = true;
        conn->netReady.store(true, std::memory_order_release); // WS-112
    }

    /// `urgent` (WS-179 c): `panic.set` que pidió el atajo; se aplica aunque la conexión ya no esté lista.
    void dispatchCommand(const ConnPtr& conn, const CommandEnvelope& envelope, bool urgent = false)
    {
        if (!conn->ready && !urgent)
        {
            conn->outbox.pushReliable(errorText(ErrorCode::ProtocolHandshakeRequired, "Handshake sin completar"));
            return;
        }
        const auto id = envelope.requestId;
        if (const auto* subscribe = std::get_if<MetersSubscribe>(&envelope.command))
        {
            conn->meters = true;
            conn->meterPoints = subscribe->points;
            return reply(*conn, id);
        }
        if (std::holds_alternative<MetersUnsubscribe>(envelope.command))
        {
            conn->meters = false;
            return reply(*conn, id);
        }
        if (std::holds_alternative<StateGet>(envelope.command))
        {
            sendStateFull(*conn);
            return reply(*conn, id);
        }
        std::weak_ptr<Conn> weak = conn;
        handler->onCommand(conn->info, envelope,
                           [weak, id](Result result)
                           {
                               result.requestId = id;
                               if (const auto target = weak.lock())
                                   target->outbox.pushReliable(serialize(ServerMessage{result}));
                           });
    }

    void dispatch(InEvent& event)
    {
        const auto& conn = event.conn;
        switch (event.kind)
        {
        case InEvent::Kind::Hello:
            if (conn->phase == Phase::HelloPending)
                dispatchHello(conn);
            break;
        case InEvent::Kind::Ping:
            if (conn->ready)
            {
                const auto pong = handler->makePong(event.seq);
                setLastRevision(pong.revision);
                conn->outbox.pushReliable(serialize(ServerMessage{pong}));
            }
            break;
        case InEvent::Kind::Bye:
            conn->saidBye = true;
            break;
        case InEvent::Kind::Command:
            dispatchCommand(conn, event.command, event.urgent); // WS-179 (c)
            break;
        case InEvent::Kind::Close:
        {
            if (conn->ready)
                handler->onDisconnected(conn->info, conn->saidBye);
            conn->ready = false;
            conn->netReady.store(false, std::memory_order_release); // WS-112
            conn->outbox.close();
            std::lock_guard lock(mutex);
            conns.erase(conn->clientId);
            retired.push_back(conn);
            break;
        }
        }
    }

    // --- WS-112: despacho con prioridad del latido y presupuesto por pump() ---

    /// Pasa lo recibido a `backlog` (main), detrás de lo que quedó del pump() anterior.
    void takeInbox()
    {
        std::lock_guard lock(mutex);
        for (auto& event : inbox)
            backlog.push_back(std::move(event));
        inbox.clear(); // conserva la capacidad: sin asignaciones nuevas en cada pump()
    }

    /// Contesta primero los `ping` de clientes listos: no esperan detrás de una inundación de órdenes. Un `ping` de un
    /// cliente aún sin `welcome` sigue en su sitio (detrás de su `hello`).
    void answerPendingPings()
    {
        std::erase_if(backlog,
                      [this](InEvent& event)
                      {
                          if (event.kind != InEvent::Kind::Ping || !event.conn->ready)
                              return false;
                          dispatch(event);
                          return true;
                      });
    }

    /// Despacha en orden hasta vaciar `backlog` o agotar el presupuesto. true si queda algo para el próximo pump().
    bool dispatchBacklog()
    {
        const auto start = std::chrono::steady_clock::now();
        const auto budget = std::chrono::milliseconds(pumpBudgetMs.load(std::memory_order_relaxed));
        while (!backlog.empty())
        {
            InEvent event = std::move(backlog.front());
            backlog.pop_front();
            if (event.kind == InEvent::Kind::Command)
            {
                if (!event.priority) // WS-179 (c): `panic.set` no ocupó hueco en la cola; tiene la suya
                {
                    event.conn->pendingCommands.fetch_sub(1, std::memory_order_acq_rel);
                    pendingTotal.fetch_sub(1, std::memory_order_acq_rel);
                }
                else
                    event.conn->pendingPanic.fetch_sub(1, std::memory_order_acq_rel);
                dispatched.fetch_add(1, std::memory_order_relaxed);
                const auto waited = nowMs() - event.queuedAtMs;
                if (waited > maxWaitMs.load(std::memory_order_relaxed))
                    maxWaitMs.store(waited, std::memory_order_relaxed);
            }
            {
                const UrgentGuard guard(*this, event); // WS-179 (c): confirma tras aplicar, también si lanza
                dispatch(event);
            }
            if (std::chrono::steady_clock::now() - start >= budget)
                break;
        }
        return !backlog.empty();
    }

    void serveHttpJobs()
    {
        std::vector<std::shared_ptr<HttpJob>> jobs;
        {
            std::lock_guard lock(mutex);
            jobs.swap(httpJobs);
        }
        for (const auto& job : jobs)
        {
            const auto full = handler->makeStateFull();
            setLastRevision(full.revision);
            const json state = json::parse(full.state, nullptr, false);
            job->body.set_value(
                json{{"revision", full.revision}, {"state", state.is_discarded() ? json::object() : state}}.dump(
                    -1, ' ', false, json::error_handler_t::replace));
        }
    }

    void joinRetired()
    {
        std::vector<ConnPtr> done;
        {
            std::lock_guard lock(mutex);
            for (auto it = retired.begin(); it != retired.end();)
            {
                if ((*it)->writerDone)
                {
                    done.push_back(*it);
                    it = retired.erase(it);
                }
                else
                    ++it;
            }
        }
        for (auto& conn : done)
            if (conn->writer.joinable())
                conn->writer.join();
    }

    void failPendingHttpJobs()
    {
        std::vector<std::shared_ptr<HttpJob>> jobs;
        {
            std::lock_guard lock(mutex);
            jobs.swap(httpJobs);
        }
        for (const auto& job : jobs)
            job->body.set_value({});
    }
};

// --------------------------------------------------------------------------------------------------------------------

ProtocolServerImpl::ProtocolServerImpl() : state_(std::make_unique<State>())
{
}

ProtocolServerImpl::~ProtocolServerImpl()
{
    stop();
}

ServerStartResult ProtocolServerImpl::start(const ServerConfig& config, CommandHandler& handler)
{
    auto& s = *state_;
    ServerStartResult result;
    if (s.server)
    {
        result.error = "El servidor ya está arrancado";
        return result;
    }
    s.config = config;
    s.handler = &handler;
    s.stopping = false;
    s.staticRootCanonical.clear();
    if (!config.staticRoot.empty())
    {
        std::error_code ec;
        auto root = std::filesystem::canonical(config.staticRoot, ec);
        if (!ec && std::filesystem::is_directory(root, ec))
            s.staticRootCanonical = std::move(root);
    }
    ix::initNetSystem();
    s.netInitialised = true;

    const std::string host = config.allowLan ? "0.0.0.0" : "127.0.0.1";
    std::string lastError;
    for (int port = config.firstPort; port <= config.lastPort; ++port)
    {
        if (isPortInUse("127.0.0.1", port))
        {
            lastError = "el puerto " + std::to_string(port) + " está ocupado";
            continue;
        }
        std::string listenError;
        if (!s.listenOn(host, port, listenError)) // WS-037: la apertura vive en State::listenOn
        {
            lastError = listenError;
            continue;
        }
        result.ok = true;
        result.port = static_cast<std::uint16_t>(port);
        result.httpPort = result.port;
        return result;
    }
    ix::uninitNetSystem();
    s.netInitialised = false;
    result.error = "No se pudo abrir ningún puerto entre " + std::to_string(config.firstPort) + " y " +
                   std::to_string(config.lastPort) + ": " + lastError;
    return result;
}

void ProtocolServerImpl::stop()
{
    auto& s = *state_;
    if (!s.server && !s.netInitialised) // WS-037: tras un setAllowLan fallido puede no haber servidor pero sí hilos
        return;
    s.stopping = true;
    s.failPendingHttpJobs();
    // Da tiempo a los escritores a vaciar sus colas (p. ej. el result de engine.shutdown) antes de cerrar los sockets.
    s.flushOutboxes(500ms);
    if (s.server)
    {
        s.server->stop();
        s.server.reset();
    }
    // WS-179 (c): contado => aplicado. El `panic.set` que ya pidió el pánico al audio se entrega al handler (que lo
    // aplica y lo publica) antes de descartar el resto de la cola; sólo entonces se confirma.
    if (s.handler)
    {
        s.takeInbox();
        s.dispatchPanicFirst(true);
    }

    std::vector<State::ConnPtr> all;
    {
        std::lock_guard lock(s.mutex);
        for (auto& [id, conn] : s.conns)
            all.push_back(conn);
        for (auto& conn : s.retired)
            all.push_back(conn);
        s.conns.clear();
        s.retired.clear();
        s.inbox.clear();
    }
    s.backlog.clear(); // WS-112
    s.pendingTotal.store(0, std::memory_order_relaxed);
    s.mainBusy.store(false, std::memory_order_release);
    for (auto& conn : all)
    {
        conn->outbox.close();
        conn->outbox.setPaused(false);
    }
    for (auto& conn : all)
        if (conn->writer.joinable())
            conn->writer.join();
    if (s.netInitialised)
    {
        ix::uninitNetSystem();
        s.netInitialised = false;
    }
}

void ProtocolServerImpl::pump()
{
    auto& s = *state_;
    // WS-179 (c): sin `server` también (un setAllowLan() que no pudo reatar el puerto): lo recibido antes del cierre se
    // sigue despachando; si no, un `panic.set` urgente quedaría forzado para siempre (H1 de la revisión).
    if (!s.handler)
        return;
    // WS-112: los `ping` antes que las órdenes y, como mucho, kPumpCommandBudgetMs de órdenes por pump(); lo que
    // quede se despacha en el siguiente, en el mismo orden.
    s.takeInbox();
    s.dispatchPanicFirst(); // WS-179 (c): `panic.set` antes que los `ping` y que el resto de órdenes
    s.answerPendingPings();
    const bool more = s.dispatchBacklog();

    s.serveHttpJobs();

    const auto now = nowMs();
    for (const auto& conn : s.snapshotConns())
    {
        if (!conn->ready)
            continue;
        // Desbordamiento de la cola: el cliente recibe un state.full nuevo en lugar de los deltas descartados.
        if (conn->outbox.takeResyncRequest())
            s.sendStateFull(*conn);
        // Latido (ADR-0003 §b): quien ya envió ping y calla 3 intervalos se da por caído. Los clientes que no usan el
        // latido (curl, websocat) no se cortan: los detecta el cierre del socket.
        if (conn->pinged &&
            now - conn->lastPingMs > static_cast<std::int64_t>(kMissedPingsBeforeDrop) * kPingIntervalMs)
        {
            conn->pinged = false;
            conn->outbox.pushReliable({}, true);
        }
    }
    s.joinRetired();
    if (more)
        s.wakeMain(); // WS-112: queda trabajo; el bucle de main vuelve enseguida tras atender lo demás
}

void ProtocolServerImpl::broadcast(const Delta& delta)
{
    auto& s = *state_;
    s.setLastRevision(delta.revision);
    const auto text = serialize(ServerMessage{delta});
    for (const auto& conn : s.snapshotConns())
        if (conn->ready)
            conn->outbox.pushDroppable(text);
}

void ProtocolServerImpl::sendMeters(const MetersFrame& frame)
{
    auto& s = *state_;
    for (const auto& conn : s.snapshotConns())
    {
        if (!conn->ready || !conn->meters)
            continue;
        MetersFrame filtered = frame;
        // WS-211: sin `points` = los cuatro clásicos; los de etapa sólo salen si el cliente los pide por su nombre.
        std::erase_if(filtered.readings,
                      [&](const MeterReading& reading)
                      {
                          if (conn->meterPoints.empty())
                              return isStageMeterPoint(reading.key.point);
                          return std::find(conn->meterPoints.begin(), conn->meterPoints.end(), reading.key.point) ==
                                 conn->meterPoints.end();
                      });
        conn->outbox.pushDroppable(serialize(ServerMessage{filtered}));
    }
}

bool ProtocolServerImpl::stageMetersRequested() const // WS-211
{
    for (const auto& conn : state_->snapshotConns())
        if (conn->ready && conn->meters &&
            std::any_of(conn->meterPoints.begin(), conn->meterPoints.end(),
                        [](MeterPoint point) { return isStageMeterPoint(point); }))
            return true;
    return false;
}

void ProtocolServerImpl::sendNotice(const Notice& notice)
{
    auto& s = *state_;
    const auto text = serialize(ServerMessage{notice});
    for (const auto& conn : s.snapshotConns())
        if (conn->ready)
            conn->outbox.pushReliable(text);
}

std::vector<ClientInfo> ProtocolServerImpl::clients() const
{
    auto& s = *state_;
    std::vector<ClientInfo> result;
    for (const auto& conn : s.snapshotConns())
        if (conn->ready)
            result.push_back(conn->info);
    return result;
}

// --- WS-037 ---
bool ProtocolServerImpl::allowLan() const
{
    return state_->config.allowLan;
}

ServerStartResult ProtocolServerImpl::setAllowLan(bool allow)
{
    auto& s = *state_;
    ServerStartResult result;
    result.port = s.port;
    result.httpPort = s.port;
    if (!s.server)
    {
        const auto text = engine_texts::networkLanNotStarted();
        result.error = text.message;
        result.errorArgs = text.args;
        return result;
    }
    if (s.config.allowLan == allow)
    {
        result.ok = true;
        return result;
    }
    s.failPendingHttpJobs();
    s.flushOutboxes(500ms);
    s.server->stop(); // cierra los WebSockets y une los hilos de conexión
    s.server.reset();
    s.postMissingCloses();

    std::string error;
    const auto rebind = [&](bool lan)
    {
        const std::string host = lan ? "0.0.0.0" : "127.0.0.1";
        for (int attempt = 0; attempt < 20; ++attempt)
        {
            if (s.listenOn(host, s.port, error))
                return true;
            std::this_thread::sleep_for(50ms);
        }
        return false;
    };
    if (rebind(allow))
    {
        s.config.allowLan = allow;
        result.ok = true;
        return result;
    }
    const std::string detail = error; // `rebind` vuelve a escribir `error`: el motivo es el del primer intento
    const bool restored = rebind(!allow);
    const auto text =
        engine_texts::networkLanFailed(static_cast<int>(s.port), allow ? "0.0.0.0" : "127.0.0.1", detail, !restored);
    result.error = text.message;
    result.errorArgs = text.args;
    return result;
}
// --- fin WS-037 ---

void ProtocolServerImpl::setOutboxCapacityForTests(std::size_t capacity)
{
    auto& s = *state_;
    s.outboxCapacity = capacity;
    for (const auto& conn : s.snapshotConns())
        conn->outbox.setCapacity(capacity);
}

void ProtocolServerImpl::pauseWritersForTests(bool paused)
{
    for (const auto& conn : state_->snapshotConns())
        conn->outbox.setPaused(paused);
}

ProtocolServerImpl::ConnDebug ProtocolServerImpl::connDebugForTests(std::uint32_t clientId) const
{
    ConnDebug debug;
    for (const auto& conn : state_->snapshotConns())
    {
        if (conn->clientId != clientId)
            continue;
        debug.found = true;
        debug.textsRead = conn->textsRead.load(std::memory_order_relaxed);
        debug.pendingPanic = conn->pendingPanic.load(std::memory_order_relaxed);
        debug.pendingCommands = conn->pendingCommands.load(std::memory_order_relaxed);
        debug.outboxSize = conn->outbox.size();
        debug.outboxIdle = conn->outbox.isIdle();
        if (const auto ws = conn->ws.lock())
            debug.socketBuffered = ws->bufferedAmount();
    }
    return debug;
}

// --- WS-112 ---
CommandQueueStats ProtocolServerImpl::commandQueueStats() const
{
    const auto& s = *state_;
    CommandQueueStats stats;
    stats.pending = s.pendingTotal.load(std::memory_order_relaxed);
    stats.peakPending = s.peakPending.load(std::memory_order_relaxed);
    stats.dispatched = s.dispatched.load(std::memory_order_relaxed);
    stats.rejectedClient = s.rejectedClient.load(std::memory_order_relaxed);
    stats.rejectedEngine = s.rejectedEngine.load(std::memory_order_relaxed);
    stats.maxWaitMs = s.maxWaitMs.load(std::memory_order_relaxed);
    stats.busyPongs = s.busyPongs.load(std::memory_order_relaxed);
    stats.limitPerClient = s.limitPerClient.load(std::memory_order_relaxed);
    stats.limit = s.limitTotal.load(std::memory_order_relaxed);
    return stats;
}

void ProtocolServerImpl::setMainBusy(bool busy)
{
    auto& s = *state_;
    if (!busy || s.handler == nullptr)
    {
        s.mainBusy.store(false, std::memory_order_release);
        return;
    }
    // La plantilla del `pong` se toma ahora, en main: la revisión de lo ya enviado y el reloj del motor.
    const auto pong = s.handler->makePong(0);
    s.busyRevision.store(pong.revision, std::memory_order_relaxed);
    s.busyAudioBlocks.store(pong.audioBlocks, std::memory_order_relaxed);
    s.busyClockMs.store(pong.clockMs, std::memory_order_relaxed);
    s.busySinceMs.store(nowMs(), std::memory_order_relaxed);
    s.mainBusy.store(true, std::memory_order_release);
}

void ProtocolServerImpl::setCommandQueueLimitsForTests(std::size_t perClient, std::size_t total)
{
    state_->limitPerClient = perClient;
    state_->limitTotal = total;
}

void ProtocolServerImpl::setPumpBudgetForTests(std::chrono::milliseconds budget)
{
    state_->pumpBudgetMs = budget.count();
}

void ProtocolServerImpl::failListenForTests(bool fail)
{
    state_->failListenForTests = fail; // WS-179 (c)
}

void ProtocolServerImpl::setMainBusyPongMaxForTests(std::chrono::milliseconds max)
{
    state_->busyPongMaxMs = max.count();
}
// --- fin WS-112 ---

std::unique_ptr<ProtocolServer> createProtocolServer()
{
    return std::make_unique<ProtocolServerImpl>();
}
} // namespace backlinedsp
