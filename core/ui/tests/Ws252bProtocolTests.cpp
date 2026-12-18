// WS-252 (b): la escucha vista desde la fuente del protocolo (ProtocolRackSource) y la proyección del estado, sobre un
// servidor de mentira que graba las órdenes `listen.set` / `listen.clear`: las claves `listen` y `solo` del documento
// (con y sin ellas: un motor anterior no las trae), las órdenes que se mandan y que sin las claves no se manda nada.
// Sin ventanas, dispositivos ni entrada simulada. Nombres de TEST_CASE en ASCII; etiqueta [ws252b].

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
#include <string>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
constexpr const char* kToken = "tok-ws252b-0123456789ab";

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

/// ch1 en solo, escucha designada en 7-8 pero no disponible (al dispositivo le falta la 8) y solapada con ch2.
constexpr const char* kState = R"({"channelOrder":["ch1","ch2"],
    "channels":{"ch1":{"name":"A","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,"solo":true,"chain":[]},
                "ch2":{"name":"B","kind":"input","in":[2],"out":[2],"gainDb":0.0,"mute":false,"chain":[]}},
    "plugins":{},"snapshotOrder":[],"snapshots":{},"activeSnapshot":null,
    "listen":{"designated":true,"outputs":[7,8],"point":"afl","levelDb":-12.5,"available":false,
              "reason":"missingChannels","missing":[8],"overlapping":["ch2"],"freeOutputs":[3,4,7]},
    "solo":{"active":["ch1"],"routing":"inPlace"},
    "engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":false},
    "session":{"name":"Escucha"}})";

constexpr const char* kOldState = R"({"channelOrder":["ch1"],
    "channels":{"ch1":{"name":"A","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,"chain":[]}},
    "plugins":{},"snapshotOrder":[],"snapshots":{},"activeSnapshot":null,
    "engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":false},
    "session":{"name":"Anterior"}})";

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
        return StateFull{1, state};
    }
    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        result.revision = 1;
        {
            std::lock_guard lock(mutex);
            if (const auto* set = std::get_if<ListenSet>(&envelope.command))
                sets.push_back(*set);
            else if (std::holds_alternative<ListenClear>(envelope.command))
                ++clears;
        }
        if (std::holds_alternative<AudioListDevices>(envelope.command))
            result.data = R"({"backends":[]})";
        reply(std::move(result));
    }
    void onDisconnected(const ClientInfo&, bool) override
    {
    }
    std::size_t setCount()
    {
        std::lock_guard lock(mutex);
        return sets.size();
    }
    ListenSet lastSet()
    {
        std::lock_guard lock(mutex);
        return sets.back();
    }
    int clearCount()
    {
        std::lock_guard lock(mutex);
        return clears;
    }
    std::string state = kState;

private:
    std::mutex mutex;
    std::vector<ListenSet> sets;
    int clears = 0;
};

struct Rig
{
    explicit Rig(const char* document = kState)
    {
        handler.state = document;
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

    ListenHandler handler;
    ProtocolServerImpl server;
    ServerStartResult started;
    std::unique_ptr<PumpThread> pumper;
    ProtocolRackSource source;
    double clock = 0.0;
};
} // namespace

TEST_CASE("ws252b projection: the listen and solo keys become the rack listen info", "[ws252b][projection]")
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{1, kState}));
    const auto rack = projectRackState(mirror.project(kReferenceLimits), {});
    const auto& listen = rack.listen;
    CHECK(listen.known);
    CHECK(listen.designated);
    CHECK(listen.outputs == std::vector<int>{7, 8});
    CHECK(listen.afl);
    CHECK(listen.levelDb == -12.5f);
    CHECK_FALSE(listen.available);
    CHECK(listen.reason == "missingChannels");
    CHECK(listen.missing == std::vector<int>{8});
    CHECK(listen.overlapping == std::vector<ChannelId>{ChannelId{2}});
    CHECK(listen.freeOutputs == std::vector<int>{3, 4, 7});
    CHECK(listen.soloActive == std::vector<ChannelId>{ChannelId{1}});
    CHECK_FALSE(listen.soloOnListen); // los solos suenan en la PA: la barra avisa en rojo

    StateMirror old;
    REQUIRE(old.applyFull(StateFull{1, kOldState}));
    const auto before = projectRackState(old.project(kReferenceLimits), {});
    CHECK_FALSE(before.listen.known); // un motor anterior: sin claves, sin escucha
    CHECK_FALSE(before.listen.designated);
}

TEST_CASE("ws252b source: set and clear send one order each and only when something changes", "[ws252b][source]")
{
    Rig r;
    CHECK(r.source.state().listen.known);
    ListenRequest outputs;
    outputs.outputs = std::vector<int>{3, 4};
    CHECK(r.source.setListen(outputs) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return r.handler.setCount() == 1; }));
    REQUIRE(r.handler.lastSet().out.has_value());
    CHECK(*r.handler.lastSet().out == std::vector<int>{3, 4});
    CHECK_FALSE(r.handler.lastSet().point.has_value());

    ListenRequest same;
    same.outputs = std::vector<int>{7, 8}; // ya es la escucha publicada
    same.afl = true;
    same.levelDb = -12.5f;
    CHECK(r.source.setListen(same) == CommandResult::NoChange);

    ListenRequest level;
    level.afl = false;
    level.levelDb = -30.0f;
    CHECK(r.source.setListen(level) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return r.handler.setCount() == 2; }));
    CHECK(r.handler.lastSet().point == "pfl");
    CHECK(r.handler.lastSet().gainDb == -30.0f);
    CHECK_FALSE(r.handler.lastSet().out.has_value());

    ListenRequest bad;
    bad.outputs = std::vector<int>{1, 2, 3};
    CHECK(r.source.setListen(bad) == CommandResult::Invalid);
    bad.outputs = std::vector<int>{4, 4};
    CHECK(r.source.setListen(bad) == CommandResult::Invalid);

    CHECK(r.source.clearListen() == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return r.handler.clearCount() == 1; }));
    r.run(200ms);
    CHECK(r.handler.setCount() == 2);
}

TEST_CASE("ws252b source: an engine without the listen keys is unsupported and sends nothing", "[ws252b][source]")
{
    Rig r(kOldState);
    CHECK_FALSE(r.source.state().listen.known);
    ListenRequest outputs;
    outputs.outputs = std::vector<int>{3, 4};
    CHECK(r.source.setListen(outputs) == CommandResult::Unsupported);
    CHECK(r.source.clearListen() == CommandResult::Unsupported);
    r.run(200ms);
    CHECK(r.handler.setCount() == 0);
    CHECK(r.handler.clearCount() == 0);
}
