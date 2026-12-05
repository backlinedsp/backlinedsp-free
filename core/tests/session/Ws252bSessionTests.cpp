// WS-252 (parte b): la escucha en la sesión (clave `listen`) y su edición (`listen.set` / `listen.clear`, rechazo de
// los canales que chocan con ella). Pura: SessionIo y SessionEditor sin motor. ASCII en los nombres (ctest).

#include "backlinedsp/edition/EditionLimits.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/SessionIo.h"
#include "engine/SessionEditor.h"
#include "engine/ShowMode.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace backlinedsp;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{
std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// La sesión del fixture del ADR-0004 (ch1 out 1, ch2 out 2, ch3 out 3, ch4 out 5-6).
SessionModel fixtureSession()
{
    const auto parsed = parseSession(readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline"));
    REQUIRE(parsed.session.has_value());
    return *parsed.session;
}

EditOutcome apply(SessionModel& session, const Command& command)
{
    SessionEditor editor(session, EditionLimits{});
    return editor.apply(command);
}

ListenSet listenSet(std::vector<int> out, std::optional<std::string> point = {}, std::optional<float> gainDb = {})
{
    ListenSet set;
    set.out = std::move(out);
    set.point = std::move(point);
    set.gainDb = gainDb;
    return set;
}

bool hasIssue(const SessionParseResult& result, const std::string& code)
{
    for (const auto& issue : result.issues)
        if (issue.code == code)
            return true;
    return false;
}
} // namespace

// --- CA-b1: la sesión
// -------------------------------------------------------------------------------------------------

TEST_CASE("ws252b session: sessions without listen are rewritten byte for byte", "[ws252b][session]")
{
    // Los golden son la salida de `session.save` anterior a WS-252 (sin escucha): el código nuevo escribe lo mismo.
    for (const char* name : {"ws192-golden-session-v1-example.backline", "ws192-golden-annex-e-routing.backline"})
    {
        INFO(name);
        const auto golden = readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / name);
        REQUIRE_FALSE(golden.empty());
        const auto parsed = parseSession(golden);
        REQUIRE(parsed.session.has_value());
        CHECK(parsed.session->listen.outputs.empty());
        CHECK(serializeSession(*parsed.session) == golden);
        CHECK(golden.find("\"listen\"") == std::string::npos);
    }
}

TEST_CASE("ws252b session: a designated listen is saved and loaded back", "[ws252b][session]")
{
    auto session = fixtureSession();
    const auto before = serializeSession(session);
    session.listen.outputs = {7, 8};
    session.listen.afl = true;
    session.listen.levelDb = -14.5f;
    const auto text = serializeSession(session);
    const auto root = json::parse(text);
    REQUIRE(root.contains("listen"));
    CHECK(root.at("listen").at("outputs") == json::array({7, 8}));
    CHECK(root.at("listen").at("point") == "afl");
    CHECK(root.at("listen").at("levelDb") == -14.5);

    auto parsed = parseSession(text);
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.session->listen == session.listen);
    CHECK(serializeSession(*parsed.session) == text); // punto fijo

    // Quitarla devuelve los bytes de antes: sin clave `listen`.
    parsed.session->listen = {};
    CHECK(serializeSession(*parsed.session) == before);
}

TEST_CASE("ws252b session: a listen without point or level takes the defaults and keeps unknown keys",
          "[ws252b][session]")
{
    auto root = json::parse(serializeSession(fixtureSession()));
    root["listen"] = {{"outputs", json::array({3})}, {"futureKey", {{"a", 1}}}};
    const auto parsed = parseSession(root.dump());
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.session->listen.outputs == std::vector<int>{3});
    CHECK_FALSE(parsed.session->listen.afl);
    CHECK(parsed.session->listen.levelDb == -10.0f);
    const auto again = json::parse(serializeSession(*parsed.session));
    CHECK(again.at("listen").at("futureKey") == json{{"a", 1}}); // una versión posterior no se pierde
    CHECK(again.at("listen").at("point") == "pfl");
}

TEST_CASE("ws252b session: a malformed listen is ignored with a warning and the session still loads",
          "[ws252b][session]")
{
    for (const json& bad : {json("x"), json{{"outputs", json::array()}}, json{{"outputs", json::array({1, 2, 3})}},
                            json{{"outputs", json::array({2, 2})}}, json{{"outputs", json::array({0})}},
                            json{{"outputs", json::array({1})}, {"point", "mid"}},
                            json{{"outputs", json::array({1})}, {"levelDb", 12}}, json{{"point", "pfl"}}})
    {
        INFO(bad.dump());
        auto root = json::parse(serializeSession(fixtureSession()));
        root["listen"] = bad;
        const auto parsed = parseSession(root.dump());
        REQUIRE(parsed.session.has_value());
        CHECK(parsed.session->listen.outputs.empty());
        CHECK(hasIssue(parsed, "session.badListen"));
    }
}

// --- CA-b2 / CA-b3: edición
// -------------------------------------------------------------------------------------------

TEST_CASE("ws252b editor: listen.set designates with the defaults and adjusts point and level", "[ws252b][editor]")
{
    auto session = fixtureSession();
    auto outcome = apply(session, listenSet({7, 8}));
    REQUIRE(outcome.ok());
    CHECK(session.listen.outputs == std::vector<int>{7, 8});
    CHECK_FALSE(session.listen.afl);
    CHECK(session.listen.levelDb == -10.0f);

    REQUIRE(apply(session, listenSet({}, "afl", -20.0f)).ok() == false); // out vacío no vale
    ListenSet adjust;
    adjust.point = "afl";
    adjust.gainDb = -20.0f;
    REQUIRE(apply(session, adjust).ok());
    CHECK(session.listen.afl);
    CHECK(session.listen.levelDb == -20.0f);
    CHECK(session.listen.outputs == std::vector<int>{7, 8}); // sin `out` las salidas no cambian

    // Al designar de nuevo con otra salida el punto y el nivel se conservan; al quitarla y designar, vuelven los de
    // fábrica.
    REQUIRE(apply(session, listenSet({4})).ok());
    CHECK(session.listen.afl);
    REQUIRE(apply(session, ListenClear{}).ok());
    CHECK(session.listen.outputs.empty());
    REQUIRE(apply(session, listenSet({7}, "afl", -3.0f)).ok());
    CHECK(session.listen.afl);
    CHECK(session.listen.levelDb == -3.0f);
    REQUIRE(apply(session, ListenClear{}).ok());
    REQUIRE(apply(session, listenSet({7})).ok());
    CHECK_FALSE(session.listen.afl);
    CHECK(session.listen.levelDb == -10.0f);
}

TEST_CASE("ws252b editor: listen.set rejects bad arguments without changing anything", "[ws252b][editor]")
{
    auto session = fixtureSession();
    REQUIRE(apply(session, listenSet({7, 8}, "pfl", -12.0f)).ok());
    const auto saved = session.listen;
    const auto bad = [&](const ListenSet& set)
    {
        const auto outcome = apply(session, set);
        INFO((outcome.error ? outcome.error->message : std::string("ok")));
        CHECK_FALSE(outcome.ok());
        REQUIRE(outcome.error.has_value());
        CHECK(outcome.error->code == ErrorCode::ProtocolBadMessage);
        CHECK(session.listen == saved);
    };
    bad(ListenSet{});                       // sin nada
    bad(listenSet({1, 2, 3}));              // tres salidas
    bad(listenSet({0}));                    // desde 1
    bad(listenSet({8, 8}));                 // repetidas
    bad(listenSet({7}, "mid"));             // punto desconocido
    bad(listenSet({7}, {}, 12.0f));         // por encima de +6 dB
    bad(listenSet({7}, {}, std::nanf(""))); // no finito
    ListenSet only;
    only.gainDb = 7.0f;
    bad(only);

    // Sin escucha designada, punto y nivel solos no tienen a qué aplicarse.
    REQUIRE(apply(session, ListenClear{}).ok());
    ListenSet pointOnly;
    pointOnly.point = "afl";
    const auto outcome = apply(session, pointOnly);
    CHECK_FALSE(outcome.ok());
    CHECK(session.listen.outputs.empty());
}

TEST_CASE("ws252b editor: listen.clear without a listen is ok and does not dirty the session", "[ws252b][editor]")
{
    auto session = fixtureSession();
    const auto outcome = apply(session, ListenClear{});
    CHECK(outcome.ok());
    CHECK_FALSE(outcome.modifiesSession);
}

TEST_CASE("ws252b editor: the listen outputs cannot be the output of a channel (routing.listenOverlap)",
          "[ws252b][editor]")
{
    auto session = fixtureSession(); // ch1 out 1, ch2 out 2, ch3 out 3, ch4 out 5-6
    const auto outcome = apply(session, listenSet({2, 7}));
    REQUIRE_FALSE(outcome.ok());
    REQUIRE(outcome.error.has_value());
    CHECK(outcome.error->code == ErrorCode::RoutingListenOverlap);
    CHECK(json::parse(outcome.error->details).at("channels") == json::array({"ch2"}));
    CHECK(session.listen.outputs.empty());

    const auto two = apply(session, listenSet({5, 3}));
    REQUIRE_FALSE(two.ok());
    CHECK(json::parse(two.error->details).at("channels") == json::array({"ch3", "ch4"}));

    REQUIRE(apply(session, listenSet({7, 8})).ok());
}

TEST_CASE("ws252b editor: a channel or a bus cannot be sent to the listen outputs", "[ws252b][editor]")
{
    auto session = fixtureSession();
    REQUIRE(apply(session, listenSet({7, 8})).ok());
    const auto check = [&](const Command& command)
    {
        const auto before = serializeSession(session);
        const auto outcome = apply(session, command);
        INFO((outcome.error ? outcome.error->message : std::string("ok")));
        REQUIRE_FALSE(outcome.ok());
        REQUIRE(outcome.error.has_value());
        CHECK(outcome.error->code == ErrorCode::RoutingListenOverlap);
        CHECK(serializeSession(session) == before); // no cambió nada
    };

    ChannelSet set;
    set.channelId = ChannelId{1};
    set.out = std::vector<int>{1, 8};
    check(set);
    check(ChannelAddBus{"Bus FX", 2, {7}});
    check(ChannelAdd{"Canal", {1}, {8}});

    // Las salidas que no son de la escucha siguen valiendo.
    set.out = std::vector<int>{1, 4};
    CHECK(apply(session, set).ok());
    CHECK(apply(session, ChannelAddBus{"Bus FX", 2, {5, 6}}).ok());
    CHECK(apply(session, ChannelAdd{"Canal", {1}, {4}}).ok());
    // Quitar la escucha libera sus salidas.
    REQUIRE(apply(session, ListenClear{}).ok());
    set.out = std::vector<int>{7, 8};
    CHECK(apply(session, set).ok());
}

// --- SHOW (E5) y codec
// ------------------------------------------------------------------------------------------------

TEST_CASE("ws252b show: only the listen outputs are locked, the point and the level are not", "[ws252b][show]")
{
    CHECK(isLockedByShowMode(Command{listenSet({7, 8})}));
    CHECK(isLockedByShowMode(Command{listenSet({7}, "afl", -6.0f)}));
    CHECK(isLockedByShowMode(Command{ListenClear{}}));
    ListenSet adjust;
    adjust.point = "afl";
    CHECK_FALSE(isLockedByShowMode(Command{adjust}));
    adjust.gainDb = -12.0f;
    CHECK_FALSE(isLockedByShowMode(Command{adjust}));
}

namespace
{
template <typename T> T parseAs(const std::string& text)
{
    ErrorInfo error;
    const auto parsed = parseClientMessage(text, error);
    INFO(text);
    REQUIRE(parsed.has_value());
    const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
    REQUIRE(envelope != nullptr);
    const auto* command = std::get_if<T>(&envelope->command);
    REQUIRE(command != nullptr);
    return *command;
}
} // namespace

TEST_CASE("ws252b codec: listen.set and listen.clear round trip and reject bad types", "[ws252b][codec]")
{
    const auto full =
        parseAs<ListenSet>(R"({"type":"listen.set","id":1,"data":{"out":[3,4],"point":"afl","gainDb":-12.5}})");
    REQUIRE(full.out.has_value());
    CHECK(*full.out == std::vector<int>{3, 4});
    CHECK(full.point == "afl");
    CHECK(full.gainDb == -12.5f);

    const auto levelOnly = parseAs<ListenSet>(R"({"type":"listen.set","id":1,"data":{"gainDb":-3}})");
    CHECK_FALSE(levelOnly.out.has_value());
    CHECK_FALSE(levelOnly.point.has_value());
    CHECK(levelOnly.gainDb == -3.0f);

    const auto text = serialize(ClientMessage{CommandEnvelope{9, listenSet({5}, "pfl", -6.0f)}});
    const auto again = parseAs<ListenSet>(text);
    CHECK(*again.out == std::vector<int>{5});
    CHECK(again.point == "pfl");
    CHECK(again.gainDb == -6.0f);
    parseAs<ListenClear>(serialize(ClientMessage{CommandEnvelope{10, ListenClear{}}}));

    ErrorInfo error;
    for (const char* bad : {R"({"type":"listen.set","id":1,"data":{"out":"3"}})",
                            R"({"type":"listen.set","id":1,"data":{"out":[3,"x"]}})",
                            R"({"type":"listen.set","id":1,"data":{"point":1}})",
                            R"({"type":"listen.set","id":1,"data":{"gainDb":"loud"}})"})
    {
        INFO(bad);
        CHECK_FALSE(parseClientMessage(bad, error).has_value());
    }
    CHECK(std::string(commandType(Command{ListenSet{}})) == "listen.set");
    CHECK(std::string(commandType(Command{ListenClear{}})) == "listen.clear");
}

TEST_CASE("ws252b codec: the notice carries its reason only when it has one", "[ws252b][codec]")
{
    Notice withReason{NoticeLevel::Warning, "solo.cleared", "Se han quitado los solos"};
    withReason.reason = "listenChanged";
    const auto text = serialize(ServerMessage{withReason});
    CHECK(json::parse(text).at("data").at("reason") == "listenChanged");
    ErrorInfo error;
    const auto parsed = parseServerMessage(text, error);
    REQUIRE(parsed.has_value());
    const auto* notice = std::get_if<Notice>(&*parsed);
    REQUIRE(notice != nullptr);
    CHECK(notice->reason == "listenChanged");

    const Notice plain{NoticeLevel::Info, "x.y", "texto"};
    CHECK_FALSE(json::parse(serialize(ServerMessage{plain})).at("data").contains("reason")); // los demás no cambian
    CHECK(toString(ErrorCode::RoutingListenOverlap) == "routing.listenOverlap");
    CHECK(parseErrorCode("routing.listenOverlap") == ErrorCode::RoutingListenOverlap);
}
