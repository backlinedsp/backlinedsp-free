// WS-219 (b3): «Escuchar entrada» vista desde la fuente del protocolo (ProtocolRackSource) y la proyección del estado,
// sobre un servidor de mentira que graba las órdenes `channel.listenInput`: la clave `listenInput` del documento (con y
// sin ella, encendida por otro cliente), la orden al pulsar, que repetir `true` es la renovación (la manda el
// temporizador de la pantalla de plugin; aquí se repite a mano), una sola suelta, que un rechazo
// `channel.inputNotAudible` deja de renovar y que sin conexión o sin clave no se manda nada. Sin ventanas, dispositivos
// ni entrada simulada. Nombres de TEST_CASE en ASCII; etiqueta [ws219b3].

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "backlinedsp/ui/rack/StateProjection.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <mutex>
#include <random>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
constexpr const char* kToken = "tok-ws219b3-0123456789";

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

/// ch1 con la clave apagada, ch2 con ella encendida (otro cliente), ch3 como un motor anterior (sin la clave).
constexpr const char* kState = R"({"channelOrder":["ch1","ch2","ch3"],
    "channels":{"ch1":{"name":"A","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,"chain":[],
                       "inputGainDb":0.0,"listenInput":false},
                "ch2":{"name":"B","kind":"input","in":[2],"out":[2],"gainDb":0.0,"mute":false,"chain":[],
                       "inputGainDb":0.0,"listenInput":true},
                "ch3":{"name":"C","kind":"input","in":[3],"out":[3],"gainDb":0.0,"mute":false,"chain":[]}},
    "plugins":{},"snapshotOrder":[],"snapshots":{},"activeSnapshot":null,
    "engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":false},
    "session":{"name":"Escucha"}})";

class ListenHandler : public CommandHandler
{
public:
    std::variant<Welcome, ErrorInfo> onHello(const ClientInfo&, const Hello&) override
    {
        Welcome welcome;
        welcome.engineVersion = "test";
        welcome.product = "Fake";
        welcome.instanceId = "fake";
        welcome.limits = kReferenceLimits;
        return welcome;
    }
    Pong makePong(std::uint64_t seq) override
    {
        return Pong{seq, 1, 0};
    }
    StateFull makeStateFull() override
    {
        return StateFull{1, kState};
    }
    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        result.revision = 1;
        if (const auto* listen = std::get_if<ChannelListenInput>(&envelope.command))
        {
            std::lock_guard lock(mutex);
            orders.push_back(*listen);
            if (listen->on && refuse)
            {
                result.ok = false;
                result.error = ErrorInfo{ErrorCode::ChannelInputNotAudible, "La entrada no llega a su salida", {}};
            }
            else if (listen->on)
                result.data = R"({"leaseMs":2000})";
        }
        if (std::holds_alternative<AudioListDevices>(envelope.command))
            result.data = R"({"backends":[]})";
        reply(std::move(result));
    }
    void onDisconnected(const ClientInfo&, bool) override
    {
    }
    int count(bool on)
    {
        std::lock_guard lock(mutex);
        int n = 0;
        for (const auto& o : orders)
            n += o.on == on ? 1 : 0;
        return n;
    }
    std::atomic<bool> refuse{false};

private:
    std::mutex mutex;
    std::vector<ChannelListenInput> orders;
};

struct Rig
{
    Rig()
    {
        ServerConfig config;
        config.firstPort = nextPort();
        config.lastPort = static_cast<std::uint16_t>(config.firstPort + 4);
        config.localToken = kToken;
        config.instanceId = "fake";
        config.engineVersion = "test";
        started = server.start(config, handler);
        REQUIRE(started.ok);
        pumper = std::make_unique<PumpThread>([this] { server.pump(); });
        source.connect("127.0.0.1", started.port, kToken);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    }
    ~Rig()
    {
        source.disconnect();
        pumper.reset();
    }

    /// Corre el bucle de mensajes de JUCE (donde vive el temporizador de renovación) y las actualizaciones de la
    /// fuente.
    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 6000ms)
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline)
        {
            clock += 0.01;
            source.update(clock);
            if (done())
                return true;
            std::this_thread::sleep_for(2ms);
        }
        return false;
    }
    void run(std::chrono::milliseconds span)
    {
        waitFor([] { return false; }, span);
    }
    const ChannelView& channel(std::uint32_t id) const
    {
        for (const auto& c : source.state().channels)
            if (c.id.value == id)
                return c;
        FAIL("canal inexistente");
        return source.state().channels.front();
    }

    ListenHandler handler;
    ProtocolServerImpl server;
    ServerStartResult started;
    std::unique_ptr<PumpThread> pumper;
    ProtocolRackSource source;
    double clock = 0.0;
};
} // namespace

TEST_CASE("ws219b3 projection: the listenInput key is known only when the document carries it", "[ws219b3][projection]")
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{1, kState}));
    const auto rack = projectRackState(mirror.project(kReferenceLimits), {});
    REQUIRE(rack.channels.size() == 3);
    CHECK(rack.channels[0].listenInputKnown);
    CHECK_FALSE(rack.channels[0].listenInput);
    CHECK(rack.channels[1].listenInputKnown);
    CHECK(rack.channels[1].listenInput);            // lo mantiene otro cliente
    CHECK_FALSE(rack.channels[2].listenInputKnown); // un motor anterior: sin clave, sin botón
    CHECK_FALSE(rack.channels[2].listenInput);
}

TEST_CASE("ws219b3 source: pressing sends one order, repeating true renews it and releasing sends one false",
          "[ws219b3][source]")
{
    Rig r;
    REQUIRE(r.channel(1).listenInputKnown);
    CHECK(r.source.setInputListen(ChannelId{1}, true) == CommandResult::Ok);
    CHECK(r.source.inputListenRenewals() == 0);
    for (int i = 0; i < 3; ++i) // lo que hace el temporizador de la pantalla cada 500 ms
        CHECK(r.source.setInputListen(ChannelId{1}, true) == CommandResult::Ok);
    CHECK(r.source.inputListenRenewals() == 3);
    REQUIRE(r.waitFor([&] { return r.handler.count(true) == 4; }));
    CHECK(r.handler.count(false) == 0);
    CHECK(r.source.setInputListen(ChannelId{1}, false) == CommandResult::Ok);
    CHECK(r.source.setInputListen(ChannelId{1}, false) == CommandResult::NoChange); // una sola suelta
    REQUIRE(r.waitFor([&] { return r.handler.count(false) == 1; }));
    r.run(300ms);
    CHECK(r.handler.count(false) == 1);
    CHECK(r.handler.count(true) == 4);
}

TEST_CASE("ws219b3 source: a rejection stops the renewals and a channel without the key sends nothing",
          "[ws219b3][source]")
{
    {
        Rig r;
        r.handler.refuse = true;
        CHECK(r.source.setInputListen(ChannelId{1}, true) == CommandResult::Ok);
        REQUIRE(r.waitFor([&] { return r.source.inputListenRefused(ChannelId{1}); }));
        CHECK(r.source.setInputListen(ChannelId{1}, true) == CommandResult::NoChange); // rechazada: no se renueva
        r.run(200ms);
        CHECK(r.handler.count(true) == 1);
        CHECK(r.source.inputListenRenewals() == 0);
        CHECK(r.source.setInputListen(ChannelId{1}, false) == CommandResult::Ok);
        // una pulsación nueva vuelve a intentarlo
        r.handler.refuse = false;
        CHECK_FALSE(r.source.inputListenRefused(ChannelId{1}));
        CHECK(r.source.setInputListen(ChannelId{1}, true) == CommandResult::Ok);
        REQUIRE(r.waitFor([&] { return r.handler.count(true) == 2; }));
        CHECK_FALSE(r.source.inputListenRefused(ChannelId{1}));
        CHECK(r.source.setInputListen(ChannelId{1}, false) == CommandResult::Ok);
    }
    {
        Rig r;
        CHECK(r.source.setInputListen(ChannelId{3}, true) == CommandResult::Unsupported); // motor anterior
        CHECK(r.source.setInputListen(ChannelId{9}, true) == CommandResult::NotFound);
        r.run(300ms);
        CHECK(r.handler.count(true) == 0);
        CHECK(r.handler.count(false) == 0);
        CHECK(r.source.setInputListen(ChannelId{1}, false) == CommandResult::NoChange); // soltar sin retener
        CHECK(r.channel(2).listenInput); // la de otro cliente se ve encendida
    }
}

TEST_CASE("ws219b3 source: without a connection nothing is sent", "[ws219b3][source]")
{
    Rig r;
    r.source.disconnect();
    r.run(100ms);
    CHECK(r.source.setInputListen(ChannelId{1}, true) != CommandResult::Ok);
    CHECK(r.handler.count(true) == 0);
}
