#pragma once

// Implementación del servidor del protocolo (WS-017). La fábrica pública devuelve ProtocolServer; los tests que
// necesitan simular un cliente lento incluyen esta cabecera. No es API pública: vive en core/src. Las cabeceras de
// ixwebsocket no salen del .cpp.

#include "backlinedsp/protocol/ProtocolServer.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace backlinedsp
{
/// Servidor del protocolo. @thread start/stop/pump/broadcast/sendMeters/sendNotice/clients: main (los hilos de red de
/// ixwebsocket sólo encolan) @owner el motor @blocking start/stop: sí (sockets); el resto no
class ProtocolServerImpl final : public ProtocolServer
{
public:
    ProtocolServerImpl();
    ~ProtocolServerImpl() override;

    ProtocolServerImpl(const ProtocolServerImpl&) = delete;
    ProtocolServerImpl& operator=(const ProtocolServerImpl&) = delete;

    ServerStartResult start(const ServerConfig& config, CommandHandler& handler) override;
    void stop() override;
    void pump() override;
    void broadcast(const Delta& delta) override;
    void sendMeters(const MetersFrame& frame) override;
    void sendNotice(const Notice& notice) override;
    std::vector<ClientInfo> clients() const override;
    ServerStartResult setAllowLan(bool allow) override;   // WS-037
    bool allowLan() const override;                       // WS-037
    CommandQueueStats commandQueueStats() const override; // WS-112
    void setMainBusy(bool busy) override;                 // WS-112
    bool stageMetersRequested() const override;           // WS-211

    /// Tests: capacidad de la cola de cada cliente (nuevos y existentes). Por defecto kClientOutboxCapacity.
    void setOutboxCapacityForTests(std::size_t capacity);

    /// Tests: pausa los escritores de todos los clientes (la cola crece como con un cliente lento).
    void pauseWritersForTests(bool paused);

    /// WS-112, tests: topes de la cola de órdenes (por defecto kMaxPendingCommandsPerClient y kMaxPendingCommands),
    /// presupuesto de pump() (kPumpCommandBudgetMs) y tope de los `pong` con main ocupado (kMainBusyPongMaxMs).
    void setCommandQueueLimitsForTests(std::size_t perClient, std::size_t total);
    void setPumpBudgetForTests(std::chrono::milliseconds budget);
    void setMainBusyPongMaxForTests(std::chrono::milliseconds max);

    /// WS-179 (c), tests: listen() falla (simula que setAllowLan() no puede reatar el puerto en ninguna dirección).
    void failListenForTests(bool fail);

    /// WS-179 (c) ronda 3, tests: estado de un cliente visto desde el servidor, para el diagnóstico de los tests de
    /// red.
    struct ConnDebug
    {
        bool found = false;
        std::uint64_t textsRead = 0;     ///< mensajes de texto que leyó su hilo de red de ixwebsocket
        std::size_t pendingPanic = 0;    ///< `panic.set` en la cola de main
        std::size_t pendingCommands = 0; ///< órdenes en la cola de main
        std::size_t outboxSize = 0;      ///< mensajes en su cola de salida
        bool outboxIdle = true;          ///< cola de salida vacía y nada a medio enviar
        std::size_t socketBuffered = 0;  ///< bytes en el búfer de envío de ixwebsocket (bufferedAmount)
    };
    ConnDebug connDebugForTests(std::uint32_t clientId) const;

private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace backlinedsp
