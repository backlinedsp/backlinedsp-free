// Tests de WS-188: tope de las ganancias de host. Ninguna orden del protocolo que lleva `gainDb` (channel.set,
// send.add, send.set, channel.addBus.sendFrom) acepta un valor por encima del maximo del fader y de los envios (+6 dB)
// ni uno no finito: responde protocol.badMessage y la sesion queda intacta. Lo que ya estaba guardado (canales, envios
// y valores de snapshot) carga saturado con un aviso session.gainOutOfRange, tambien en la sesion de arranque del
// motor. Rango, codec, editor de sesion, lectura de sesiones y un motor sin audio (procesador nulo). ASCII en los
// nombres de TEST_CASE (ctest/Windows).

#include "Ws025Support.h"
#include "engine/SessionEditor.h"
#include "graph/GainRange.h"
#include "graph/HostControls.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using json = nlohmann::json;
using Catch::Approx;

namespace
{
constexpr float kInf = std::numeric_limits<float>::infinity();
constexpr float kFloatMax = std::numeric_limits<float>::max();
const float kNaN = std::numeric_limits<float>::quiet_NaN();

/// Valores que ninguna orden puede aceptar: por encima de +6 dB (el primero, el float siguiente a 6) y no finitos.
std::vector<float> rejectedGains()
{
    return {std::nextafter(6.0f, 7.0f), 6.01f, 12.0f, 1000.0f, kFloatMax, kInf, -kInf, kNaN};
}

/// Texto del valor para INFO (NaN e inf incluidos).
std::string text(float value)
{
    return std::to_string(value);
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

    /// La sesion entera serializada: "estado sin cambios" = mismo texto.
    std::string snapshotText() const
    {
        return serializeSession(session);
    }

    SessionModel session = routingSession(); // ch1-ch4 de entrada (fixture v1) y ch5 bus
    EditionLimits limits;
    SessionEditor editor{session, limits};
};

/// Comprueba que la orden falla con protocol.badMessage, que el mensaje explica por que y que la sesion no cambia.
void expectRejected(Fixture& f, const Command& command, float gainDb)
{
    INFO("gainDb = " << text(gainDb));
    const auto before = f.snapshotText();
    const auto outcome = f.run(command);
    REQUIRE(outcome.error.has_value());
    CHECK(outcome.error->code == ErrorCode::ProtocolBadMessage);
    if (std::isfinite(gainDb))
        CHECK(outcome.error->message.find("el máximo es +6 dB") != std::string::npos);
    else
        CHECK(outcome.error->message.find("finito") != std::string::npos);
    CHECK(f.snapshotText() == before);
}

SendAdd sendTo(std::uint32_t from, std::uint32_t bus)
{
    SendAdd c;
    c.channelId = ChannelId{from};
    c.toBus = ChannelId{bus};
    return c;
}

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

/// El mensaje no pasa el codec: devuelve el codigo de error.
ErrorCode parseFails(const std::string& message)
{
    ErrorInfo error;
    const auto parsed = parseClientMessage(message, error);
    INFO(message);
    REQUIRE_FALSE(parsed.has_value());
    return error.code;
}

/// Sesion guardada a mano con ganancias absurdas en canales, envios y snapshots (y valores validos que no se tocan).
/// 1e300 cabe en un double (el JSON lo lee) pero no en un float.
const char* const kAbsurdSession = R"({
  "format": "backlinedsp.session", "schemaVersion": 1, "id": "ws188-test", "name": "WS-188",
  "channels": [
    {"id": "ch1", "name": "Voz", "color": "#E0A030", "in": [1], "out": [1], "gainDb": 1000, "mute": false, "chain": [],
     "sends": [{"id": "nd4", "to": "ch3", "pre": false, "gainDb": 1e30, "mute": false}]},
    {"id": "ch2", "name": "Guitarra", "color": "#30A0E0", "in": [2], "out": [2], "gainDb": 6, "mute": false, "chain": []},
    {"id": "ch3", "name": "Reverb", "color": "#A060E0", "kind": "bus", "busWidth": 1, "out": [3], "gainDb": -80,
     "mute": false, "chain": []},
    {"id": "ch4", "name": "Teclado", "color": "#60C060", "in": [4], "out": [4], "gainDb": 1e300, "mute": false, "chain": []}
  ],
  "plugins": [],
  "snapshots": [
    {"id": "sn1", "name": "Cue absurdo",
     "channels": {"ch1": {"gainDb": 1000, "mute": false}, "ch2": {"gainDb": -1e39, "mute": false},
                  "ch3": {"gainDb": -80, "mute": false}, "ch4": {"gainDb": 5.5, "mute": true}},
     "plugins": {}, "sends": {"nd4": {"gainDb": 7, "mute": false}}}
  ],
  "nextId": {"ch": 5, "pl": 1, "sn": 2, "nd": 5}
})";

std::vector<SessionIssue> gainIssues(const SessionParseResult& result)
{
    std::vector<SessionIssue> out;
    for (const auto& issue : result.issues)
        if (issue.code == "session.gainOutOfRange")
            out.push_back(issue);
    return out;
}

const SessionIssue* issueAt(const std::vector<SessionIssue>& issues, const std::string& pointer)
{
    const auto it =
        std::find_if(issues.begin(), issues.end(), [&](const SessionIssue& i) { return i.pointer == pointer; });
    return it == issues.end() ? nullptr : &*it;
}
} // namespace

// --- rango ---

TEST_CASE("ws188 gain range: the maximum is the interface fader top and the checks agree", "[ws188][range]")
{
    using namespace graph_detail;
    CHECK(kMaxGainDb == 6.0f);      // ui::kMaxDb (fader y envios de la interfaz) y max = 6 del VFader del remoto
    CHECK(kSilentGainDb == -60.0f); // WS-186: por abajo no hay tope, -60 o menos es silencio

    for (const float accepted : {6.0f, 5.99f, 0.0f, -12.0f, -60.0f, -80.0f, -1.0e6f, -kFloatMax})
    {
        INFO("aceptado: " << text(accepted));
        CHECK(isAcceptedGainDb(accepted));
    }
    for (const float rejected : rejectedGains())
    {
        INFO("rechazado: " << text(rejected));
        CHECK_FALSE(isAcceptedGainDb(rejected));
    }

    // Saturacion de lo guardado (double del JSON): lo que el editor aceptaria no se toca ni se avisa.
    const auto keeps = [](double saved, float expected)
    {
        const auto gain = saturateGainDb(saved);
        INFO("guardado " << saved);
        CHECK_FALSE(gain.saturated);
        CHECK(gain.value == expected);
    };
    keeps(6.0, 6.0f);
    keeps(6.00000001, 6.0f); // en float es 6: el editor tambien lo aceptaria
    keeps(-3.5, -3.5f);
    keeps(-80.0, -80.0f);
    keeps(-1.0e30, -1.0e30f);
    const auto saturates = [](double saved, float expected)
    {
        const auto gain = saturateGainDb(saved);
        INFO("guardado " << saved);
        CHECK(gain.saturated);
        CHECK(gain.value == expected);
    };
    saturates(6.001, 6.0f);
    saturates(1000.0, 6.0f);
    saturates(1.0e30, 6.0f);
    saturates(1.0e300, 6.0f);
    saturates(std::numeric_limits<double>::infinity(), 6.0f);
    saturates(-1.0e39, -60.0f); // no cabe en un float: silencio, como ya sonaba
    saturates(-std::numeric_limits<double>::infinity(), -60.0f);
    saturates(std::numeric_limits<double>::quiet_NaN(), -60.0f);
}

TEST_CASE("ws188 linearGain saturates at the maximum and never returns inf or NaN", "[ws188][range]")
{
    using graph_detail::linearGain;
    const float top = linearGain(6.0f, false);
    CHECK(top == Approx(1.9952623f).epsilon(1e-6)); // 10^(6/20)
    for (const float absurd : {std::nextafter(6.0f, 7.0f), 6.5f, 1000.0f, 1.0e30f, kFloatMax, kInf})
    {
        INFO("gainDb = " << text(absurd));
        CHECK(linearGain(absurd, false) == top); // la misma palabra de control que +6 dB, bit a bit
        CHECK(linearGain(absurd, true) == 0.0f); // el mute sigue mandando
    }
    // Antes de WS-188: 10^(1000/20) = 1e50 no cabe en un float (llegaba al audio como infinito).
    CHECK(std::pow(10.0, 1000.0 / 20.0) > static_cast<double>(kFloatMax));
    CHECK(linearGain(5.9f, false) < top); // por debajo del tope la ley no cambia
    CHECK(linearGain(kNaN, false) == 0.0f);
    CHECK(linearGain(-kInf, false) == 0.0f);
}

// --- codec ---

TEST_CASE("ws188 codec: numbers too big for a float become infinite instead of overflowing", "[ws188][codec]")
{
    for (const bool channelSet : {true, false})
    {
        INFO("orden " << (channelSet ? "channel.set" : "send.set"));
        const auto gain = [channelSet](const std::string& number)
        {
            std::optional<float> parsed;
            if (channelSet)
                parsed = parseAs<ChannelSet>(R"({"type":"channel.set","id":1,"data":{"channelId":"ch1","gainDb":)" +
                                             number + "}}")
                             .gainDb;
            else
                parsed =
                    parseAs<SendSet>(R"({"type":"send.set","id":2,"data":{"channelId":"ch1","nodeId":"nd7","gainDb":)" +
                                     number + "}}")
                        .gainDb;
            REQUIRE(parsed.has_value());
            return *parsed;
        };
        CHECK(gain("1000") == 1000.0f); // finito: pasa el codec y lo rechaza el editor
        CHECK(gain("6") == 6.0f);
        CHECK(gain("-80") == -80.0f);
        CHECK(gain("1e39") == kInf); // cabe en un double, no en un float: +inf, que el editor rechaza
        CHECK(gain("1e300") == kInf);
        CHECK(gain("-1e39") == -kInf);
    }
    // Lo que no cabe ni en un double no llega a ser un comando: el lector JSON lo rechaza (out_of_range.406).
    CHECK(parseFails(R"({"type":"channel.set","id":4,"data":{"channelId":"ch1","gainDb":1e400}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"send.set","id":5,"data":{"channelId":"ch1","nodeId":"nd7","gainDb":-1e400}})") ==
          ErrorCode::ProtocolBadMessage);
    // send.add y sendFrom (WS-161) siguen igual: el codec rechaza los no finitos y |gainDb| > 1e6; el resto, el editor.
    const auto add =
        parseAs<SendAdd>(R"({"type":"send.add","id":3,"data":{"channelId":"ch1","to":{"bus":"ch5"},"gainDb":1000}})");
    REQUIRE(add.gainDb.has_value());
    CHECK(*add.gainDb == 1000.0f);
}

// --- editor de sesion: cada orden ---

TEST_CASE("ws188 channel.set rejects gains above the maximum or not finite and changes nothing", "[ws188][editor]")
{
    Fixture f;
    for (const float bad : rejectedGains())
    {
        ChannelSet c;
        c.channelId = ChannelId{2};
        c.gainDb = bad;
        c.mute = true; // la orden entera se rechaza: tampoco cambian mute ni nombre
        c.name = "Cambiado";
        expectRejected(f, c, bad);
    }
    CHECK(f.channel(2).gainDb == 0.0f);

    // El maximo y lo de abajo (sin tope: -60 o menos es silencio) siguen valiendo.
    for (const float good : {6.0f, -1000.0f, -60.0f, -3.0f})
    {
        ChannelSet c;
        c.channelId = ChannelId{2};
        c.gainDb = good;
        INFO("gainDb = " << good);
        REQUIRE(f.run(c).ok());
        CHECK(f.channel(2).gainDb == good);
    }
}

TEST_CASE("ws188 send.add rejects gains above the maximum or not finite and creates nothing", "[ws188][editor]")
{
    Fixture f;
    const auto nextNode = f.session.nextId.nd;
    for (const float bad : rejectedGains())
    {
        auto c = sendTo(1, 5);
        c.gainDb = bad;
        c.mute = true;
        expectRejected(f, c, bad); // ni envio ni id gastado (la sesion entera es la misma)
    }
    CHECK(f.channel(1).sends.empty());
    CHECK(f.session.nextId.nd == nextNode);

    auto top = sendTo(1, 5);
    top.gainDb = 6.0f;
    REQUIRE(f.run(top).ok());
    REQUIRE(f.channel(1).sends.size() == 1);
    CHECK(f.channel(1).sends[0].gainDb == 6.0f);
}

TEST_CASE("ws188 send.set rejects gains above the maximum or not finite and changes nothing", "[ws188][editor]")
{
    Fixture f;
    auto add = sendTo(1, 5);
    add.gainDb = -12.0f;
    REQUIRE(f.run(add).ok());
    const auto node = f.channel(1).sends.at(0).id;

    ChannelModel second; // otro bus, para combinar el nivel con un destino nuevo
    second.id = ChannelId{f.session.nextId.ch++};
    second.name = "Bus 2";
    second.color = "#A060E0";
    second.kind = ChannelKind::Bus;
    second.busWidth = 2;
    second.out = {7, 8};
    f.session.channels.push_back(second);

    for (const float bad : rejectedGains())
    {
        SendSet level;
        level.channelId = ChannelId{1};
        level.nodeId = node;
        level.gainDb = bad;
        level.mute = true;
        expectRejected(f, level, bad);

        SendSet retarget = level; // con `pre` y destino nuevo: todo o nada
        retarget.pre = true;
        retarget.toBus = second.id;
        expectRejected(f, retarget, bad);
    }
    CHECK(f.channel(1).sends[0].gainDb == -12.0f);
    CHECK(f.channel(1).sends[0].toBus == ChannelId{5});
    CHECK_FALSE(f.channel(1).sends[0].pre);

    SendSet top;
    top.channelId = ChannelId{1};
    top.nodeId = node;
    top.gainDb = 6.0f;
    REQUIRE(f.run(top).ok());
    CHECK(f.channel(1).sends[0].gainDb == 6.0f);
}

TEST_CASE("ws188 channel.addBus with sendFrom rejects the gain and creates no bus", "[ws188][editor]")
{
    Fixture f;
    const auto channels = f.session.channels.size();
    const auto nextId = f.session.nextId;
    for (const float bad : rejectedGains())
    {
        for (const bool withPlugin : {false, true})
        {
            ChannelAddBus c;
            c.name = "Reverb";
            c.width = 2;
            c.out = {1, 2};
            if (withPlugin)
            {
                PluginRef ref;
                ref.format = PluginFormatId::Vst3;
                ref.uid = "0F1E2D3C4B5A69788796A5B4C3D2E1F0";
                ref.name = "Reverb plate";
                c.plugin = ref;
            }
            BusSendFrom send;
            send.channelId = ChannelId{1};
            send.gainDb = bad;
            c.sendFrom = send;
            INFO("con plugin: " << withPlugin);
            expectRejected(f, c, bad); // ni bus, ni plugin, ni envio, ni ids gastados
        }
    }
    CHECK(f.session.channels.size() == channels);
    CHECK(f.session.nextId.ch == nextId.ch);
    CHECK(f.session.nextId.pl == nextId.pl);
    CHECK(f.session.nextId.nd == nextId.nd);
}

TEST_CASE("ws188 the protocol path rejects +1000 dB and numbers too big for a float from the wire",
          "[ws188][codec][editor]")
{
    Fixture f;
    const auto before = f.snapshotText();
    for (const char* number : {"1000", "6.5", "1e39", "-1e39", "1e300"})
    {
        INFO(number);
        const auto c = parseAs<ChannelSet>(
            std::string(R"({"type":"channel.set","id":9,"data":{"channelId":"ch1","gainDb":)") + number + "}}");
        const auto outcome = f.run(c);
        REQUIRE(outcome.error.has_value());
        CHECK(outcome.error->code == ErrorCode::ProtocolBadMessage);
    }
    CHECK(f.snapshotText() == before);
}

TEST_CASE("ws188 a session with a number the JSON reader cannot hold is rejected cleanly instead of throwing",
          "[ws188][session]")
{
    // Antes de WS-188 json::parse lanzaba out_of_range.406 ("number overflow") y salía de parseSession: un session.load
    // de ese archivo tumbaba el motor. Ahora es un error de carga más (la sesión no se abre, el motor sigue).
    std::string text = kAbsurdSession;
    const std::string huge = R"("gainDb": 1e300)";
    const auto at = text.find(huge);
    REQUIRE(at != std::string::npos);
    text.replace(at, huge.size(), R"("gainDb": 1e400)");
    SessionParseResult result;
    CHECK_NOTHROW(result = parseSession(text));
    CHECK_FALSE(result.session.has_value());
    REQUIRE_FALSE(result.issues.empty());
    CHECK(result.issues.front().severity == IssueSeverity::Error);
    CHECK(result.issues.front().code == "session.invalidJson");
    CHECK(result.issues.front().message.find("1e400") != std::string::npos);
}

// --- sesiones y snapshots guardados ---

TEST_CASE("ws188 session load saturates absurd gains in channels, sends and snapshots with a warning",
          "[ws188][session]")
{
    const auto result = parseSession(kAbsurdSession);
    REQUIRE(result.session.has_value()); // no se rechaza la sesion
    const auto& s = *result.session;
    REQUIRE(s.channels.size() == 4);
    CHECK(s.channels[0].gainDb == 6.0f);          // 1000 -> +6
    REQUIRE(s.channels[0].sends.size() == 1);     // el envio se conserva
    CHECK(s.channels[0].sends[0].gainDb == 6.0f); // 1e30 -> +6
    CHECK(s.channels[1].gainDb == 6.0f);          // +6 ya valia: sin aviso
    CHECK(s.channels[2].gainDb == -80.0f);        // por abajo no hay tope
    CHECK(s.channels[3].gainDb == 6.0f);          // 1e300 (cabe en un double, no en un float) -> +6
    REQUIRE(s.snapshots.size() == 1);
    const auto& cue = s.snapshots[0];
    REQUIRE(cue.channels.size() == 4);
    const auto saved = [&](std::uint32_t id)
    {
        const auto it = std::find_if(cue.channels.begin(), cue.channels.end(),
                                     [&](const SnapshotChannel& c) { return c.channel == ChannelId{id}; });
        REQUIRE(it != cue.channels.end());
        return it->gainDb;
    };
    CHECK(saved(1) == 6.0f);   // 1000 -> +6
    CHECK(saved(2) == -60.0f); // -1e39 no cabe en un float: silencio
    CHECK(saved(3) == -80.0f);
    CHECK(saved(4) == 5.5f);
    REQUIRE(cue.sends.size() == 1);
    CHECK(cue.sends[0].gainDb == 6.0f); // 7 -> +6

    const auto issues = gainIssues(result);
    CHECK(issues.size() == 6);                    // ch1, nd4 y ch4; en sn1: ch1, ch2 y nd4
    CHECK(issues.size() == result.issues.size()); // ningún otro aviso
    for (const auto& issue : issues)
    {
        INFO(issue.pointer << ": " << issue.message);
        CHECK(issue.severity == IssueSeverity::Warning);
        // WS-232: los textos van en lenguaje llano. Como antes (`máximo +6 dB`), cada aviso exige el suyo: el único
        // valor que no es un número válido (cue sn1, canal ch2) dice «silencio»; todos los demás, el máximo permitido.
        if (issue.pointer == "/snapshots/0/channels/ch2/gainDb")
            CHECK(issue.message.find("como silencio (\xE2\x88\x92"
                                     "60,0 dB)") != std::string::npos);
        else
            CHECK(issue.message.find("máximo permitido (+6,0 dB)") != std::string::npos);
    }
    const auto* fader = issueAt(issues, "/channels/0/gainDb");
    REQUIRE(fader != nullptr);
    // WS-232: antes «El canal ch1 guarda gainDb 1000, fuera del rango del motor (máximo +6 dB); se carga a 6 dB.»
    CHECK(fader->message.find("Canal 1 \xC2\xB7 ") == 0);
    CHECK(fader->message.find(
              ": el nivel del fader guardado (+1000,0 dB) pasa del máximo permitido (+6,0 dB); se carga en "
              "+6,0 dB.") != std::string::npos);
    const auto* send = issueAt(issues, "/channels/0/sends/0/gainDb");
    REQUIRE(send != nullptr);
    // antes «El envío nd4 guarda gainDb 1e+30…»; ahora dónde, qué nivel y, al final, el id interno
    CHECK(send->message.find("Canal 1 \xC2\xB7 ") == 0);
    CHECK(send->message.find(": el nivel de un envío guardado (+1e+30 dB) pasa del máximo permitido") !=
          std::string::npos);
    CHECK(send->message.find("(nd4).") == send->message.size() - 6);
    const auto* huge = issueAt(issues, "/channels/3/gainDb");
    REQUIRE(huge != nullptr);
    CHECK(huge->message.find("guardado (+1e+300 dB)") != std::string::npos);
    const auto* cueFader = issueAt(issues, "/snapshots/0/channels/ch1/gainDb");
    REQUIRE(cueFader != nullptr);
    // antes «El snapshot sn1 (canal ch1)…»
    CHECK(cueFader->message.find("Cue 1") == 0);
    CHECK(cueFader->message.find(": el nivel de Canal 1") != std::string::npos);
    const auto* cueSilent = issueAt(issues, "/snapshots/0/channels/ch2/gainDb");
    REQUIRE(cueSilent != nullptr);
    CHECK(cueSilent->message.find("no es un valor válido; se carga como silencio (\xE2\x88\x92"
                                  "60,0 dB)") != std::string::npos); // antes «se carga a -60 dB»
    const auto* cueSend = issueAt(issues, "/snapshots/0/sends/nd4/gainDb");
    REQUIRE(cueSend != nullptr);
    CHECK(cueSend->message.find("Cue 1") == 0); // antes «El snapshot sn1 (envío nd4)…»
    CHECK(cueSend->message.find(": el nivel de un envío guardado (+7,0 dB) pasa del máximo permitido") !=
          std::string::npos);
    CHECK(cueSend->message.find("(nd4).") == cueSend->message.size() - 6);

    // Se guarda ya saturada: al volver a abrirla no hay avisos y los valores son los mismos (sin cambio de formato).
    const auto again = parseSession(serializeSession(s));
    REQUIRE(again.session.has_value());
    CHECK(gainIssues(again).empty());
    CHECK(serializeSession(*again.session) == serializeSession(s));
}

TEST_CASE("ws188 sessions inside the range load without gain warnings", "[ws188][session]")
{
    const auto loaded =
        loadSessionFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline");
    REQUIRE(loaded.session.has_value());
    CHECK(gainIssues(loaded).empty());
    CHECK(loaded.session->channels[2].gainDb == -3.0f);
}

// --- motor (procesador nulo): sesion de arranque y session.load ---

TEST_CASE("ws188 engine: absurd gains load saturated with a warning at startup and on session.load",
          "[ws188][engine][protocol]")
{
    SessionModel absurd = routingSession();
    absurd.channels[0].gainDb = 1000.0f; // finito: se escribe tal cual en el archivo
    absurd.snapshots.at(0).channels.at(0).gainDb = 1000.0f;

    // Arranque con --session: carga saturada; el aviso va al registro de avisos del informe de diagnostico.
    TestEngine e(absurd);
    auto state = e.state();
    CHECK(state["channels"]["ch1"]["gainDb"] == 6.0);
    const auto report = e.call(DiagnosticsReport{"json", true});
    REQUIRE(report.ok);
    const auto notices = json::parse(json::parse(report.data)["text"].get<std::string>())["notices"];
    REQUIRE(notices.is_array());
    int startup = 0;
    for (const auto& notice : notices)
        if (notice["code"] == "session.gainOutOfRange")
        {
            ++startup;
            CHECK(notice["level"] == "warning");
        }
    CHECK(startup == 2); // el fader de ch1 y su valor en sn1

    // session.load: el aviso llega a los clientes antes del resultado; la sesion carga.
    const auto file = e.dataDir.path / "absurda.wstage";
    REQUIRE(saveSessionFile(file, absurd, false).ok);
    std::vector<ServerMessage> seen;
    REQUIRE(e.call(SessionLoad{file.generic_string()}, &seen).ok);
    int loaded = 0;
    for (const auto& message : seen)
        if (const auto* notice = std::get_if<Notice>(&message); notice && notice->code == "session.gainOutOfRange")
        {
            ++loaded;
            CHECK(notice->level == NoticeLevel::Warning);
        }
    CHECK(loaded == 2);
    state = e.state();
    CHECK(state["channels"]["ch1"]["gainDb"] == 6.0);
    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    CHECK(e.state()["channels"]["ch1"]["gainDb"] == 6.0);

    // Y por protocolo, +1000 dB se rechaza sin tocar el estado.
    ChannelSet set;
    set.channelId = ChannelId{1};
    set.gainDb = 1000.0f;
    const auto rejected = e.call(set);
    CHECK_FALSE(rejected.ok);
    CHECK(errorCodeOf(rejected) == "protocol.badMessage");
    CHECK(e.state()["channels"]["ch1"]["gainDb"] == 6.0);

    // Un archivo con un número que el lector JSON no puede guardar (1e400): session.io y el motor sigue con la suya.
    const auto overflow = e.dataDir.path / "desborda.wstage";
    {
        std::ofstream out(overflow, std::ios::binary);
        out << R"({"format": "backlinedsp.session", "schemaVersion": 1, "id": "x", "name": "x", "channels": [)"
            << R"({"id": "ch1", "name": "Voz", "in": [1], "out": [1], "gainDb": 1e400}]})";
    }
    const auto broken = e.call(SessionLoad{overflow.generic_string()});
    CHECK_FALSE(broken.ok);
    CHECK(errorCodeOf(broken) == "session.io");
    CHECK(e.state()["channels"]["ch1"]["gainDb"] == 6.0);
}
