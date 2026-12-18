// WS-252 (c): la escucha en la interfaz vista desde la fuente del protocolo (ProtocolRackSource) sobre un servidor de
// mentira: con SHOW la salida de escucha (`listen.set {out}` y `listen.clear`) queda bloqueada y el punto y el nivel no
// (CA-c8, usando RackCommand de ShowModePolicy); el medidor `meters.listen` (lecturas de ChannelPost con el id
// reservado del bus) llega a `listenMeter()` sin colarse como un canal (CA-c1); y los avisos `solo.cleared` y
// `listen.unavailable` se reenvían a la interfaz con su motivo (CA-c3). Sin ventanas, dispositivos ni entrada simulada;
// los puertos son aleatorios y no son los de producción. Nombres de TEST_CASE en ASCII; etiqueta [ws252c].

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
constexpr const char* kToken = "tok-ws252c-0123456789ab";

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

std::string stateWith(bool show, bool designated)
{
    std::string listen = designated ? R"("listen":{"designated":true,"outputs":[3,4],"point":"pfl","levelDb":-10.0,
                          "available":true,"reason":"ok","freeOutputs":[3,4,5,6]},
          "solo":{"active":["ch1"],"routing":"listen"},)"
                                    : R"("listen":{"designated":false,"outputs":[],"point":"pfl","levelDb":-10.0,
                          "available":false,"reason":"none","freeOutputs":[3,4,5,6]},
          "solo":{"active":[],"routing":"inPlace"},)";
    return std::string(R"({"channelOrder":["ch1","ch2"],
    "channels":{"ch1":{"name":"Voz","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,"solo":true,"chain":[]},
                "ch2":{"name":"Bajo","kind":"input","in":[2],"out":[2],"gainDb":0.0,"mute":false,"chain":[]}},
    "plugins":{},"snapshotOrder":[],"snapshots":{},"activeSnapshot":null,)") +
           listen +
           R"("engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":)" +
           (show ? "true" : "false") + R"(},"session":{"name":"Escucha"}})";
}

class Handler : public CommandHandler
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
            if (std::holds_alternative<ListenSet>(envelope.command))
                ++sets;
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
    int setCount()
    {
        std::lock_guard lock(mutex);
        return sets;
    }
    int clearCount()
    {
        std::lock_guard lock(mutex);
        return clears;
    }
    std::string state;

private:
    std::mutex mutex;
    int sets = 0;
    int clears = 0;
};

struct Rig
{
    Rig(bool show, bool designated)
    {
        handler.state = stateWith(show, designated);
        ServerConfig config;
        config.firstPort = nextPort();
        config.lastPort = static_cast<std::uint16_t>(config.firstPort + 4);
        config.localToken = kToken;
        config.instanceId = "fake";
        config.engineVersion = "test";
        started = server.start(config, handler);
        REQUIRE(started.ok);
        pumper = std::make_unique<PumpThread>(
            [this]
            {
                server.pump();
                std::vector<MetersFrame> frames;
                std::vector<Notice> notes;
                {
                    std::lock_guard lock(mutex);
                    frames = outFrames;
                    notes.swap(outNotices);
                }
                if (!frames.empty() && std::chrono::steady_clock::now() - lastFrame > 10ms)
                {
                    lastFrame =
                        std::chrono::steady_clock::now(); // repite el cuadro (a unos 100 Hz) hasta que se consume
                    for (auto frame : frames)
                    {
                        frame.seq = ++frameSeq;
                        server.sendMeters(frame);
                    }
                }
                for (const auto& n : notes)
                    server.sendNotice(n);
            });
        source.connect("127.0.0.1", started.port, kToken);
        source.setOutcomeListener(
            [this](const CommandOutcome& o)
            {
                std::lock_guard lock(mutex);
                outcomes.push_back(o);
            });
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
    void sendMeters(MetersFrame frame)
    {
        std::lock_guard lock(mutex);
        outFrames = {std::move(frame)};
    }
    void sendNotice(Notice notice)
    {
        std::lock_guard lock(mutex);
        outNotices.push_back(std::move(notice));
    }
    std::vector<CommandOutcome> seen()
    {
        std::lock_guard lock(mutex);
        return outcomes;
    }

    Handler handler;
    ProtocolServerImpl server;
    ServerStartResult started;
    std::unique_ptr<PumpThread> pumper;
    ProtocolRackSource source;
    double clock = 0.0;
    std::mutex mutex;
    std::vector<MetersFrame> outFrames;
    std::vector<Notice> outNotices;
    std::vector<CommandOutcome> outcomes;
    std::chrono::steady_clock::time_point lastFrame{};
    std::uint64_t frameSeq = 0;
};
} // namespace

TEST_CASE("ws252c source: with SHOW the listen outputs and clear are locked, the point and the level are not",
          "[ws252c][source][show]")
{
    Rig r(true, true);
    REQUIRE(r.source.state().showMode);
    ListenRequest outputs;
    outputs.outputs = std::vector<int>{5, 6};
    CHECK(r.source.setListen(outputs) == CommandResult::Locked);
    CHECK(r.source.clearListen() == CommandResult::Locked);
    ListenRequest point;
    point.afl = true;
    CHECK(r.source.setListen(point) == CommandResult::Ok);
    ListenRequest level;
    level.levelDb = -20.0f;
    CHECK(r.source.setListen(level) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return r.handler.setCount() == 2; }));
    r.run(200ms);
    CHECK(r.handler.setCount() == 2);   // sólo el punto y el nivel
    CHECK(r.handler.clearCount() == 0); // y ni una orden de las bloqueadas
}

TEST_CASE("ws252c source: without SHOW the outputs and clear go through", "[ws252c][source][show]")
{
    Rig r(false, true);
    ListenRequest outputs;
    outputs.outputs = std::vector<int>{5, 6};
    CHECK(r.source.setListen(outputs) == CommandResult::Ok);
    CHECK(r.source.clearListen() == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return r.handler.setCount() == 1 && r.handler.clearCount() == 1; }));
}

TEST_CASE("ws252c source: the listen meter comes from the reserved bus and is not a channel",
          "[ws252c][source][meters]")
{
    Rig r(false, true);
    CHECK_FALSE(r.source.listenMeter().has_value()); // aún no hay cuadros
    MetersFrame frame;
    frame.readings = {
        {{MeterPoint::ChannelPost, 1, 0}, 0.25f, 0.1f},
        {{MeterPoint::ChannelPost, kListenChannelId.value, 0}, 0.5f, 0.25f},
        {{MeterPoint::ChannelPost, kListenChannelId.value, 1}, 0.25f, 0.5f}, // el máximo de las líneas
    };
    r.sendMeters(frame);
    REQUIRE(r.waitFor([&] { return r.source.listenMeter().has_value() && r.source.listenMeter()->rmsDb > -59.0f; }));
    const auto level = *r.source.listenMeter();
    CHECK(level.peakDb == Catch::Approx(-6.02f).margin(0.1));
    CHECK(level.rmsDb == Catch::Approx(-6.02f).margin(0.1)); // 0,5 de la línea 1
    // El canal 1 conserva lo suyo y los canales no se enteran del bus de escucha.
    CHECK(r.source.meters(ChannelId{1}).out.peakDb == Catch::Approx(-12.04f).margin(0.2));
    CHECK(r.source.meters(ChannelId{2}).out.peakDb < -59.0f);
}

TEST_CASE("ws252c source: a frame without the listen bus has no listen meter", "[ws252c][source][meters]")
{
    Rig r(false, false);
    MetersFrame frame;
    frame.readings = {{{MeterPoint::ChannelPost, 1, 0}, 0.25f, 0.1f}};
    r.sendMeters(frame);
    REQUIRE(r.waitFor([&] { return r.source.meters(ChannelId{1}).out.peakDb > -59.0f; }));
    CHECK_FALSE(r.source.listenMeter().has_value()); // sin escucha designada el motor no manda `listen`
}

TEST_CASE("ws252c source: the listen notices reach the interface with their code, level and text",
          "[ws252c][source][notices]")
{
    Rig r(false, true);
    Notice cleared;
    cleared.level = NoticeLevel::Warning;
    cleared.code = "solo.cleared";
    cleared.message = "Se han quitado los solos";
    cleared.reason = "listenChanged";
    Notice unavailable;
    unavailable.level = NoticeLevel::Warning;
    unavailable.code = "listen.unavailable";
    unavailable.message = "La escucha no esta disponible";
    unavailable.reason = "missingChannels";
    Notice other; // un aviso que la interfaz deja fuera (WS-253 b: `audio.deviceLost` ya llega, ver `ws253b source`)
    other.level = NoticeLevel::Info;
    other.code = "panic.on";
    other.message = "no";
    r.sendNotice(cleared);
    r.sendNotice(unavailable);
    r.sendNotice(other);
    const auto count = [&](const std::string& code)
    {
        int n = 0;
        for (const auto& o : r.seen())
            if (o.type == "notice" && o.errorCode == code)
                ++n;
        return n;
    };
    REQUIRE(r.waitFor([&] { return count("solo.cleared") == 1 && count("listen.unavailable") == 1; }));
    r.run(200ms);
    CHECK(count("solo.cleared") == 1);
    CHECK(count("listen.unavailable") == 1);
    CHECK(count("panic.on") == 0);
    for (const auto& o : r.seen())
        if (o.errorCode == "solo.cleared")
        {
            CHECK(o.level == "warning");
            CHECK(o.message == "Se han quitado los solos");
            CHECK(o.reason == "listenChanged"); // WS-253 (b): el motivo del motor llega a la interfaz
        }
}

TEST_CASE("ws253b source: the engine failures that were not shown reach the interface, the ones left out do not",
          "[ws253b][source][notices]")
{
    Rig r(false, true);
    const std::vector<std::pair<std::string, NoticeLevel>> forwarded = {
        {"audio.deviceLost", NoticeLevel::Warning},    {"audio.deviceFailed", NoticeLevel::Error},
        {"plugin.loadFailed", NoticeLevel::Error},     {"audio.channelRejected", NoticeLevel::Error},
        {"plugin.notInCatalog", NoticeLevel::Warning}, {"session.pluginMissing", NoticeLevel::Warning},
        {"audio.deviceMissing", NoticeLevel::Warning}, {"plugin.stateRejected", NoticeLevel::Warning},
        {"plugin.nonFinite", NoticeLevel::Warning},    {"audio.deviceRestored", NoticeLevel::Info},
        {"session.recoveryKept", NoticeLevel::Warning}};
    const std::vector<std::string> left = {"panic.on",       "panic.off",        "audio.reopening",
                                           "audio.loopback", "plugin.slowState", "thumbnail.unavailable"};
    for (const auto& [code, level] : forwarded)
    {
        Notice n;
        n.level = level;
        n.code = code;
        n.message = "texto " + code;
        r.sendNotice(n);
    }
    for (const auto& code : left)
    {
        Notice n;
        n.level = NoticeLevel::Warning;
        n.code = code;
        n.message = "texto " + code;
        r.sendNotice(n);
    }
    const auto count = [&](const std::string& code)
    {
        int n = 0;
        for (const auto& o : r.seen())
            if (o.type == "notice" && o.errorCode == code)
                ++n;
        return n;
    };
    REQUIRE(r.waitFor([&] { return count("audio.deviceRestored") == 1 && count("plugin.nonFinite") == 1; }));
    r.run(200ms);
    for (const auto& [code, level] : forwarded)
    {
        INFO(code);
        CHECK(count(code) == 1);
    }
    for (const auto& code : left)
    {
        INFO(code);
        CHECK(count(code) == 0);
    }
    for (const auto& o : r.seen())
        if (o.errorCode == "plugin.loadFailed")
        {
            CHECK(o.level == "error");
            CHECK(o.message == "texto plugin.loadFailed");
        }
}
