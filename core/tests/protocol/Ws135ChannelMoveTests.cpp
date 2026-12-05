// Tests de WS-135: orden `channel.move { channelId, index }` (ADR-0012, anexo A). Reordena `session.channels` y el
// orden publicado en `channelOrder`; los snapshots, los envios y el mapping referencian canales por id; el audio no
// cambia. Sin ventanas. ASCII en los nombres de los TEST_CASE (ctest/Windows).

#include "../graph/GraphTestUtils.h"
#include "Ws025Support.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/SessionIo.h"
#include "engine/AudioHost.h"
#include "engine/SessionEditor.h"
#include "engine/ShowMode.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace backlinedsp;
using backlinedsp::testing::routingSession;
using json = nlohmann::json;

namespace
{
/// Ids de los canales de la sesion, en orden, como texto ("ch1", ...).
std::vector<std::string> orderOf(const SessionModel& session)
{
    std::vector<std::string> ids;
    for (const auto& channel : session.channels)
        ids.push_back(toString(channel.id));
    return ids;
}

using Ids = std::vector<std::string>;

ChannelMove moveTo(std::uint32_t channel, int index)
{
    return ChannelMove{ChannelId{channel}, index};
}

ErrorCode codeOf(const EditOutcome& outcome)
{
    REQUIRE(outcome.error.has_value());
    return outcome.error->code;
}
} // namespace

TEST_CASE("ws135 channel.move to the start, middle and end", "[ws135][protocol]")
{
    auto session = routingSession(); // ch1 ch2 ch3 ch4 ch5 (ch5 es un bus)
    SessionEditor editor(session, EditionLimits{});
    REQUIRE(orderOf(session) == Ids{"ch1", "ch2", "ch3", "ch4", "ch5"});

    SECTION("al principio")
    {
        REQUIRE(editor.apply(moveTo(3, 0)).ok());
        CHECK(orderOf(session) == Ids{"ch3", "ch1", "ch2", "ch4", "ch5"});
    }
    SECTION("al medio")
    {
        REQUIRE(editor.apply(moveTo(1, 2)).ok());
        CHECK(orderOf(session) == Ids{"ch2", "ch3", "ch1", "ch4", "ch5"});
    }
    SECTION("al final")
    {
        REQUIRE(editor.apply(moveTo(2, 4)).ok());
        CHECK(orderOf(session) == Ids{"ch1", "ch3", "ch4", "ch5", "ch2"});
    }
    SECTION("un bus sube entre los canales")
    {
        REQUIRE(editor.apply(moveTo(5, 1)).ok());
        CHECK(orderOf(session) == Ids{"ch1", "ch5", "ch2", "ch3", "ch4"});
    }
    SECTION("a su propio sitio no cambia nada")
    {
        const auto before = session;
        REQUIRE(editor.apply(moveTo(3, 2)).ok());
        CHECK(session.channels == before.channels);
    }
}

TEST_CASE("ws135 channel.move errors: unknown channel and index out of range", "[ws135][protocol]")
{
    auto session = routingSession();
    SessionEditor editor(session, EditionLimits{});
    const auto before = session;

    CHECK(codeOf(editor.apply(moveTo(99, 0))) == ErrorCode::NotFoundChannel);
    CHECK(codeOf(editor.apply(moveTo(1, -1))) == ErrorCode::ProtocolBadMessage);
    CHECK(codeOf(editor.apply(moveTo(1, 5))) == ErrorCode::ProtocolBadMessage); // hay 5: el ultimo indice es 4
    CHECK(codeOf(editor.apply(moveTo(1, 1000))) == ErrorCode::ProtocolBadMessage);
    CHECK(session.channels == before.channels); // un error no toca la sesion
}

TEST_CASE("ws135 channel.move keeps ids, sends, routing and the rest of the channel intact", "[ws135][protocol]")
{
    auto session = routingSession();
    SessionEditor editor(session, EditionLimits{});
    SendAdd send;
    send.channelId = ChannelId{1};
    send.toBus = ChannelId{5};
    REQUIRE(editor.apply(send).ok());

    const auto find = [](const SessionModel& s, std::uint32_t id) -> const ChannelModel&
    {
        const auto it =
            std::find_if(s.channels.begin(), s.channels.end(), [&](const ChannelModel& c) { return c.id.value == id; });
        REQUIRE(it != s.channels.end());
        return *it;
    };
    const auto ch1Before = find(session, 1);
    const auto busBefore = find(session, 5);
    const auto nextBefore = session.nextId;

    REQUIRE(editor.apply(moveTo(5, 0)).ok());
    REQUIRE(editor.apply(moveTo(1, 4)).ok());

    CHECK(find(session, 1) == ch1Before); // mismo envio al bus ch5, mismo nodo host
    CHECK(find(session, 5) == busBefore);
    CHECK(find(session, 1).sends.front().toBus == ChannelId{5});
    CHECK(session.nextId.ch == nextBefore.ch);
}

TEST_CASE("ws135 a snapshot recalled after moving still applies to the right channel", "[ws135][protocol]")
{
    auto session = routingSession();
    SessionEditor editor(session, EditionLimits{});

    // sn1 del fixture: ch1 +1.5 dB, ch3 -3 dB, ch4 mute. Se desordena la sesion y se rehace el recall.
    REQUIRE(editor.apply(moveTo(4, 0)).ok());
    REQUIRE(editor.apply(moveTo(1, 3)).ok());
    CHECK(orderOf(session) == Ids{"ch4", "ch2", "ch3", "ch1", "ch5"});
    for (auto& channel : session.channels)
    {
        channel.gainDb = 12.0f;
        channel.mute = false;
    }
    REQUIRE(editor.apply(SnapshotRecall{SnapshotId{1}}).ok());

    const auto gainOf = [&](std::uint32_t id)
    {
        return std::find_if(session.channels.begin(), session.channels.end(),
                            [&](const ChannelModel& c) { return c.id.value == id; })
            ->gainDb;
    };
    const auto muteOf = [&](std::uint32_t id)
    {
        return std::find_if(session.channels.begin(), session.channels.end(),
                            [&](const ChannelModel& c) { return c.id.value == id; })
            ->mute;
    };
    CHECK(gainOf(1) == 1.5f);
    CHECK(gainOf(3) == -3.0f);
    CHECK(muteOf(4));
    CHECK_FALSE(muteOf(3));

    // Los snapshots guardan ids, no posiciones: guardar tras mover y recuperar tras mover otra vez da lo mismo.
    const auto saved = editor.apply(SnapshotSave{"Despues de mover"});
    REQUIRE(saved.ok());
    REQUIRE(editor.apply(moveTo(2, 4)).ok());
    session.channels[0].gainDb = -20.0f; // lo que sea que quede primero
    REQUIRE(editor.apply(SnapshotRecall{SnapshotId{session.snapshots.back().id.value}}).ok());
    CHECK(gainOf(1) == 1.5f);
    CHECK(gainOf(3) == -3.0f);
}

TEST_CASE("ws135 a mute binding keeps pointing at its channel after moving", "[ws135][protocol]")
{
    auto session = routingSession();
    SessionEditor editor(session, EditionLimits{});
    Binding binding;
    binding.id = 1;
    binding.action.kind = ControlActionKind::SetMute;
    binding.action.channel = ChannelId{3};
    session.control.bindings.push_back(binding);
    const auto before = session.control.bindings;

    REQUIRE(editor.apply(moveTo(3, 0)).ok());
    CHECK(session.control.bindings == before);
    CHECK(session.control.bindings.front().action.channel == ChannelId{3});
}

TEST_CASE("ws135 the order survives save and load of the session", "[ws135][session]")
{
    auto session = routingSession();
    SessionEditor editor(session, EditionLimits{});
    REQUIRE(editor.apply(moveTo(4, 0)).ok());
    REQUIRE(editor.apply(moveTo(5, 2)).ok());
    const auto expected = orderOf(session);
    REQUIRE(expected == Ids{"ch4", "ch1", "ch5", "ch2", "ch3"});

    backlinedsp::testing::DataDirGuard dir;
    const auto file = dir.path / "ws135.wstage";
    REQUIRE(saveSessionFile(file, session, false).ok);
    const auto loaded = loadSessionFile(file);
    REQUIRE(loaded.session.has_value());
    CHECK(orderOf(*loaded.session) == expected);
    CHECK(loaded.session->channels == session.channels);
}

TEST_CASE("ws135 channel.move codec round trip and bad messages", "[ws135][codec]")
{
    const auto text = serialize(ClientMessage{CommandEnvelope{7, ChannelMove{ChannelId{3}, 0}}});
    const auto json = nlohmann::json::parse(text);
    CHECK(json.at("type") == "channel.move");
    CHECK(json.at("data").at("channelId") == "ch3");
    CHECK(json.at("data").at("index") == 0);

    ErrorInfo error;
    const auto parsed = parseClientMessage(text, error);
    REQUIRE(parsed.has_value());
    const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
    REQUIRE(envelope != nullptr);
    const auto* move = std::get_if<ChannelMove>(&envelope->command);
    REQUIRE(move != nullptr);
    CHECK(move->channelId == ChannelId{3});
    CHECK(move->index == 0);

    for (const char* bad : {R"({"type":"channel.move","id":1,"data":{"channelId":"ch3"}})",
                            R"({"type":"channel.move","id":1,"data":{"index":0}})",
                            R"({"type":"channel.move","id":1,"data":{"channelId":"ch3","index":"0"}})"})
    {
        ErrorInfo badError;
        CHECK_FALSE(parseClientMessage(bad, badError).has_value());
        CHECK(badError.code == ErrorCode::ProtocolBadMessage);
    }
}

TEST_CASE("ws135 SHOW blocks channel.move in the engine policy", "[ws135][show]")
{
    CHECK(isLockedByShowMode(Command{ChannelMove{ChannelId{1}, 0}}));
    CHECK(isStructuralCommand(Command{ChannelMove{ChannelId{1}, 0}}));
}

TEST_CASE("ws135 the engine moves channels over the protocol and publishes the order", "[ws135][engine]")
{
    backlinedsp::testing::TestEngine engine(routingSession());
    const auto order = [&]
    {
        const auto state = engine.state();
        Ids ids;
        for (const auto& id : state.at("channelOrder"))
            ids.push_back(id.get<std::string>());
        return ids;
    };
    REQUIRE(order() == Ids{"ch1", "ch2", "ch3", "ch4", "ch5"});

    SECTION("mueve y publica el delta")
    {
        std::vector<ServerMessage> seen;
        const auto result = engine.call(ChannelMove{ChannelId{3}, 0}, &seen);
        CHECK(result.ok);
        CHECK(order() == Ids{"ch3", "ch1", "ch2", "ch4", "ch5"});
        CHECK(engine.state().at("session").at("dirty") == true);
    }
    SECTION("errores")
    {
        CHECK(backlinedsp::testing::errorCodeOf(engine.call(ChannelMove{ChannelId{99}, 0})) == "notFound.channel");
        CHECK(backlinedsp::testing::errorCodeOf(engine.call(ChannelMove{ChannelId{1}, 9})) == "protocol.badMessage");
        CHECK(order() == Ids{"ch1", "ch2", "ch3", "ch4", "ch5"});
    }
    SECTION("con SHOW activo responde show.locked y no cambia nada")
    {
        REQUIRE(engine.call(ShowSet{true}).ok);
        CHECK(backlinedsp::testing::errorCodeOf(engine.call(ChannelMove{ChannelId{3}, 0})) == "show.locked");
        CHECK(order() == Ids{"ch1", "ch2", "ch3", "ch4", "ch5"});
        REQUIRE(engine.call(ShowSet{false}).ok);
        CHECK(engine.call(ChannelMove{ChannelId{3}, 0}).ok);
    }
    SECTION("se guarda en el archivo de sesion")
    {
        REQUIRE(engine.call(ChannelMove{ChannelId{5}, 0}).ok);
        REQUIRE(engine.call(SessionSave{}).ok);
        const auto loaded = loadSessionFile(engine.dataDir.path / "ws025.wstage");
        REQUIRE(loaded.session.has_value());
        CHECK(orderOf(*loaded.session) == Ids{"ch5", "ch1", "ch2", "ch3", "ch4"});
    }
}

TEST_CASE("ws135 moving channels leaves the audio output identical within one ULP", "[ws135][audio]")
{
    using namespace backlinedsp::test;
    // Tres canales estereo que suman en la misma salida 1-2, con ganancias que no suman igual en otro orden de
    // coma flotante. Se renderiza el mismo rack con tres ordenes distintos: la salida debe ser igual muestra a muestra.
    const auto makeRack = [](const std::vector<std::uint32_t>& order)
    {
        RackLayout rack;
        for (const auto id : order)
        {
            auto strip = linearChannel(id, {static_cast<int>(2 * id - 1), static_cast<int>(2 * id)}, {1, 2}, {});
            strip.gainDb = id == 1 ? -3.3f : (id == 2 ? -7.1f : -0.7f);
            rack.channels.push_back(std::move(strip));
        }
        return rack;
    };
    const InputFn input = [](int channel, std::int64_t sample) -> float
    {
        return 0.37f * std::sin(0.013f * static_cast<float>(sample) * static_cast<float>(channel) +
                                static_cast<float>(channel));
    };

    const auto render = [&](const std::vector<std::uint32_t>& order)
    {
        GraphRig rig(64, 6, 2);
        REQUIRE(rig.commitRack(makeRack(order)).ok());
        return rig.render(8, input);
    };
    const auto reference = render({1, 2, 3});
    REQUIRE(reference.size() == 2);
    REQUIRE_FALSE(reference[0].empty());

    // El indice del canal desempata el orden topologico (GraphCompiler), asi que otro orden de canales puede sumar
    // las mismas senales en otro orden: la coma flotante no es asociativa y el resultado puede diferir en el ultimo
    // bit (ULP). Se exige que la diferencia sea de ese orden (< 1e-6 con senal de amplitud ~1) y que la salida no
    // sea silencio; la sesion y el estado no dependen de ello.
    float worst = 0.0f;
    for (const auto& order : std::vector<std::vector<std::uint32_t>>{{3, 1, 2}, {2, 3, 1}, {3, 2, 1}})
    {
        const auto other = render(order);
        REQUIRE(other.size() == reference.size());
        for (std::size_t line = 0; line < reference.size(); ++line)
        {
            REQUIRE(other[line].size() == reference[line].size());
            for (std::size_t i = 0; i < reference[line].size(); ++i)
                worst = std::max(worst, std::fabs(other[line][i] - reference[line][i]));
        }
    }
    INFO("maxima diferencia entre ordenes: " << worst);
    CHECK(worst < 1e-6f);
    float peak = 0.0f;
    for (const float x : reference[0])
        peak = std::max(peak, std::fabs(x));
    CHECK(peak > 0.1f);
}
