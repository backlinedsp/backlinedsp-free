#pragma once

// Cliente síncrono del protocolo (WS-017): lo usan backlinedsp-cli, `--headless --selftest` y los tests. Bloquea con
// tiempos máximos; no es para una UI. Las cabeceras de ixwebsocket no salen del .cpp. No es API pública: vive en
// core/src (la UI de escritorio tendrá su propio cliente asíncrono en WS-032).

#include "backlinedsp/protocol/Codec.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp
{
struct HttpReply
{
    int status = 0; ///< 0 = no se pudo conectar
    std::string body;
    std::string error;
    std::map<std::string, std::string> headers; ///< WS-037: nombres en minúsculas
};

/// GET sencillo a http://host:port/path. `bearer` vacío = sin Authorization; `origin` vacío = sin Origin.
/// @thread any @owner devuelve una copia @blocking sí (red, hasta `timeout`)
HttpReply httpGet(const std::string& host, std::uint16_t port, const std::string& path, const std::string& bearer = {},
                  const std::string& origin = {}, std::chrono::milliseconds timeout = std::chrono::seconds(3));

/// Cliente síncrono: un hilo lo usa de principio a fin. @thread el que lo crea @owner el llamante @blocking sí (todas
/// las esperas tienen tiempo máximo)
class EngineClient
{
public:
    struct Options
    {
        std::string host = "127.0.0.1";
        std::uint16_t port = kDefaultPort;
        std::string token;
        ClientKind kind = ClientKind::Cli;
        std::string name = "backlinedsp-cli";
        std::string origin; ///< vacío = como un cliente nativo (sin cabecera Origin)
        ProtocolVersion version = kProtocolVersion;
        std::int64_t processId =
            0; ///< WS-198: `hello.pid` (sólo cuenta si es un cliente `desktop` local); 0 = no lo dice
    };

    EngineClient();
    ~EngineClient();
    EngineClient(const EngineClient&) = delete;
    EngineClient& operator=(const EngineClient&) = delete;

    /// Abre el socket (sin enviar nada). false si no abre antes de `timeout`.
    bool open(const Options& options, std::chrono::milliseconds timeout = std::chrono::seconds(3));

    /// open() + hello. Espera `welcome` y el `state.full` siguiente. false si el motor responde `error` (queda en
    /// lastError()) o no contesta a tiempo.
    bool connect(const Options& options, std::chrono::milliseconds timeout = std::chrono::seconds(3));

    bool send(const ClientMessage& message);
    bool sendRaw(const std::string& text);

    /// Siguiente mensaje del motor, o nullopt si no llega en `timeout`. Los textos ilegibles se ignoran.
    std::optional<ServerMessage> receive(std::chrono::milliseconds timeout = std::chrono::seconds(3));

    /// Sigue recibiendo hasta que llegue el `result` de `requestId`; los mensajes anteriores se guardan en `seen`.
    std::optional<Result> waitForResult(std::uint64_t requestId, std::vector<ServerMessage>* seen = nullptr,
                                        std::chrono::milliseconds timeout = std::chrono::seconds(3));

    /// Envía el comando con un id nuevo y devuelve ese id.
    std::uint64_t sendCommand(const Command& command);

    /// ¿Sigue abierto el socket? El cierre remoto se nota en cuanto el hilo de red lo ve.
    bool isOpen() const;

    /// Espera a que el socket se cierre (p. ej. tras un `error` de handshake). true si se cerró a tiempo.
    bool waitClosed(std::chrono::milliseconds timeout = std::chrono::seconds(3));

    void close();

    /// Tests (WS-179 c, ronda 3): con `true`, el hilo de red del cliente deja de leer el socket en el siguiente mensaje
    /// (simula un cliente que no lee: lo que envía el motor se atasca en el socket); con `false` vuelve a leer. close()
    /// también lo suelta. @thread any
    void pauseReadingForTests(bool paused);

    const std::optional<Welcome>& welcome() const noexcept;
    const std::optional<StateFull>& lastStateFull() const noexcept;
    const std::optional<ErrorInfo>& lastError() const noexcept;
    std::uint32_t clientId() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace backlinedsp
