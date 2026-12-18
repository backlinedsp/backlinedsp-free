// WS-211 (c): ganancia de entrada vista desde la fuente del protocolo (ProtocolRackSource) y la proyección del estado,
// sobre un servidor de mentira que graba las órdenes y los `meters.subscribe` (el motor sin audio no emite medidores de
// etapa). WS-215 retiró la ganancia de salida de la cadena: un motor de la beta.17 o la beta.18 que aún publica
// `chainOutGainDb` se trata igual (la clave se ignora) y `chainOut` nunca se lee. Cubre: las celdas sólo salen si el
// motor publica la clave, `channel.set` con `inputGainDb` (una orden, satura, NoChange), los medidores de etapa pedidos
// por nombre sólo mientras una vista los pide y dados de baja al soltarlos (se cuentan suscripciones y bajas), y «sin
// dato» (canal ausente del cuadro) sin dibujar nunca un 0. Sin ventanas, dispositivos ni entrada simulada. ASCII en los
// nombres de los casos.

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "backlinedsp/ui/rack/StateProjection.h"
#include "graph/GainRange.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_approx.hpp>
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
constexpr const char* kToken = "tok-ws211c-0123456789";

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

/// ch1 como lo publica el motor actual (sólo `inputGainDb`), el bus ch3 como un motor de la beta.17 o la beta.18 (las
/// dos claves: `chainOutGainDb` se ignora, WS-215) y ch2 como un motor anterior a WS-211 (sin ninguna).
constexpr const char* kState = R"({"channelOrder":["ch1","ch2","ch3"],
    "channels":{"ch1":{"name":"A","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,"chain":[],
                       "inputGainDb":0.0},
                "ch2":{"name":"B","kind":"input","in":[2],"out":[2],"gainDb":0.0,"mute":false,"chain":[]},
                "ch3":{"name":"Bus","kind":"bus","busWidth":2,"in":[],"out":[1,2],"gainDb":0.0,"mute":false,"chain":[],
                       "inputGainDb":-2.5,"chainOutGainDb":4.0}},
    "plugins":{},"snapshotOrder":[],"snapshots":{},"activeSnapshot":null,
    "engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":false},
    "session":{"name":"Etapas"}})";

/// Servidor de mentira: contesta bien a todo y graba los `channel.set`.
class StageHandler : public CommandHandler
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
        if (const auto* set = std::get_if<ChannelSet>(&envelope.command))
        {
            std::lock_guard lock(mutex);
            sets.push_back(*set);
        }
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        result.revision = 1;
        if (std::holds_alternative<AudioListDevices>(envelope.command))
            result.data = R"({"backends":[]})";
        reply(std::move(result));
    }
    void onDisconnected(const ClientInfo&, bool) override
    {
    }
    std::vector<ChannelSet> recorded()
    {
        std::lock_guard lock(mutex);
        return sets;
    }

private:
    std::mutex mutex;
    std::vector<ChannelSet> sets;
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
                std::lock_guard lock(frameMutex);
                if (std::chrono::steady_clock::now() - last > 10ms)
                {
                    last = std::chrono::steady_clock::now();
                    ++frame.seq;
                    server.sendMeters(frame); // desde el hilo que hace de main, como el motor
                }
            });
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

    const ChannelView& channel(std::uint32_t id) const
    {
        for (const auto& c : source.state().channels)
            if (c.id.value == id)
                return c;
        FAIL("canal inexistente");
        return source.state().channels.front();
    }

    /// Las lecturas que el servidor de mentira manda a 100 Hz (desde el hilo que hace de main).
    void setReadings(std::vector<MeterReading> readings)
    {
        std::lock_guard lock(frameMutex);
        frame.readings = std::move(readings);
    }

    StageHandler handler;
    ProtocolServerImpl server;
    ServerStartResult started;
    MetersFrame frame;
    std::mutex frameMutex;
    std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    std::unique_ptr<PumpThread> pumper;
    ProtocolRackSource source;
    double clock = 0.0;
};

MeterReading reading(MeterPoint point, std::uint32_t owner, float peak, float rms, std::uint16_t lane = 0)
{
    return {{point, owner, lane}, peak, rms};
}
} // namespace

TEST_CASE("ws211c projection: the cells appear only for channels whose document carries the input key",
          "[ws211c][projection]")
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{1, kState}));
    const auto p = mirror.project(kReferenceLimits);
    REQUIRE(p.session.channels.size() == 3);
    CHECK(p.session.channels[2].inputGainDb == Catch::Approx(-2.5f));
    CHECK(p.session.channels[2].unknown.empty()); // WS-215: `chainOutGainDb` del motor viejo no llega al modelo
    const auto rack = projectRackState(p, {});
    REQUIRE(rack.channels.size() == 3);
    CHECK(rack.channels[0].stageGainsKnown);       // WS-215: basta `inputGainDb`
    CHECK_FALSE(rack.channels[1].stageGainsKnown); // un motor anterior: sin claves, sin celdas
    CHECK(rack.channels[2].stageGainsKnown);       // un motor de la beta.17: la de salida se ignora
    CHECK(rack.channels[2].inputGainDb == Catch::Approx(-2.5f));
    CHECK(rack.channels[1].inputGainDb == 0.0f);
}

TEST_CASE("ws211c source: setInputGainDb sends one channel.set, saturates and says no change", "[ws211c][source]")
{
    Rig r;
    REQUIRE(r.source.setInputGainDb(ChannelId{1}, 6.0f) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return r.handler.recorded().size() == 1; }));
    auto sets = r.handler.recorded();
    REQUIRE(sets[0].inputGainDb.has_value());
    CHECK(*sets[0].inputGainDb == 6.0f);
    CHECK_FALSE(sets[0].retiredChainOutGainDb); // WS-215: la interfaz nunca la manda
    CHECK_FALSE(sets[0].gainDb.has_value());    // el fader no viaja

    // Satura al rango antes de salir (la orden nunca lleva un valor que el motor rechazaría)
    REQUIRE(r.source.setInputGainDb(ChannelId{1}, 40.0f) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return r.handler.recorded().size() == 2; }));
    CHECK(*r.handler.recorded()[1].inputGainDb == 12.0f);
    // Un valor igual al publicado no es una orden
    CHECK(r.source.setInputGainDb(ChannelId{1}, 0.0f) == CommandResult::NoChange);
    CHECK(r.source.setInputGainDb(ChannelId{3}, -2.5f) == CommandResult::NoChange); // el bus publica -2,5
    CHECK(r.source.setInputGainDb(ChannelId{3}, 5.0f) == CommandResult::Ok);
    CHECK(r.source.setInputGainDb(ChannelId{99}, 1.0f) == CommandResult::NotFound);
    // Un motor sin la clave (ch2): no hay orden que mandar
    CHECK(r.source.setInputGainDb(ChannelId{2}, 1.0f) == CommandResult::Unsupported);
    std::this_thread::sleep_for(100ms);
    CHECK(r.handler.recorded().size() == 3); // sólo la del bus se sumó
    for (const auto& set : r.handler.recorded())
        CHECK_FALSE(set.retiredChainOutGainDb);
}

TEST_CASE("ws211c source: the stage meters are requested by name only while a view asks, and released after",
          "[ws211c][source][meters]")
{
    Rig r;
    CHECK_FALSE(r.server.stageMetersRequested()); // al conectar sólo los cuatro puntos clásicos
    CHECK_FALSE(r.source.stageMetersWanted());
    CHECK(r.source.stageMeterSubscriptions() == 0);

    r.source.setStageMetersWanted(true);
    r.source.setStageMetersWanted(true); // idempotente: una sola suscripción
    CHECK(r.source.stageMeterSubscriptions() == 1);
    REQUIRE(r.waitFor([&] { return r.server.stageMetersRequested(); }));
    r.source.setStageMetersWanted(false);
    r.source.setStageMetersWanted(false);
    CHECK(r.source.stageMeterReleases() == 1);
    REQUIRE(r.waitFor([&] { return !r.server.stageMetersRequested(); }));

    // Otra vez: se cuentan aparte y el servidor vuelve a medir
    r.source.setStageMetersWanted(true);
    CHECK(r.source.stageMeterSubscriptions() == 2);
    REQUIRE(r.waitFor([&] { return r.server.stageMetersRequested(); }));
    r.source.setStageMetersWanted(false);
    CHECK(r.source.stageMeterReleases() == 2);
    REQUIRE(r.waitFor([&] { return !r.server.stageMetersRequested(); }));
}

TEST_CASE("ws211c source: the input is read after its gain, a bus has one, and a channel missing from the frame is "
          "no data",
          "[ws211c][source][meters]")
{
    Rig r;
    r.setReadings({
        reading(MeterPoint::PhysicalInput, 1, 0.5f, 0.25f),
        reading(MeterPoint::PhysicalInput, 2, 0.5f, 0.25f),
        reading(MeterPoint::ChannelPost, 1, 0.25f, 0.1f),
        reading(MeterPoint::ChannelInput, 1, 1.0f, 0.5f),       // tras +6 dB: el doble de la entrada física
        reading(MeterPoint::RetiredChainOutput, 1, 0.5f, 0.2f), // WS-215: retirado; aunque llegara, se ignora
        reading(MeterPoint::ChannelInput, 3, 0.25f, 0.1f),      // el bus
    });
    // Sin pedirlos el servidor ni los manda: la fuente sigue con las entradas físicas
    REQUIRE(r.waitFor([&] { return r.source.meters(ChannelId{1}).out.peakDb > kMinDb + 1.0f; }));
    auto m = r.source.meters(ChannelId{1});
    CHECK_FALSE(m.inAfterGain);
    CHECK(m.in.peakDb == Catch::Approx(-6.02f).margin(0.1)); // la entrada física 1

    r.source.setStageMetersWanted(true);
    REQUIRE(r.waitFor([&] { return r.source.meters(ChannelId{1}).inAfterGain; }));
    m = r.source.meters(ChannelId{1});
    CHECK(m.inAfterGain);
    // WS-214: sólo se pide `channelIn` (WS-215: `chainOut` ya no existe)
    CHECK(m.in.peakDb == Catch::Approx(0.0f).margin(0.6)); // el doble: 1.0 = 0 dBFS (con la caída de un update)
    // Canal 2: está en el cuadro físico pero no en los de etapa: sin dato, con la entrada del patch
    const auto m2 = r.source.meters(ChannelId{2});
    CHECK_FALSE(m2.inAfterGain);
    // Un bus sin entradas físicas tiene ahora medidor de entrada
    const auto m3 = r.source.meters(ChannelId{3});
    CHECK(m3.inAfterGain);
    CHECK(m3.in.peakDb == Catch::Approx(-12.04f).margin(0.6));

    // Se sueltan: vuelven a «sin dato»
    r.source.setStageMetersWanted(false);
    REQUIRE(r.waitFor([&] { return !r.source.meters(ChannelId{1}).inAfterGain; }));
    CHECK_FALSE(r.source.meters(ChannelId{3}).inAfterGain);
}

TEST_CASE("ws211c source: a reading flagged as no data in the frame is never drawn as silence",
          "[ws211c][source][meters]")
{
    Rig r;
    r.setReadings({
        reading(MeterPoint::ChannelPost, 1, 0.25f, 0.1f),
        reading(MeterPoint::ChannelInput, 1, kMeterNoData, kMeterNoData),
        reading(MeterPoint::RetiredChainOutput, 1, kMeterNoData, kMeterNoData),
    });
    r.source.setStageMetersWanted(true);
    REQUIRE(r.waitFor([&] { return r.source.meters(ChannelId{1}).out.peakDb > kMinDb + 1.0f; }));
    const auto m = r.source.meters(ChannelId{1});
    CHECK_FALSE(m.inAfterGain);
}

TEST_CASE("ws229b mirror: the interface range of the input gain equals the engine range", "[ws229][ws211c][range]")
{
    // La interfaz no incluye core/src/graph/GainRange.h: su `kStageMinDb/kStageMaxDb` (MeterScale.h) es un espejo y
    // este test falla si los dos valores divergen (WS-229 b: el tope paso de +24 a +12 en los dos sitios).
    CHECK(ui::kStageMinDb == graph_detail::kStageGainMinDb);
    CHECK(ui::kStageMaxDb == graph_detail::kStageGainMaxDb);
}
