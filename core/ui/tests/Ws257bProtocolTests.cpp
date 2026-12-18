// WS-257 (b): la fuente del protocolo (ProtocolRackSource) contra un servidor de mentira: el sujeto de un `notice`
// (`nodeId` de un plugin, `channelId` de un canal) llega al `CommandOutcome` (`plugin`, `channel`); sin ellos, sin
// asignar; y ni el seguimiento de editores ni el de patch reaccionan a un `notice`. Sin ventanas, dispositivos ni
// entrada simulada; los puertos son aleatorios y no son los de producción. Nombres de TEST_CASE en ASCII; etiqueta
// [ws257b].

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>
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
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

const char* const kStateWithPlugin = R"({"channelOrder":["ch1"],
    "channels":{"ch1":{"name":"Voz","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,"chain":["pl1"]}},
    "plugins":{"pl1":{"label":"EQ","bypass":false,"missing":false,"listenBypass":false}},
    "snapshotOrder":[],"snapshots":{},"activeSnapshot":null,
    "listen":{"designated":false,"outputs":[],"point":"pfl","levelDb":-10.0,"available":false,"reason":"none",
              "freeOutputs":[3,4]},
    "solo":{"active":[],"routing":"inPlace"},
    "engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":false},
    "session":{"name":"Avisos"}})";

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
        return StateFull{1, stateJson};
    }
    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        result.revision = 1;
        {
            // WS-334 (2b): una orden puede contestar con un error con `args` (hilo del servidor; lo fija el test).
            std::lock_guard lock(failMutex);
            if (failWith)
            {
                result.ok = false;
                result.error = *failWith;
            }
        }
        reply(std::move(result));
    }
    void failEveryCommandWith(ErrorInfo error)
    {
        std::lock_guard lock(failMutex);
        failWith = std::move(error);
    }
    void onDisconnected(const ClientInfo&, bool) override
    {
    }

    const char* stateJson = kState; // WS-334 (2b): el estado que sirve (fijarlo antes de conectar)

private:
    std::mutex failMutex;
    std::optional<ErrorInfo> failWith;
};

struct Rig
{
    explicit Rig(const char* state = kState)
    {
        handler.stateJson = state;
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
        source.setListener(
            [this](const RackChange& change)
            {
                std::lock_guard lock(mutex);
                for (const auto& plugin : change.plugins)
                    if (plugin == PluginId{1})
                        ++pluginChanges;
            });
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
    int pluginChanges = 0; ///< avisos de cambio del plugin 1 (WS-334 2b)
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

// WS-334 (1b): el hilo de red sólo copia `args` (texto JSON) al `CommandOutcome`; no compone. Un aviso sin `args` (un
// motor anterior) llega con `args` vacío.
TEST_CASE("ws334b source: the notice args reach the outcome as text, untouched", "[ws334b][source][notices]")
{
    Rig r;
    auto withArgs = notice("plugin.loadFailed", NoticeLevel::Error, "No se pudo cargar EQ voz: x. Suena en seco.");
    withArgs.nodeId = PluginId{3};
    withArgs.args = R"({"plugin":"EQ voz","cause":{"code":"plugin.duplicate"}})";
    auto without = notice("plugin.nonFinite", NoticeLevel::Warning, "EQ voz entrega muestras NaN o infinitas.");
    without.nodeId = PluginId{4};
    r.sendNotice(withArgs);
    r.sendNotice(without);
    REQUIRE(r.waitFor([&] { return r.count("plugin.loadFailed") == 1 && r.count("plugin.nonFinite") == 1; }));
    r.run(200ms);
    const auto a = r.find("plugin.loadFailed");
    // Sólo se compara como JSON: el códec reescribe el texto con su formato, y la fuente no lo toca.
    CHECK(a.args.find("\"plugin\"") != std::string::npos);
    CHECK(a.args.find("EQ voz") != std::string::npos);
    CHECK(a.args.find("plugin.duplicate") != std::string::npos);
    CHECK(a.message == "No se pudo cargar EQ voz: x. Suena en seco."); // el respaldo sigue intacto
    CHECK(r.find("plugin.nonFinite").args.empty());
}

// WS-334 (2b): el hilo de red sólo copia `error.args` (texto JSON) al `CommandOutcome`; no compone, y `message` (la
// identidad y el respaldo) llega intacto. El error de un módulo (`moduleCode`) no lleva `args`: no hay clave
// `engine.error.<moduleCode>`.
TEST_CASE("ws334e source: the error args reach the outcome as text, untouched; a module error keeps none",
          "[ws334e][source][errors]")
{
    Rig r;
    ErrorInfo core;
    core.code = ErrorCode::RoutingCycle;
    core.message = "La salida a ch2 crear\xC3\xAD"
                   "a un ciclo en el grafo";
    core.args = R"({"channel":"ch2","form":"output"})";
    r.handler.failEveryCommandWith(core);
    REQUIRE(r.source.setMute(ChannelId{1}, true) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return !r.seen().empty(); }));
    const auto a = r.seen().front();
    CHECK(a.result != CommandResult::Ok);
    CHECK(a.errorCode == "routing.cycle");
    CHECK(a.message == core.message); // el respaldo sigue intacto
    CHECK(a.args.find("\"channel\"") != std::string::npos);
    CHECK(a.args.find("ch2") != std::string::npos);
    CHECK(a.args.find("output") != std::string::npos);

    ErrorInfo module;
    module.moduleCode = "license.required";
    module.message = "Esta funci\xC3\xB3n es de la edici\xC3\xB3n Pro";
    module.args = R"({"feature":"x"})";
    r.handler.failEveryCommandWith(module);
    REQUIRE(r.source.setMute(ChannelId{2}, true) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return r.seen().size() >= 2; }));
    const auto b = r.seen()[1];
    CHECK(b.errorCode == "license.required");
    CHECK(b.message == module.message);
    CHECK(b.args.empty());
}

// WS-334 (2b): el rechazo de editor se deduplica por identidad (`errorCode` + `message` + `args`), nunca por el texto
// mostrado: el mismo rechazo repetido no vuelve a avisar; con otro `message` (o otros `args`) sí.
TEST_CASE("ws334e source: a repeated editor refusal is one change and a different one is another",
          "[ws334e][source][errors]")
{
    Rig r(kStateWithPlugin);
    const auto refuse = [&](const std::string& message, const std::string& args)
    {
        ErrorInfo error;
        error.code = ErrorCode::NotFoundNode;
        error.message = message;
        error.args = args;
        r.handler.failEveryCommandWith(error);
        const int before = [&]
        {
            std::lock_guard lock(r.mutex);
            return r.pluginChanges;
        }();
        const auto seenBefore = r.seen().size();
        REQUIRE(r.source.openEditor(PluginId{1}, EditorPlacement{}, EditorFocus{}) == CommandResult::Ok);
        REQUIRE(r.waitFor([&] { return r.seen().size() > seenBefore; }));
        r.run(100ms);
        std::lock_guard lock(r.mutex);
        return r.pluginChanges - before;
    };
    CHECK(refuse("Rechazo A", "") >= 1);                   // la primera vez avisa
    CHECK(refuse("Rechazo A", "") == 0);                   // el mismo rechazo: una sola vez
    CHECK(refuse("Rechazo B", "") >= 1);                   // otro `message`: otra
    CHECK(refuse("Rechazo B", R"({"plugin":"EQ"})") >= 1); // mismos `message`, otros `args`: otra
}

// WS-334 (2a3): los dos literales de la interfaz que quedaban («informe ilegible», «resultado ilegible») salen del
// catálogo de la app con el español de siempre. El servidor de prueba contesta `ok` sin datos, así que ni el informe ni
// la transferencia de cadena se pueden leer.
TEST_CASE("ws334f source: an unreadable report or chain result keeps its Spanish reason", "[ws334f][source][errors]")
{
    Rig r;
    REQUIRE(r.source.saveDiagnostics(std::nullopt) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return !r.source.diagnostics().error.empty(); }));
    CHECK_FALSE(r.source.diagnostics().ok);
    CHECK(r.source.diagnostics().error == "El motor respondi\xC3\xB3 con un informe ilegible");

    REQUIRE(r.source.exportChain(ChannelId{1}, "C:/x/cadena.RfxChain", false) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return !r.source.chainTransfer().error.empty(); }));
    CHECK_FALSE(r.source.chainTransfer().ok);
    CHECK(r.source.chainTransfer().error == "El motor respondi\xC3\xB3 con un resultado ilegible");
}
