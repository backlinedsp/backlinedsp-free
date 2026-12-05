// WS-257 (b): la fuente del protocolo (ProtocolRackSource) contra un servidor de mentira: el sujeto de un `notice`
// (`nodeId` de un plugin, `channelId` de un canal) llega al `CommandOutcome` (`plugin`, `channel`); sin ellos, sin
// asignar; y ni el seguimiento de editores ni el de patch reaccionan a un `notice`. Sin ventanas, dispositivos ni
// entrada simulada; los puertos son aleatorios y no son los de producción. Nombres de TEST_CASE en ASCII; etiqueta
// [ws257b].

#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "protocol/ProtocolServerImpl.h"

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
constexpr const char* kToken = "tok-ws257b-0123456789ab";

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    static const int base = 43000 + static_cast<int>(std::random_device{}() % 1000) * 10;
    return static_cast<std::uint16_t>(base + 10 * counter++);
}

const char* const kState = R"({"channelOrder":["ch1","ch2"],
    "channels":{"ch1":{"name":"Voz","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,"chain":[]},
                "ch2":{"name":"Bajo","kind":"input","in":[2],"out":[2],"gainDb":0.0,"mute":false,"chain":[]}},
    "plugins":{},"snapshotOrder":[],"snapshots":{},"activeSnapshot":null,
    "listen":{"designated":false,"outputs":[],"point":"pfl","levelDb":-10.0,"available":false,"reason":"none",
              "freeOutputs":[3,4]},
    "solo":{"active":[],"routing":"inPlace"},
    "engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":false},
    "session":{"name":"Avisos"}})";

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
        return StateFull{1, kState};
    }
    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        result.revision = 1;
        reply(std::move(result));
    }
    void onDisconnected(const ClientInfo&, bool) override
    {
    }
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
        pumper = std::make_unique<PumpThread>(
            [this]
            {
                server.pump();
                std::vector<Notice> notes;
                {
                    std::lock_guard lock(mutex);
                    notes.swap(outNotices);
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
        source.setPatchRejectedListener(
            [this](const PatchRejection&)
            {
                std::lock_guard lock(mutex);
                ++patchRejections;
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
    int rejections()
    {
        std::lock_guard lock(mutex);
        return patchRejections;
    }
    [[nodiscard]] int count(const std::string& code)
    {
        int n = 0;
        for (const auto& o : seen())
            if (o.type == "notice" && o.errorCode == code)
                ++n;
        return n;
    }
    [[nodiscard]] CommandOutcome find(const std::string& code)
    {
        for (const auto& o : seen())
            if (o.type == "notice" && o.errorCode == code)
                return o;
        return {};
    }

    Handler handler;
    ProtocolServerImpl server;
    ServerStartResult started;
    std::unique_ptr<PumpThread> pumper;
    ProtocolRackSource source;
    double clock = 0.0;
    std::mutex mutex;
    std::vector<Notice> outNotices;
    std::vector<CommandOutcome> outcomes;
    int patchRejections = 0;
};

Notice notice(const std::string& code, NoticeLevel level, const std::string& text)
{
    Notice n;
    n.level = level;
    n.code = code;
    n.message = text;
    return n;
}
} // namespace

TEST_CASE("ws257b source: the notice subject reaches the outcome", "[ws257b][source][notices]")
{
    Rig r;
    auto plugin = notice("plugin.loadFailed", NoticeLevel::Error, "No se pudo cargar EQ voz: x. Suena en seco.");
    plugin.nodeId = PluginId{3};
    auto channel = notice("audio.channelRejected", NoticeLevel::Error, "Voz no suena: no se pudo montar en el motor.");
    channel.channelId = ChannelId{2};
    auto both = notice("plugin.nonFinite", NoticeLevel::Warning, "EQ voz entrega muestras NaN o infinitas.");
    both.nodeId = PluginId{4};
    r.sendNotice(plugin);
    r.sendNotice(channel);
    r.sendNotice(both);
    REQUIRE(r.waitFor(
        [&]
        {
            return r.count("plugin.loadFailed") == 1 && r.count("audio.channelRejected") == 1 &&
                   r.count("plugin.nonFinite") == 1;
        }));
    r.run(200ms);
    const auto p = r.find("plugin.loadFailed");
    CHECK(p.plugin == PluginId{3});
    CHECK_FALSE(p.channel.isValid());
    CHECK(p.message == "No se pudo cargar EQ voz: x. Suena en seco.");
    CHECK(p.level == "error");
    const auto c = r.find("audio.channelRejected");
    CHECK(c.channel == ChannelId{2});
    CHECK_FALSE(c.plugin.isValid());
    CHECK(r.find("plugin.nonFinite").plugin == PluginId{4});
}

TEST_CASE("ws257b source: a notice without subject leaves both unassigned", "[ws257b][source][notices]")
{
    Rig r;
    r.sendNotice(notice("plugin.loadFailed", NoticeLevel::Error, "No se pudo cargar pl3: x"));
    r.sendNotice(notice("plugin.stateRejected", NoticeLevel::Warning, "texto"));
    REQUIRE(r.waitFor([&] { return r.count("plugin.loadFailed") == 1 && r.count("plugin.stateRejected") == 1; }));
    for (const auto& o : r.seen())
        if (o.type == "notice")
        {
            CHECK_FALSE(o.plugin.isValid());
            CHECK_FALSE(o.channel.isValid());
        }
}

TEST_CASE("ws257b source: neither the editor nor the patch tracking reacts to a notice", "[ws257b][source][notices]")
{
    Rig r;
    auto n = notice("plugin.nonFinite", NoticeLevel::Warning, "EQ voz entrega muestras NaN o infinitas.");
    n.nodeId = PluginId{3};
    n.channelId = ChannelId{1}; // aunque venga con los dos
    const auto before = r.source.state();
    r.sendNotice(n);
    REQUIRE(r.waitFor([&] { return r.count("plugin.nonFinite") == 1; }));
    r.run(200ms);
    CHECK(r.count("plugin.nonFinite") == 1); // llegó al oyente de resultados, sin quedarse en el camino
    CHECK(r.rejections() == 0);              // no es un rechazo de patch
    CHECK(r.find("plugin.nonFinite").patchSide == 0);
    // El estado de la fuente no cambia: ningún editor, ninguna ranura.
    CHECK(r.source.state().channels.size() == before.channels.size());
    CHECK(r.source.state().connection == ConnectionStatus::Connected);
}
