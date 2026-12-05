// Tests de WS-148: `channel.set {in|out}` sustituye la lista COMPLETA de canales fisicos de un lado en una sola orden.
// El estado publicado pasa de la lista vieja a la nueva sin pasar por la union; puertos < 1 o repetidos y el modo SHOW
// se rechazan con el error del protocolo; una sesion guardada con otra lista sigue cargando. Sin ventanas. ASCII en los
// nombres de los TEST_CASE (ctest/Windows).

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
#include <string>
#include <vector>

using namespace backlinedsp;
using backlinedsp::testing::routingSession;
using json = nlohmann::json;

namespace
{
using Ports = std::vector<int>;

ChannelSet setIn(std::uint32_t channel, Ports ports)
{
    ChannelSet set;
    set.channelId = ChannelId{channel};
    set.in = std::move(ports);
    return set;
}

ChannelSet setOut(std::uint32_t channel, Ports ports)
{
    ChannelSet set;
    set.channelId = ChannelId{channel};
    set.out = std::move(ports);
    return set;
}

Ports portsOf(const SessionModel& session, std::uint32_t channel, bool input)
{
    for (const auto& c : session.channels)
        if (c.id == ChannelId{channel})
            return input ? c.in : c.out;
    FAIL("canal inexistente");
    return {};
}

Ports portsOf(const json& state, const char* channel, const char* side)
{
    return state.at("channels").at(channel).at(side).get<Ports>();
}

bool endsWith(const std::string& text, const std::string& suffix)
{
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

/// Estados que el motor publica para `channels/<canal>/in`: parte de `start` y aplica los deltas uno a uno (replace,
/// add y remove sobre `/channels/<canal>/in/<indice|->` o sobre toda la lista). Un elemento por delta tocado.
std::vector<Ports> publishedIn(const std::vector<ServerMessage>& seen, const std::string& channel, Ports start)
{
    std::vector<Ports> states;
    Ports current = std::move(start);
    const std::string base = "/channels/" + channel + "/in";
    for (const auto& message : seen)
    {
        const auto* delta = std::get_if<Delta>(&message);
        if (delta == nullptr)
            continue;
        bool touched = false;
        for (const auto& op : delta->ops)
        {
            if (op.path.compare(0, base.size(), base) != 0)
                continue;
            touched = true;
            const auto rest = op.path.substr(base.size());
            if (rest.empty())
            {
                current = op.op == DeltaOpKind::Remove ? Ports{} : json::parse(op.value).get<Ports>();
                continue;
            }
            const auto key = rest.substr(1);
            if (op.op == DeltaOpKind::Remove)
                current.erase(current.begin() + std::stoi(key));
            else if (key == "-")
                current.push_back(json::parse(op.value).get<int>());
            else if (op.op == DeltaOpKind::Add)
                current.insert(current.begin() + std::stoi(key), json::parse(op.value).get<int>());
            else
                current.at(static_cast<std::size_t>(std::stoi(key))) = json::parse(op.value).get<int>();
        }
        if (touched)
            states.push_back(current); // el estado publicado tras ESTE delta
    }
    return states;
}
} // namespace

TEST_CASE("ws148 channel.set replaces the whole list in one order", "[ws148][protocol]")
{
    auto session = routingSession();
    SessionEditor editor(session, EditionLimits{});
    REQUIRE_FALSE(portsOf(session, 1, true).empty());

    REQUIRE(editor.apply(setIn(1, {3, 4})).ok());
    CHECK(portsOf(session, 1, true) == Ports{3, 4}); // sin paso intermedio: exactamente {3, 4}
    REQUIRE(editor.apply(setOut(1, {1, 2})).ok());
    CHECK(portsOf(session, 1, false) == Ports{1, 2});
    REQUIRE(editor.apply(setIn(1, {})).ok());
    CHECK(portsOf(session, 1, true).empty());
}

TEST_CASE("ws148 channel.set rejects ports below 1, repeated ports and unknown channels", "[ws148][protocol]")
{
    auto session = routingSession();
    SessionEditor editor(session, EditionLimits{});
    const auto original = session.channels;
    for (const auto& bad :
         {setIn(1, {0}), setIn(1, {-2, 1}), setIn(1, {3, 3}), setOut(1, {1, 2, 1}), setOut(1, {0, 1})})
    {
        const auto outcome = editor.apply(bad);
        REQUIRE(outcome.error.has_value());
        CHECK(outcome.error->code == ErrorCode::ProtocolBadMessage);
        CHECK(outcome.error->details.find("invalidChannel") != std::string::npos);
        CHECK(session.channels == original);
    }
    const auto unknown = editor.apply(setIn(99, {1}));
    REQUIRE(unknown.error.has_value());
    CHECK(unknown.error->code == ErrorCode::NotFoundChannel);
    CHECK(session.channels == original);
}

TEST_CASE("ws148 a saved session with a repeated or odd list still loads", "[ws148][session]")
{
    auto session = routingSession();
    for (auto& c : session.channels)
        if (c.id == ChannelId{1})
        {
            c.in = {1, 1, 3};
            c.out = {2, 2};
        }
    backlinedsp::testing::DataDirGuard dir;
    const auto file = dir.path / "ws148.wstage";
    REQUIRE(saveSessionFile(file, session, false).ok);
    const auto loaded = loadSessionFile(file);
    REQUIRE(loaded.session.has_value());
    CHECK(portsOf(*loaded.session, 1, true) == Ports{1, 1, 3});
    CHECK(portsOf(*loaded.session, 1, false) == Ports{2, 2});
}

TEST_CASE("ws148 SHOW blocks the patch in the engine policy", "[ws148][show]")
{
    CHECK(isLockedByShowMode(Command{setIn(1, {3})}));
    CHECK(isLockedByShowMode(Command{setOut(1, {3})}));
    CHECK(isStructuralCommand(Command{setIn(1, {3})}));
}

TEST_CASE("ws148 channel.set in/out codec round trip", "[ws148][codec]")
{
    const auto text = serialize(ClientMessage{CommandEnvelope{9, setIn(1, {3, 4})}});
    const auto parsedJson = json::parse(text);
    CHECK(parsedJson.at("type") == "channel.set");
    CHECK(parsedJson.at("data").at("in") == json::array({3, 4}));
    CHECK_FALSE(parsedJson.at("data").contains("out"));
    ErrorInfo error;
    const auto parsed = parseClientMessage(text, error);
    REQUIRE(parsed.has_value());
    const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
    REQUIRE(envelope != nullptr);
    const auto* set = std::get_if<ChannelSet>(&envelope->command);
    REQUIRE(set != nullptr);
    CHECK(set->in == std::optional<Ports>(Ports{3, 4}));
    CHECK_FALSE(set->out.has_value());
}

TEST_CASE("ws148 the engine publishes the new list without ever passing through the union", "[ws148][engine]")
{
    backlinedsp::testing::TestEngine engine(routingSession());
    const auto original = portsOf(engine.state(), "ch1", "in");
    REQUIRE_FALSE(original.empty());
    const Ports expected{3, 4};
    Ports unionOfBoth = original;
    for (const int p : expected)
        if (std::find(unionOfBoth.begin(), unionOfBoth.end(), p) == unionOfBoth.end())
            unionOfBoth.push_back(p);
    REQUIRE(unionOfBoth != expected);

    SECTION("una orden, un solo estado nuevo")
    {
        std::vector<ServerMessage> seen;
        const auto result = engine.call(setIn(1, expected), &seen);
        REQUIRE(result.ok);
        // El delta puede llegar despues del `result`: se recoge todo lo que publique el motor.
        while (const auto message = engine.client.receive(std::chrono::milliseconds(400)))
            seen.push_back(*message);
        const auto lists = publishedIn(seen, "ch1", original);
        INFO("estados publicados: " << lists.size());
        REQUIRE(lists.size() == 1); // un solo delta toca la lista: no hay estado intermedio
        for (const auto& list : lists)
        {
            CHECK(list == expected);
            CHECK(list != unionOfBoth);
        }
        CHECK(portsOf(engine.state(), "ch1", "in") == expected);
    }
    SECTION("rangos invalidos no cambian nada")
    {
        CHECK(backlinedsp::testing::errorCodeOf(engine.call(setIn(1, {0}))) == "protocol.badMessage");
        CHECK(backlinedsp::testing::errorCodeOf(engine.call(setIn(1, {3, 3}))) == "protocol.badMessage");
        CHECK(backlinedsp::testing::errorCodeOf(engine.call(setIn(99, {1}))) == "notFound.channel");
        CHECK(portsOf(engine.state(), "ch1", "in") == original);
    }
    SECTION("con SHOW activo responde show.locked y no cambia nada")
    {
        REQUIRE(engine.call(ShowSet{true}).ok);
        CHECK(backlinedsp::testing::errorCodeOf(engine.call(setIn(1, expected))) == "show.locked");
        CHECK(backlinedsp::testing::errorCodeOf(engine.call(setOut(1, {7}))) == "show.locked");
        CHECK(portsOf(engine.state(), "ch1", "in") == original);
        REQUIRE(engine.call(ShowSet{false}).ok);
        CHECK(engine.call(setIn(1, expected)).ok);
    }
}

TEST_CASE("ws148 snapshot.save without a name is called Cue N by the engine", "[ws148][protocol]")
{
    auto session = routingSession();
    SessionEditor editor(session, EditionLimits{});
    const auto before = session.snapshots.size();
    REQUIRE(editor.apply(SnapshotSave{""}).ok());
    REQUIRE(session.snapshots.size() == before + 1);
    const auto& made = session.snapshots.back();
    CHECK(made.name == "Cue " + std::to_string(made.id.value));
    REQUIRE(editor.apply(SnapshotSave{"Estrofa"}).ok());
    CHECK(session.snapshots.back().name == "Estrofa");
}

TEST_CASE("ws148 channel.set refuses more than two inputs but not more than two outputs", "[ws148][protocol]")
{
    auto session = routingSession();
    SessionEditor editor(session, EditionLimits{});
    const auto original = session.channels;
    const auto tooMany = editor.apply(setIn(1, {1, 2, 3}));
    REQUIRE(tooMany.error.has_value());
    CHECK(tooMany.error->code == ErrorCode::ProtocolBadMessage);
    CHECK(tooMany.error->details.find("invalidNode") != std::string::npos);
    CHECK(session.channels == original);
    REQUIRE(editor.apply(setIn(1, {1, 2})).ok());
    REQUIRE(editor.apply(setOut(1, {1, 2, 3, 4})).ok()); // las salidas no tienen ese limite
    CHECK(portsOf(session, 1, false) == Ports{1, 2, 3, 4});
}
