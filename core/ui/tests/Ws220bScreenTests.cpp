// WS-220 (b): la pantalla de plugin sobre ProtocolRackSource y un servidor de mentira que graba `plugin.listenBypass` y
// `channel.listenInput`. Con el botón pulsado, una conexión caída (o cambiada) suelta la escucha local de las dos
// pulsaciones («Escuchar sin plugin» y «Escuchar entrada»): botón y chip apagados, renovación parada, y NO se reanuda
// sola al reconectar (el motor ya la caducó a los 2 s); el usuario tiene que volver a pulsar. Sin ventanas,
// dispositivos ni entrada simulada (el botón se pulsa por su API). Nombres de TEST_CASE sólo ASCII; etiqueta [ws220b].

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <mutex>
#include <random>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

constexpr const char* kToken = "tok-ws220b-screen-0123456789";

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

constexpr const char* kState = R"({"channelOrder":["ch1"],
    "channels":{"ch1":{"name":"A","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,
                       "chain":["pl1","pl2"],"inputGainDb":0.0,"listenInput":false}},
    "plugins":{"pl1":{"label":"EQ","bypass":false,"missing":false,"listenBypass":false},
               "pl2":{"label":"Comp","bypass":false,"missing":false,"listenBypass":false}},
    "snapshotOrder":[],"snapshots":{},"activeSnapshot":null,
    "engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":false},
    "session":{"name":"Escucha"}})";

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
        if (const auto* listen = std::get_if<PluginListenBypass>(&envelope.command))
        {
            (listen->on ? pluginTrue : pluginFalse)++;
            if (listen->on)
                result.data = R"({"leaseMs":2000})";
        }
        if (const auto* listen = std::get_if<ChannelListenInput>(&envelope.command))
        {
            (listen->on ? inputTrue : inputFalse)++;
            if (listen->on)
                result.data = R"({"leaseMs":2000})";
        }
        if (std::holds_alternative<PluginBypass>(envelope.command))
            bypassOrders++;
        if (std::holds_alternative<AudioListDevices>(envelope.command))
            result.data = R"({"backends":[]})";
        reply(std::move(result));
    }
    void onDisconnected(const ClientInfo&, bool) override
    {
    }
    std::atomic<int> pluginTrue{0}, pluginFalse{0}, inputTrue{0}, inputFalse{0}, bypassOrders{0};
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
        REQUIRE(waitFor([&] { return connected(); }));
        screen = std::make_unique<PluginScreen>(source);
        screen->setStyle(Theme(ThemeMode::Dark), Density::Normal);
        screen->setSize(1366, 768);
        screen->setForegroundRequests(false);
        screen->setDisplayOverride(0);
        screen->setAutoOpenAllowed(false);
        source.setListener([this](const RackChange&) { screen->refresh(); });
        screen->setVisible(true); // sin ventana: sólo la marca de visibilidad que mira el temporizador
        screen->showPlugin(PluginId{1});
        screen->refresh();
    }
    ~Rig()
    {
        screen.reset();
        source.disconnect();
        pumper.reset();
    }
    bool connected() const
    {
        return source.hasState() && source.state().connection == ConnectionStatus::Connected;
    }
    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 8000ms)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                       juce::MessageManager::getInstance()->runDispatchLoopUntil(2); // el temporizador de renovación
                   },
                   timeout)
            .ok;
    }
    void reconnect()
    {
        source.connect("127.0.0.1", started.port, kToken);
        REQUIRE(waitFor([&] { return connected(); }));
        screen->refresh();
    }
    /// Centinela: una pulsación y una suelta válidas sobre pl2 (no mantenido por la pantalla). Las órdenes viajan por
    /// una sola conexión y en orden: cuando el servidor ve la suelta, cualquier orden anterior ya llegó.
    void sentinel()
    {
        const int before = handler.pluginFalse;
        REQUIRE(waitFor([&] { return source.setPluginListen(PluginId{2}, true) == CommandResult::Ok; }));
        REQUIRE(source.setPluginListen(PluginId{2}, false) == CommandResult::Ok);
        REQUIRE(waitFor([&] { return handler.pluginFalse == before + 1; }));
    }

    Handler handler;
    ProtocolRackSource source;
    ProtocolServerImpl server;
    ServerStartResult started;
    std::unique_ptr<PumpThread> pumper;
    std::unique_ptr<PluginScreen> screen;
    double clock = 0.0;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws220b screen: a lost connection releases both listens and does not resume them",
                 "[ws220b][screen][reconnect]")
{
    Rig r;
    auto& s = *r.screen;
    REQUIRE(s.state().listenBypassKnown);
    REQUIRE(s.inputStrip().listenShown());
    REQUIRE(s.listenPress());
    s.inputStrip().listenButton().press();
    REQUIRE(r.waitFor([&] { return r.handler.pluginTrue == 1 && r.handler.inputTrue == 1; }));
    CHECK(s.listening());

    r.source.disconnect(); // la conexión cae con las dos pulsaciones
    REQUIRE(r.waitFor([&] { return !s.listening() && !s.listenButton().held(); })); // la pantalla suelta la local
    REQUIRE(r.waitFor([&] { return !s.inputStrip().listenButton().held(); }));
    CHECK_FALSE(s.listenButton().active());
    CHECK_FALSE(s.bypassChip().isVisible());

    r.reconnect(); // vuelve: no se reanuda nada solo
    r.sentinel();
    CHECK_FALSE(s.listening());
    CHECK_FALSE(s.listenButton().held());
    CHECK_FALSE(s.inputStrip().listenButton().held());
    CHECK(r.handler.pluginTrue == 1 + 1); // la pulsación de antes + el centinela, ninguna renovación
    CHECK(r.handler.inputTrue == 1);
    CHECK(r.handler.bypassOrders == 0);
    CHECK_FALSE(s.bypassChip().isVisible());
    CHECK_FALSE(s.listenButton().active());

    // el usuario vuelve a pulsar y todo funciona
    REQUIRE(s.listenPress());
    REQUIRE(r.waitFor([&] { return r.handler.pluginTrue == 3; }));
    CHECK(s.listening());
    s.listenRelease();
    // dos sueltas en total: la del centinela y la de esta pulsación (la de la caída no salió: no había conexión)
    REQUIRE(r.waitFor([&] { return r.handler.pluginFalse == 2; }));
}

TEST_CASE_METHOD(JuceFixture, "ws220b screen: a connection that dropped and came back between two ticks is not resumed",
                 "[ws220b][screen][reconnect]")
{
    Rig r;
    auto& s = *r.screen;
    REQUIRE(s.listenPress());
    s.inputStrip().listenButton().press();
    REQUIRE(r.waitFor([&] { return r.handler.pluginTrue == 1 && r.handler.inputTrue == 1; }));
    r.reconnect(); // otra conexión (otro cliente para el motor): las retenciones anteriores ya no son nuestras
    REQUIRE(r.waitFor([&] { return !s.listening() && !s.inputStrip().listenButton().held(); }));
    r.sentinel();
    CHECK(r.handler.pluginTrue == 2); // la de antes + el centinela: ninguna renovación en la conexión nueva
    CHECK(r.handler.inputTrue == 1);
    CHECK_FALSE(s.bypassChip().isVisible());
}
