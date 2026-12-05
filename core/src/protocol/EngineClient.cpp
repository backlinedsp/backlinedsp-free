// Cliente síncrono del protocolo (WS-017): ver EngineClient.h.

// ixwebsocket incluye winsock2.h, que debe ir antes que windows.h.
#include <ixwebsocket/IXHttpClient.h>
#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>

#include "protocol/EngineClient.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>

namespace backlinedsp
{
HttpReply httpGet(const std::string& host, std::uint16_t port, const std::string& path, const std::string& bearer,
                  const std::string& origin, std::chrono::milliseconds timeout)
{
    ix::initNetSystem();
    HttpReply reply;
    {
        ix::HttpClient client;
        auto args = client.createRequest();
        args->connectTimeout = static_cast<int>(std::max<long long>(1, timeout.count() / 1000));
        args->transferTimeout = args->connectTimeout;
        args->compress = false;
        args->followRedirects = false;
        if (!bearer.empty())
            args->extraHeaders["Authorization"] = "Bearer " + bearer;
        if (!origin.empty())
            args->extraHeaders["Origin"] = origin;
        const auto response = client.get("http://" + host + ":" + std::to_string(port) + path, args);
        if (response)
        {
            reply.status = response->statusCode;
            reply.body = response->body;
            reply.error = response->errorMsg;
            for (const auto& [name, value] : response->headers) // WS-037
            {
                std::string lower = name;
                std::transform(lower.begin(), lower.end(), lower.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                reply.headers[lower] = value;
            }
        }
    }
    ix::uninitNetSystem();
    return reply;
}

struct EngineClient::Impl
{
    ix::WebSocket socket;
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<ServerMessage> messages;
    bool opened = false;
    bool closed = false;
    std::optional<Welcome> welcome;
    std::optional<StateFull> stateFull;
    std::optional<ErrorInfo> lastError;
    std::uint64_t nextId = 1;
    bool readPaused = false; // WS-179 (c) ronda 3: pauseReadingForTests()
    std::condition_variable resumeReading;

    void onEvent(const ix::WebSocketMessagePtr& msg)
    {
        std::unique_lock lock(mutex);
        resumeReading.wait(lock, [&] { return !readPaused; }); // el hilo de red de ixwebsocket no vuelve a leer
        switch (msg->type)
        {
        case ix::WebSocketMessageType::Open:
            opened = true;
            break;
        case ix::WebSocketMessageType::Close:
        case ix::WebSocketMessageType::Error:
            closed = true;
            break;
        case ix::WebSocketMessageType::Message:
        {
            ErrorInfo error;
            if (auto parsed = parseServerMessage(msg->str, error))
                messages.push_back(std::move(*parsed));
            break;
        }
        default:
            break;
        }
        cv.notify_all();
    }
};

EngineClient::EngineClient() : impl_(std::make_unique<Impl>())
{
    ix::initNetSystem();
}

EngineClient::~EngineClient()
{
    close();
    impl_.reset();
    ix::uninitNetSystem();
}

bool EngineClient::open(const Options& options, std::chrono::milliseconds timeout)
{
    auto& s = *impl_;
    s.socket.setUrl("ws://" + options.host + ":" + std::to_string(options.port) + "/ws");
    s.socket.disableAutomaticReconnection();
    s.socket.disablePerMessageDeflate();
    ix::WebSocketHttpHeaders headers;
    if (!options.origin.empty())
        headers["Origin"] = options.origin;
    s.socket.setExtraHeaders(headers);
    s.socket.setHandshakeTimeout(static_cast<int>(std::max<long long>(1, timeout.count() / 1000)));
    s.socket.setOnMessageCallback([this](const ix::WebSocketMessagePtr& msg) { impl_->onEvent(msg); });
    s.socket.start();
    std::unique_lock lock(s.mutex);
    return s.cv.wait_for(lock, timeout, [&] { return s.opened || s.closed; }) && s.opened;
}

bool EngineClient::connect(const Options& options, std::chrono::milliseconds timeout)
{
    if (!open(options, timeout))
        return false;
    Hello hello;
    hello.protocolVersion = options.version;
    hello.clientKind = options.kind;
    hello.clientName = options.name;
    hello.token = options.token;
    hello.processId = options.processId; // WS-198
    send(ClientMessage{hello});

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    auto& s = *impl_;
    while (!(s.welcome && s.stateFull))
    {
        const auto left =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0)
            return false;
        const auto message = receive(left);
        if (!message)
            return false;
        if (const auto* w = std::get_if<Welcome>(&*message))
            s.welcome = *w;
        else if (const auto* e = std::get_if<ErrorMessage>(&*message))
            return (s.lastError = e->error, false);
    }
    return true;
}

bool EngineClient::send(const ClientMessage& message)
{
    return sendRaw(serialize(message));
}

bool EngineClient::sendRaw(const std::string& text)
{
    return impl_->socket.sendText(text).success;
}

std::optional<ServerMessage> EngineClient::receive(std::chrono::milliseconds timeout)
{
    auto& s = *impl_;
    std::unique_lock lock(s.mutex);
    s.cv.wait_for(lock, timeout, [&] { return !s.messages.empty() || s.closed; });
    if (s.messages.empty())
        return std::nullopt;
    auto message = std::move(s.messages.front());
    s.messages.pop_front();
    if (const auto* f = std::get_if<StateFull>(&message))
        s.stateFull = *f;
    if (const auto* e = std::get_if<ErrorMessage>(&message))
        s.lastError = e->error;
    return message;
}

std::optional<Result> EngineClient::waitForResult(std::uint64_t requestId, std::vector<ServerMessage>* seen,
                                                  std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true)
    {
        const auto left =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0)
            return std::nullopt;
        auto message = receive(left);
        if (!message)
            return std::nullopt;
        if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == requestId)
            return *result;
        if (seen)
            seen->push_back(std::move(*message));
    }
}

std::uint64_t EngineClient::sendCommand(const Command& command)
{
    const auto id = impl_->nextId++;
    send(ClientMessage{CommandEnvelope{id, command}});
    return id;
}

bool EngineClient::isOpen() const
{
    std::lock_guard lock(impl_->mutex);
    return impl_->opened && !impl_->closed;
}

bool EngineClient::waitClosed(std::chrono::milliseconds timeout)
{
    auto& s = *impl_;
    std::unique_lock lock(s.mutex);
    return s.cv.wait_for(lock, timeout, [&] { return s.closed; });
}

void EngineClient::close()
{
    if (impl_)
    {
        pauseReadingForTests(false); // stop() espera al hilo de red, que podría estar parado en onEvent()
        impl_->socket.stop();
    }
}

void EngineClient::pauseReadingForTests(bool paused)
{
    {
        std::lock_guard lock(impl_->mutex);
        impl_->readPaused = paused;
    }
    impl_->resumeReading.notify_all();
}

const std::optional<Welcome>& EngineClient::welcome() const noexcept
{
    return impl_->welcome;
}

const std::optional<StateFull>& EngineClient::lastStateFull() const noexcept
{
    return impl_->stateFull;
}

const std::optional<ErrorInfo>& EngineClient::lastError() const noexcept
{
    return impl_->lastError;
}

std::uint32_t EngineClient::clientId() const noexcept
{
    return impl_->welcome ? impl_->welcome->clientId : 0;
}
} // namespace backlinedsp
