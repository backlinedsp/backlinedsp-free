// Tests de WS-211 (b): protocolo de la ganancia de entrada (ADR-0017). `channel.set {inputGainDb}` (de -24 a +12 dB,
// todo o nada), estado publicado (siempre la clave), modo SHOW (es mezcla: no bloquea), punto de medidor `channelIn`
// (con nombre propio en el codec, QA H9) y «sin dato» que no viaja como nivel. Codec, editor de sesion y un motor sin
// audio (procesador nulo). WS-215 retiro la ganancia de salida de la cadena: `chainOutGainDb` ya no se publica ni se
// aplica y `chainOut` (MeterPoint::RetiredChainOutput) se acepta sin datos; los tests que la usaban la quitan o
// comprueban la retirada (el resto, en Ws215Tests.cpp). ASCII en los nombres de TEST_CASE (ctest/Windows).

#include "Ws025Support.h"
#include "backlinedsp/audio/Meters.h"
#include "engine/SessionEditor.h"
#include "engine/ShowMode.h"
#include "graph/CompiledGraph.h"
#include "graph/GainRange.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using json = nlohmann::json;

namespace
{
constexpr float kInf = std::numeric_limits<float>::infinity();
const float kNaN = std::numeric_limits<float>::quiet_NaN();

/// Lo que ninguna orden puede aceptar: fuera de [-24, +12] (el float siguiente a cada tope incluido) y no finito.
std::vector<float> rejectedStageGains()
{
    return {std::nextafter(12.0f, 13.0f),
            std::nextafter(-24.0f, -25.0f),
            12.5f,
            -24.5f,
            18.0f, // WS-229 (b): valían hasta la beta.20
            24.0f,
            30.0f,
            -30.0f,
            1000.0f,
            std::numeric_limits<float>::max(),
            kInf,
            -kInf,
            kNaN};
}

struct Fixture
{
    EditOutcome run(const Command& command)
    {
        return editor.apply(command);
    }

    ChannelModel& channel(std::uint32_t id)
    {
        const auto found = std::find_if(session.channels.begin(), session.channels.end(),
                                        [&](const ChannelModel& c) { return c.id.value == id; });
        REQUIRE(found != session.channels.end());
        return *found;
    }

    std::string snapshotText() const
    {
        return serializeSession(session);
    }

    SessionModel session = routingSession(); // ch1-ch4 de entrada y ch5 bus
    EditionLimits limits;
    SessionEditor editor{session, limits};
};

template <typename T> T parseAs(const std::string& message)
{
    ErrorInfo error;
    const auto parsed = parseClientMessage(message, error);
    INFO(message);
    REQUIRE(parsed.has_value());
    const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
    REQUIRE(envelope != nullptr);
    const auto* command = std::get_if<T>(&envelope->command);
    REQUIRE(command != nullptr);
    return *command;
}

ChannelSet stageSet(std::uint32_t id, std::optional<float> input)
{
    ChannelSet c;
    c.channelId = ChannelId{id};
    c.inputGainDb = input;
    return c;
}

std::string text(float value)
{
    return std::to_string(value);
}
} // namespace

// --- rango ---

TEST_CASE("ws211b stage gain range checks agree with the documented range", "[ws211b][range]")
{
    using namespace graph_detail;
    CHECK(kStageGainMinDb == -24.0f);
    CHECK(kStageGainMaxDb == 12.0f);
    for (const float accepted : {12.0f, -24.0f, 0.0f, 0.1f, -0.1f, 6.0f, -6.0f, 11.999f})
    {
        INFO("aceptado: " << text(accepted));
        CHECK(isAcceptedStageGainDb(accepted));
        CHECK_FALSE(validateStageGainDb(accepted, "inputGainDb").has_value());
    }
    for (const float rejected : rejectedStageGains())
    {
        INFO("rechazado: " << text(rejected));
        CHECK_FALSE(isAcceptedStageGainDb(rejected));
        REQUIRE(validateStageGainDb(rejected, "inputGainDb").has_value());
    }
    CHECK_FALSE(validateStageGainDb(std::nullopt, "inputGainDb").has_value()); // no viene: nada que validar
}

// --- codec ---

TEST_CASE("ws211b codec: channel.set carries the stage gains both ways", "[ws211b][codec]")
{
    ChannelSet original = stageSet(3, 6.0f);
    original.gainDb = -2.0f;
    original.mute = false;
    const auto text = serialize(ClientMessage{CommandEnvelope{7, original}});
    const auto data = json::parse(text).at("data");
    CHECK(data.at("inputGainDb") == 6.0);
    CHECK_FALSE(data.contains("chainOutGainDb")); // WS-215
    const auto parsed = parseAs<ChannelSet>(text);
    REQUIRE(parsed.inputGainDb.has_value());
    CHECK(*parsed.inputGainDb == 6.0f);
    CHECK(*parsed.gainDb == -2.0f);
    CHECK_FALSE(parsed.retiredChainOutGainDb);

    // Una orden sin la clave no la trae (sigue siendo opcional).
    const auto plain = parseAs<ChannelSet>(R"({"type":"channel.set","id":1,"data":{"channelId":"ch1","gainDb":-3}})");
    CHECK_FALSE(plain.inputGainDb.has_value());
    CHECK_FALSE(plain.retiredChainOutGainDb);

    // Un valor que no es un numero no llega a ser un comando.
    ErrorInfo error;
    CHECK_FALSE(
        parseClientMessage(R"({"type":"channel.set","id":2,"data":{"channelId":"ch1","inputGainDb":"alto"}})", error)
            .has_value());
    CHECK(error.code == ErrorCode::ProtocolBadMessage);
}

TEST_CASE("ws211b codec: numbers too big for a float become infinite and the editor rejects them", "[ws211b][codec]")
{
    for (const char* key : {"inputGainDb"}) // WS-215: `chainOutGainDb` ya no se lee (Ws215Tests.cpp)
        for (const char* number : {"1e39", "-1e39", "1e300"})
        {
            const auto message = std::string(R"({"type":"channel.set","id":3,"data":{"channelId":"ch1",")") + key +
                                 R"(":)" + number + "}}";
            const auto c = parseAs<ChannelSet>(message);
            const float value = *c.inputGainDb;
            CHECK(std::isinf(value));
            Fixture f;
            const auto before = f.snapshotText();
            const auto outcome = f.run(c);
            REQUIRE(outcome.error.has_value());
            CHECK(outcome.error->code == ErrorCode::ProtocolBadMessage);
            CHECK(f.snapshotText() == before);
        }
}

TEST_CASE("ws211b codec: stage meter points have their own names (QA H9)", "[ws211b][codec][meters]")
{
    MetersSubscribe subscribe;
    subscribe.points = {MeterPoint::PhysicalInput, MeterPoint::ChannelInput, MeterPoint::RetiredChainOutput};
    const auto text = serialize(ClientMessage{CommandEnvelope{4, subscribe}});
    const auto points = json::parse(text).at("data").at("points");
    REQUIRE(points.size() == 3);
    CHECK(points[0] == "in");
    CHECK(points[1] == "channelIn"); // no cae en "in"
    CHECK(points[2] == "chainOut");
    const auto parsed = parseAs<MetersSubscribe>(text);
    REQUIRE(parsed.points.size() == 3);
    CHECK(parsed.points[1] == MeterPoint::ChannelInput);
    CHECK(parsed.points[2] == MeterPoint::RetiredChainOutput); // WS-215: se sigue aceptando

    // El alias del punto de etapa del grafo es el enumerador publico (valor 4); el 5 queda para `chainOut` retirado,
    // que ya no es un punto de etapa (no enciende la medicion).
    CHECK(kMeterPointChannelInput == MeterPoint::ChannelInput);
    CHECK(static_cast<int>(MeterPoint::ChannelInput) == 4);
    CHECK(static_cast<int>(MeterPoint::RetiredChainOutput) == 5);
    CHECK(isStageMeterPoint(MeterPoint::ChannelInput));
    CHECK_FALSE(isStageMeterPoint(MeterPoint::RetiredChainOutput));
    CHECK_FALSE(isStageMeterPoint(MeterPoint::ChannelPost));

    ErrorInfo error;
    CHECK_FALSE(
        parseClientMessage(R"({"type":"meters.subscribe","id":5,"data":{"points":["nada"]}})", error).has_value());
    CHECK(error.code == ErrorCode::ProtocolBadMessage);
}

TEST_CASE("ws211b codec: meters frame carries channelsIn and drops no-data readings", "[ws211b][codec][meters]")
{
    MetersFrame frame;
    frame.seq = 9;
    frame.readings.push_back({{MeterPoint::ChannelPost, 1, 0}, 0.5f, 0.25f});
    frame.readings.push_back({{MeterPoint::ChannelInput, 1, 0}, 0.25f, 0.125f});
    frame.readings.push_back({{MeterPoint::ChannelInput, 1, 1}, 0.5f, 0.25f});
    // WS-215: el motor ya no produce `chainOut`; si una lectura lo llevara, no viaja.
    frame.readings.push_back({{MeterPoint::RetiredChainOutput, 1, 0}, 1.0f, 0.5f});
    // Canal 2: sin dato (medicion apagada o sin primer bloque): no aparece, no es un 0 ni un nivel.
    frame.readings.push_back({{MeterPoint::ChannelInput, 2, 0}, kMeterNoData, kMeterNoData});

    const auto text = serialize(ServerMessage{frame});
    const auto data = json::parse(text).at("data");
    REQUIRE(data.contains("channelsIn"));
    CHECK_FALSE(data.contains("chainsOut"));
    CHECK(data.at("channelsIn").at("ch1").size() == 2);
    CHECK(data.at("channelsIn").at("ch1")[0] == json::array({0.25, 0.125}));
    CHECK_FALSE(data.at("channelsIn").contains("ch2"));
    // kMeterNoData no sale nunca por el cable: sobre el JSON ya parseado, todo carril de etapa es un par [pico, rms] >=
    // 0
    for (const char* key : {"channelsIn"})
        for (const auto& [id, lanes] : data.at(key).items())
            for (const auto& lane : lanes)
            {
                INFO(key << " " << id);
                REQUIRE(lane.is_array());
                REQUIRE(lane.size() == 2);
                CHECK(lane[0].get<double>() >= 0.0);
                CHECK(lane[1].get<double>() >= 0.0);
            }

    ErrorInfo error;
    const auto parsed = parseServerMessage(text, error);
    REQUIRE(parsed.has_value());
    const auto* back = std::get_if<MetersFrame>(&*parsed);
    REQUIRE(back != nullptr);
    std::size_t stage = 0;
    for (const auto& reading : back->readings)
        if (isStageMeterPoint(reading.key.point))
        {
            ++stage;
            CHECK(hasMeterData(reading));
            CHECK(reading.key.owner == 1);
        }
    CHECK(stage == 2);
    CHECK(std::none_of(back->readings.begin(), back->readings.end(),
                       [](const MeterReading& r) { return r.key.point == MeterPoint::RetiredChainOutput; }));

    // Un cuadro sin lecturas de etapa es idéntico al de antes: ni las claves vacías.
    MetersFrame classic;
    classic.seq = 1;
    classic.readings.push_back({{MeterPoint::ChannelPost, 1, 0}, 0.5f, 0.25f});
    classic.readings.push_back({{MeterPoint::ChannelInput, 3, 0}, kMeterNoData, kMeterNoData});
    const auto classicData = json::parse(serialize(ServerMessage{classic})).at("data");
    CHECK_FALSE(classicData.contains("channelsIn"));
    CHECK_FALSE(classicData.contains("chainsOut"));
}

// --- editor de sesion ---

TEST_CASE("ws211b channel.set applies the stage gains alone and combined with gainDb and mute", "[ws211b][editor]")
{
    Fixture f;
    CHECK(f.channel(2).inputGainDb == 0.0f);

    REQUIRE(f.run(stageSet(2, 6.0f)).ok());
    CHECK(f.channel(2).inputGainDb == 6.0f);
    CHECK(f.channel(2).gainDb == 0.0f); // el fader no cambia

    ChannelSet all = stageSet(2, -24.0f); // el extremo vale
    all.gainDb = -3.0f;
    all.mute = true;
    REQUIRE(f.run(all).ok());
    CHECK(f.channel(2).inputGainDb == -24.0f);
    CHECK(f.channel(2).gainDb == -3.0f);
    CHECK(f.channel(2).mute);

    REQUIRE(f.run(stageSet(2, 12.0f)).ok()); // el otro extremo
    CHECK(f.channel(2).inputGainDb == 12.0f);
    REQUIRE(f.run(stageSet(2, 0.0f)).ok()); // 0 dB = neutro
    CHECK(f.channel(2).inputGainDb == 0.0f);

    // Tambien en un bus.
    REQUIRE(f.run(stageSet(5, 3.5f)).ok());
    CHECK(f.channel(5).inputGainDb == 3.5f);

    // Un canal que no existe sigue dando notFound.channel.
    const auto missing = f.run(stageSet(99, 1.0f));
    REQUIRE(missing.error.has_value());
    CHECK(missing.error->code == ErrorCode::NotFoundChannel);
}

TEST_CASE("ws211b channel.set rejects out of range or not finite stage gains and changes nothing", "[ws211b][editor]")
{
    Fixture f;
    for (const float bad : rejectedStageGains())
    {
        // La orden entera se rechaza (todo o nada): ni mute, ni nombre, ni fader cambian.
        ChannelSet c = stageSet(2, bad);
        c.gainDb = -3.0f;
        c.mute = true;
        c.name = "Cambiado";
        INFO("inputGainDb = " << text(bad));
        const auto before = f.snapshotText();
        const auto outcome = f.run(c);
        REQUIRE(outcome.error.has_value());
        CHECK(outcome.error->code == ErrorCode::ProtocolBadMessage);
        CHECK(outcome.error->message.find("inputGainDb") == 0);
        if (std::isfinite(bad))
            CHECK(outcome.error->message.find("de -24 a +12 dB") != std::string::npos);
        else
            CHECK(outcome.error->message.find("finito") != std::string::npos);
        CHECK(f.snapshotText() == before);
    }
    CHECK(f.channel(2).inputGainDb == 0.0f);
}

TEST_CASE("ws211b the out of range message names the field, the range and the received value", "[ws211b][editor]")
{
    Fixture f;
    const auto outcome = f.run(stageSet(1, 30.0f));
    REQUIRE(outcome.error.has_value());
    CHECK(outcome.error->message == "inputGainDb fuera de rango: de -24 a +12 dB (llegó 30)");
    const auto second = f.run(stageSet(1, -24.5f));
    REQUIRE(second.error.has_value());
    CHECK(second.error->message == "inputGainDb fuera de rango: de -24 a +12 dB (llegó -24.5)");
    const auto nan = f.run(stageSet(1, kNaN));
    REQUIRE(nan.error.has_value());
    CHECK(nan.error->message == "inputGainDb debe ser un número finito");
}

// --- modo SHOW ---

TEST_CASE("ws211b SHOW does not lock the stage gains but still locks in and out", "[ws211b][show]")
{
    // P2: es mezcla, como el fader.
    CHECK_FALSE(isLockedByShowMode(stageSet(1, 6.0f)));
    ChannelSet mixed = stageSet(1, 3.0f);
    mixed.gainDb = -2.0f;
    mixed.mute = true;
    CHECK_FALSE(isLockedByShowMode(mixed));
    ChannelSet retired = stageSet(1, std::nullopt); // WS-215: la clave retirada tampoco bloquea (se ignora)
    retired.retiredChainOutGainDb = true;
    CHECK_FALSE(isLockedByShowMode(retired));

    // `in`/`out` (routing) siguen bloqueados aunque vayan con la ganancia.
    ChannelSet withIn = stageSet(1, 3.0f);
    withIn.in = std::vector<int>{3};
    CHECK(isLockedByShowMode(withIn));
    ChannelSet withOut = stageSet(1, 3.0f);
    withOut.out = std::vector<int>{3};
    CHECK(isLockedByShowMode(withOut));

    // Los medidores nunca se bloquean.
    MetersSubscribe subscribe;
    subscribe.points = {MeterPoint::ChannelInput, MeterPoint::RetiredChainOutput};
    CHECK_FALSE(isLockedByShowMode(subscribe));
}

// --- motor (procesador nulo) ---

TEST_CASE("ws211b engine: state always carries both gains, deltas follow and errors change nothing", "[ws211b][engine]")
{
    // WS-215: «both» era la de entrada y la de salida de la cadena; queda la de entrada y la otra ya no se publica.
    TestEngine e(routingSession());
    auto state = e.state();
    for (const auto* channel : {"ch1", "ch2", "ch3", "ch4", "ch5"})
    {
        INFO(channel);
        REQUIRE(state["channels"][channel].contains("inputGainDb"));
        CHECK_FALSE(state["channels"][channel].contains("chainOutGainDb"));
        CHECK(state["channels"][channel]["inputGainDb"] == 0.0);
    }

    std::vector<ServerMessage> seen;
    ChannelSet set = stageSet(1, 6.0f);
    set.gainDb = -4.0f;
    const auto result = e.call(set, &seen);
    REQUIRE(result.ok);
    const auto findDelta = [&]() -> const Delta*
    {
        for (const auto& message : seen)
            if (const auto* d = std::get_if<Delta>(&message); d && findOp(*d, "/channels/ch1/inputGainDb"))
                return d;
        return nullptr;
    };
    for (int attempt = 0; attempt < 10 && findDelta() == nullptr; ++attempt) // el delta puede llegar tras el result
        if (const auto message = e.client.receive(std::chrono::milliseconds(300)))
            seen.push_back(*message);
    const Delta* delta = findDelta();
    REQUIRE(delta != nullptr);
    CHECK(json::parse(findOp(*delta, "/channels/ch1/inputGainDb")->value) == 6.0);
    CHECK(findOp(*delta, "/channels/ch1/chainOutGainDb") == nullptr);
    REQUIRE(findOp(*delta, "/channels/ch1/gainDb") != nullptr);
    CHECK(delta->cause->requestId == result.requestId);

    state = e.state();
    CHECK(state["channels"]["ch1"]["inputGainDb"] == 6.0);
    CHECK(state["channels"]["ch1"]["gainDb"] == -4.0);
    CHECK(state["channels"]["ch2"]["inputGainDb"] == 0.0); // los demas canales no cambian

    // Fuera de rango: error claro y el estado queda igual (con la orden combinada entera).
    ChannelSet bad = stageSet(1, 30.0f);
    bad.gainDb = 0.0f;
    const auto rejected = e.call(bad);
    CHECK_FALSE(rejected.ok);
    CHECK(errorCodeOf(rejected) == "protocol.badMessage");
    REQUIRE(rejected.error.has_value());
    CHECK(rejected.error->message.find("de -24 a +12 dB") != std::string::npos);
    const auto after = e.state();
    CHECK(after["channels"]["ch1"]["inputGainDb"] == 6.0);
    CHECK(after["channels"]["ch1"]["gainDb"] == -4.0);
}

TEST_CASE("ws211b engine: SHOW accepts the gains and still blocks in and out", "[ws211b][engine][show]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(ShowSet{true}).ok);
    CHECK(e.state()["engine"]["showLocked"] == true);

    const auto accepted = e.call(stageSet(1, 12.0f));
    CHECK(accepted.ok);
    auto state = e.state();
    CHECK(state["channels"]["ch1"]["inputGainDb"] == 12.0);

    ChannelSet withIn = stageSet(1, 1.0f);
    withIn.in = std::vector<int>{3};
    const auto locked = e.call(withIn);
    CHECK_FALSE(locked.ok);
    CHECK(errorCodeOf(locked) == "show.locked");
    state = e.state();
    CHECK(state["channels"]["ch1"]["inputGainDb"] == 12.0); // el bloqueo no dejo pasar la ganancia de la orden
    REQUIRE(e.call(ShowSet{false}).ok);
}

TEST_CASE("ws211b engine: the gains survive save then load and the state is the same", "[ws211b][engine][session]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(stageSet(1, 6.0f)).ok);
    REQUIRE(e.call(stageSet(5, -2.5f)).ok);
    const auto before = e.state();

    const auto file = e.dataDir.path / "ganancias.wstage";
    REQUIRE(e.call(SessionSave{file.generic_string()}).ok);
    // Cambia los valores para que la carga tenga algo que restaurar.
    REQUIRE(e.call(stageSet(1, 0.0f)).ok);
    REQUIRE(e.call(stageSet(5, 0.0f)).ok);
    REQUIRE(e.call(SessionLoad{file.generic_string()}).ok);

    const auto after = e.state();
    for (const auto* channel : {"ch1", "ch5"})
    {
        INFO(channel);
        CHECK(after["channels"][channel]["inputGainDb"] == before["channels"][channel]["inputGainDb"]);
    }
    CHECK(after["channels"]["ch1"]["inputGainDb"] == 6.0);
    CHECK(after["channels"]["ch5"]["inputGainDb"] == -2.5);
    CHECK(after["channels"]["ch2"]["inputGainDb"] == 0.0);
}

// --- snapshots: P1 (no forman parte del cue) ---

TEST_CASE("ws211b engine: snapshots neither save nor recall the stage gains", "[ws211b][engine][snapshot]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(stageSet(1, 6.0f)).ok);
    const auto saved = e.call(SnapshotSave{"Con ganancias"});
    REQUIRE(saved.ok);
    REQUIRE(e.call(stageSet(1, 12.0f)).ok);
    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok); // el cue del fixture
    const auto state = e.state();
    CHECK(state["channels"]["ch1"]["inputGainDb"] == 12.0); // el recall no la toca
    for (const auto& [id, snapshot] : state["snapshots"].items())
    {
        INFO(id);
        for (const auto& [channel, values] : snapshot["channels"].items())
        {
            INFO(channel);
            CHECK_FALSE(values.contains("inputGainDb"));
            CHECK_FALSE(values.contains("chainOutGainDb"));
        }
    }
}

// --- servidor: suscripcion a los medidores de etapa (b-CA4) ---

namespace
{
constexpr const char* kStageToken = "tok-ws211b-0123456789";

class StubHandler : public CommandHandler
{
public:
    std::variant<Welcome, ErrorInfo> onHello(const ClientInfo&, const Hello&) override
    {
        Welcome welcome;
        welcome.engineVersion = "test";
        welcome.product = "Stub";
        welcome.instanceId = "stub-instance";
        welcome.limits = kReferenceLimits;
        return welcome;
    }
    Pong makePong(std::uint64_t seq) override
    {
        return Pong{seq, 1, 0};
    }
    StateFull makeStateFull() override
    {
        return StateFull{1, R"({})"};
    }
    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        reply(std::move(result));
    }
    void onDisconnected(const ClientInfo&, bool) override
    {
    }
};

/// Servidor real con un manejador de mentira y un hilo que hace de main (bombea `pump()`). Los tests leen
/// `stageMetersRequested()` y mandan `sendMeters()` tras recibir el `result` de cada orden: el servidor ya no escribe
/// la suscripcion en ese momento.
struct ServerFixture
{
    ServerFixture()
    {
        ServerConfig config;
        config.firstPort = testing::testPort();
        config.lastPort = static_cast<std::uint16_t>(config.firstPort + 4);
        config.localToken = kStageToken;
        config.instanceId = "stub-instance";
        config.engineVersion = "test";
        const auto started = server.start(config, handler);
        REQUIRE(started.ok);
        port = started.port;
        pumper = std::make_unique<testing::PumpThread>([this] { server.pump(); });
    }

    ~ServerFixture()
    {
        pumper.reset();
        server.stop();
    }

    EngineClient::Options options() const
    {
        EngineClient::Options o;
        o.port = port;
        o.token = kStageToken;
        return o;
    }

    /// Espera a que `condition()` sea cierta (sin bombear: lo hace el hilo); devuelve su ultimo valor.
    template <typename Condition> bool waitUntil(Condition condition, std::chrono::milliseconds limit)
    {
        const auto deadline = std::chrono::steady_clock::now() + limit;
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (condition())
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return condition();
    }

    /// Manda el comando y espera su `result` (el servidor ya ha tratado la orden).
    void send(EngineClient& client, const Command& command)
    {
        const auto id = client.sendCommand(command);
        const auto result = client.waitForResult(id);
        REQUIRE(result.has_value());
        REQUIRE(result->ok);
    }

    StubHandler handler;
    ProtocolServerImpl server;
    std::unique_ptr<testing::PumpThread> pumper;
    std::uint16_t port = 0;
};

MetersFrame mixedFrame()
{
    MetersFrame frame;
    frame.seq = 1;
    frame.readings.push_back({{MeterPoint::ChannelPost, 1, 0}, 0.5f, 0.25f});
    frame.readings.push_back({{MeterPoint::ChannelInput, 1, 0}, 0.25f, 0.125f});
    // WS-215: el motor ya no produce `chainOut`; aquí sólo para comprobar que no viaja aunque alguien lo pida.
    frame.readings.push_back({{MeterPoint::RetiredChainOutput, 1, 0}, 0.75f, 0.5f});
    return frame;
}

/// Siguiente cuadro de medidores que llega al cliente (bombeando el servidor), o nullopt.
std::optional<MetersFrame> nextFrame(ServerFixture& f, EngineClient& client)
{
    std::optional<MetersFrame> frame;
    f.waitUntil(
        [&]
        {
            while (const auto message = client.receive(std::chrono::milliseconds(0)))
                if (const auto* meters = std::get_if<MetersFrame>(&*message))
                    frame = *meters;
            return frame.has_value();
        },
        std::chrono::seconds(3));
    return frame;
}

bool hasPoint(const MetersFrame& frame, MeterPoint point)
{
    return std::any_of(frame.readings.begin(), frame.readings.end(),
                       [&](const MeterReading& r) { return r.key.point == point; });
}
} // namespace

TEST_CASE("ws211b server: stage meters are requested only while a client asks for them by name",
          "[ws211b][server][meters]")
{
    ServerFixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    CHECK_FALSE(f.server.stageMetersRequested()); // nadie suscrito

    f.send(client, MetersSubscribe{}); // sin `points`: los cuatro clasicos, no los de etapa
    CHECK_FALSE(f.server.stageMetersRequested());

    MetersSubscribe classic;
    classic.points = {MeterPoint::ChannelPost, MeterPoint::PluginOutput};
    f.send(client, classic);
    CHECK_FALSE(f.server.stageMetersRequested());

    MetersSubscribe retired; // WS-215: `chainOut` se acepta pero ya no es un punto de etapa: no enciende la medicion
    retired.points = {MeterPoint::ChannelPost, MeterPoint::RetiredChainOutput};
    f.send(client, retired);
    CHECK_FALSE(f.server.stageMetersRequested());

    MetersSubscribe stage;
    stage.points = {MeterPoint::ChannelPost, MeterPoint::ChannelInput};
    f.send(client, stage);
    CHECK(f.server.stageMetersRequested());

    f.send(client, MetersUnsubscribe{}); // darse de baja las apaga
    CHECK_FALSE(f.server.stageMetersRequested());

    f.send(client, stage);
    CHECK(f.server.stageMetersRequested());
    client.close(); // y cerrar la conexion tambien
    CHECK(f.waitUntil([&] { return !f.server.stageMetersRequested(); }, std::chrono::seconds(3)));
}

TEST_CASE("ws211b server: a subscription without stage points receives exactly what it did before",
          "[ws211b][server][meters]")
{
    ServerFixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    f.send(client, MetersSubscribe{}); // vacio = los cuatro clasicos

    f.server.sendMeters(mixedFrame());
    const auto frame = nextFrame(f, client);
    REQUIRE(frame.has_value());
    CHECK(hasPoint(*frame, MeterPoint::ChannelPost));
    CHECK_FALSE(hasPoint(*frame, MeterPoint::ChannelInput));
    CHECK_FALSE(hasPoint(*frame, MeterPoint::RetiredChainOutput));

    MetersSubscribe classic; // con points explicitos sin etapa: igual
    classic.points = {MeterPoint::ChannelPost};
    f.send(client, classic);
    f.server.sendMeters(mixedFrame());
    const auto again = nextFrame(f, client);
    REQUIRE(again.has_value());
    CHECK_FALSE(hasPoint(*again, MeterPoint::ChannelInput));
    CHECK_FALSE(hasPoint(*again, MeterPoint::RetiredChainOutput));
}

TEST_CASE("ws211b server: channelIn arrives in channelsIn when requested and chainOut never does",
          "[ws211b][server][meters]")
{
    // WS-215: pedir `chainOut` se acepta y no da datos (aunque una lectura lo llevara, no viaja).
    ServerFixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    MetersSubscribe stage;
    stage.points = {MeterPoint::ChannelInput, MeterPoint::RetiredChainOutput};
    f.send(client, stage);

    auto frame = mixedFrame();
    frame.readings.push_back({{MeterPoint::ChannelInput, 2, 0}, kMeterNoData, kMeterNoData}); // sin dato: no viaja
    f.server.sendMeters(frame);
    const auto received = nextFrame(f, client);
    REQUIRE(received.has_value());
    CHECK_FALSE(hasPoint(*received, MeterPoint::ChannelPost)); // no lo pidio
    std::size_t input = 0;
    std::size_t output = 0;
    for (const auto& reading : received->readings)
    {
        CHECK(hasMeterData(reading));
        if (reading.key.point == MeterPoint::ChannelInput)
        {
            ++input;
            CHECK(reading.key.owner == 1);
            CHECK(reading.peak == 0.25f);
            CHECK(reading.rms == 0.125f);
        }
        else if (reading.key.point == MeterPoint::RetiredChainOutput)
            ++output;
    }
    CHECK(input == 1);
    CHECK(output == 0);
}

// --- QA: 1e400, null, carriles sin dato, dos clientes, cliente mudo ---

TEST_CASE("ws211b a number beyond a double and null are handled as documented (QA H1, H4)", "[ws211b][codec]")
{
    // 1e400 no cabe ni en un double: el lector JSON lo rechaza (protocol.badMessage) y el estado no cambia.
    for (const char* key : {"inputGainDb", "chainOutGainDb"})
        for (const char* number : {"1e400", "-1e400"})
        {
            const auto message = std::string(R"({"type":"channel.set","id":3,"data":{"channelId":"ch1",")") + key +
                                 R"(":)" + number + "}}";
            INFO(message);
            ErrorInfo error;
            const auto parsed = parseClientMessage(message, error);
            Fixture f;
            const auto before = f.snapshotText();
            // El lector JSON lo rechaza: no llega a ser una orden (en la red, un mensaje `error` con badMessage).
            CHECK_FALSE(parsed.has_value());
            CHECK(error.code == ErrorCode::ProtocolBadMessage);
            CHECK(f.snapshotText() == before);
        }

    // null = campo ausente (como en gainDb y el resto): la orden vale y no cambia nada.
    const auto nulls = parseAs<ChannelSet>(
        R"({"type":"channel.set","id":4,"data":{"channelId":"ch1","inputGainDb":null,"chainOutGainDb":null}})");
    CHECK_FALSE(nulls.inputGainDb.has_value());
    CHECK_FALSE(nulls.retiredChainOutGainDb); // WS-215: null cuenta como ausente: ni siquiera avisa
    Fixture f;
    const auto before = f.snapshotText();
    CHECK(f.run(nulls).ok());
    CHECK(f.snapshotText() == before);
}

TEST_CASE("ws211b codec: a lane without data removes its channel instead of travelling as zero (QA H6)",
          "[ws211b][codec][meters]")
{
    MetersFrame frame;
    frame.seq = 1;
    // ch1: carril 0 con dato y carril 1 sin dato; ch2: carril 0 sin dato y carril 1 con dato; ch3 completo.
    frame.readings.push_back({{MeterPoint::ChannelInput, 1, 0}, 0.5f, 0.25f});
    frame.readings.push_back({{MeterPoint::ChannelInput, 1, 1}, kMeterNoData, kMeterNoData});
    frame.readings.push_back({{MeterPoint::ChannelInput, 2, 1}, 0.5f, 0.25f});
    frame.readings.push_back({{MeterPoint::ChannelInput, 2, 0}, kMeterNoData, kMeterNoData});
    frame.readings.push_back({{MeterPoint::RetiredChainOutput, 2, 1}, 0.5f, 0.25f}); // WS-215: nunca viaja
    frame.readings.push_back({{MeterPoint::ChannelInput, 3, 0}, 0.5f, 0.25f});
    frame.readings.push_back({{MeterPoint::ChannelInput, 3, 1}, 0.5f, 0.25f});
    const auto text = serialize(ServerMessage{frame});
    const auto data = json::parse(text).at("data");
    REQUIRE(data.contains("channelsIn"));
    CHECK_FALSE(data.at("channelsIn").contains("ch1"));
    CHECK_FALSE(data.at("channelsIn").contains("ch2"));
    REQUIRE(data.at("channelsIn").contains("ch3"));
    CHECK(data.at("channelsIn").at("ch3").size() == 2);
    CHECK_FALSE(data.contains("chainsOut")); // WS-215: ya no sale nunca
    CHECK(text.find("null") == std::string::npos);
}

TEST_CASE("ws211b server: two clients, only one asks for stage meters, and the measurement follows who is left",
          "[ws211b][server][meters]")
{
    ServerFixture f;
    EngineClient first;
    EngineClient second;
    REQUIRE(first.connect(f.options()));
    REQUIRE(second.connect(f.options()));
    MetersSubscribe stage;
    stage.points = {MeterPoint::ChannelPost, MeterPoint::ChannelInput, MeterPoint::RetiredChainOutput};
    f.send(first, stage);
    f.send(second, MetersSubscribe{}); // clasica
    CHECK(f.server.stageMetersRequested());

    f.server.sendMeters(mixedFrame());
    const auto a = nextFrame(f, first);
    const auto b = nextFrame(f, second);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    CHECK(hasPoint(*a, MeterPoint::ChannelInput));
    CHECK_FALSE(hasPoint(*b, MeterPoint::ChannelInput)); // el que no los pide no los recibe
    CHECK_FALSE(hasPoint(*b, MeterPoint::RetiredChainOutput));
    CHECK(hasPoint(*b, MeterPoint::ChannelPost));

    // El segundo (que no los pide) se va primero: sigue encendida por el primero.
    second.close();
    f.waitUntil([&] { return f.server.clients().size() == 1; }, std::chrono::seconds(3));
    CHECK(f.server.stageMetersRequested());

    // Se va el primero: se apaga.
    first.close();
    CHECK(f.waitUntil([&] { return !f.server.stageMetersRequested(); }, std::chrono::seconds(3)));
}

TEST_CASE("ws211b server: both ask, and the one that asks goes away first", "[ws211b][server][meters]")
{
    ServerFixture f;
    EngineClient first;
    EngineClient second;
    REQUIRE(first.connect(f.options()));
    REQUIRE(second.connect(f.options()));
    MetersSubscribe stage;
    stage.points = {MeterPoint::ChannelInput};
    f.send(first, stage);
    f.send(second, stage);
    first.close();
    f.waitUntil([&] { return f.server.clients().size() == 1; }, std::chrono::seconds(3));
    CHECK(f.server.stageMetersRequested()); // el segundo sigue pidiendolos
    f.send(second, MetersUnsubscribe{});
    CHECK_FALSE(f.server.stageMetersRequested());
}

TEST_CASE("ws211b server: stage to classic and back in the same client", "[ws211b][server][meters]")
{
    ServerFixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    MetersSubscribe stage;
    stage.points = {MeterPoint::ChannelPost, MeterPoint::ChannelInput, MeterPoint::RetiredChainOutput};
    f.send(client, stage);
    CHECK(f.server.stageMetersRequested());
    f.server.sendMeters(mixedFrame());
    const auto withStage = nextFrame(f, client);
    REQUIRE(withStage.has_value());
    CHECK(hasPoint(*withStage, MeterPoint::ChannelInput));
    CHECK_FALSE(hasPoint(*withStage, MeterPoint::RetiredChainOutput)); // WS-215

    MetersSubscribe classic;
    classic.points = {MeterPoint::ChannelPost};
    f.send(client, classic); // etapa -> clasica: se apaga y deja de recibirlos
    CHECK_FALSE(f.server.stageMetersRequested());
    while (client.receive(std::chrono::milliseconds(50))) // vacia lo que ya estuviera en cola
    {
    }
    f.server.sendMeters(mixedFrame());
    const auto last = nextFrame(f, client);
    REQUIRE(last.has_value());
    CHECK_FALSE(hasPoint(*last, MeterPoint::ChannelInput));
    CHECK_FALSE(hasPoint(*last, MeterPoint::RetiredChainOutput));

    f.send(client, MetersSubscribe{}); // vacia: clasica tambien
    CHECK_FALSE(f.server.stageMetersRequested());
    f.send(client, stage); // y de nuevo etapa
    CHECK(f.server.stageMetersRequested());
}

TEST_CASE("ws211b server: a client that pinged once and then goes silent is dropped and the measurement stops (QA H3)",
          "[ws211b][server][meters]")
{
    // El servidor ya tiene latido (ADR-0003 b): quien envio un ping y calla kMissedPingsBeforeDrop intervalos se da por
    // caido. Este cliente de mentira manda un ping, se suscribe a los medidores de etapa y deja de responder (no
    // cierra).
    ServerFixture f;
    EngineClient client;
    REQUIRE(client.connect(f.options()));
    MetersSubscribe stage;
    stage.points = {MeterPoint::ChannelInput};
    f.send(client, stage);
    client.send(ClientMessage{Ping{1}});
    REQUIRE(f.waitUntil([&] { return f.server.stageMetersRequested(); }, std::chrono::seconds(1)));
    // Sin mas latidos ni cierre: tras ~kMissedPingsBeforeDrop * kPingIntervalMs (1 s) la conexion cae.
    CHECK(f.waitUntil([&] { return !f.server.stageMetersRequested(); }, std::chrono::seconds(5)));
}

// --- N3: indices de etapa del plan ---

TEST_CASE("ws211b plan validation: stage gain indices point inside the table", "[ws211b][graph]")
{
    CompiledGraph graph;
    graph.steps.resize(3);
    graph.stageControls.resize(2, nullptr);
    CHECK(stageIndicesValid(graph)); // todos kNoIndex
    graph.steps[0].stageGain = 0;
    graph.steps[1].stageGain = 1;
    CHECK(stageIndicesValid(graph));
    graph.steps[2].stageGain = 2; // uno por encima de la tabla
    CHECK_FALSE(stageIndicesValid(graph));
    graph.steps[2].stageGain = graph_detail::kNoIndex;
    CHECK(stageIndicesValid(graph));
}

TEST_CASE("ws211b plan validation: the Release path clears invalid stage indices (QA H7)", "[ws211b][graph]")
{
    // clearInvalidStageIndices es lo que bind() ejecuta en Release (el assert no existe): no depende de el.
    CompiledGraph graph;
    graph.steps.resize(4);
    graph.stageControls.resize(2, nullptr);
    graph.steps[0].stageGain = 0;
    graph.steps[1].stageGain = 1;
    graph.steps[2].stageGain = 2; // uno por encima de la tabla
    graph.steps[3].stageGain = graph_detail::kNoIndex - 1;
    REQUIRE_FALSE(stageIndicesValid(graph));
    CHECK(clearInvalidStageIndices(graph) == 2);
    CHECK(graph.steps[0].stageGain == 0); // los validos no se tocan
    CHECK(graph.steps[1].stageGain == 1);
    CHECK(graph.steps[2].stageGain == graph_detail::kNoIndex);
    CHECK(graph.steps[3].stageGain == graph_detail::kNoIndex);
    CHECK(stageIndicesValid(graph));
    CHECK(clearInvalidStageIndices(graph) == 0);
}
