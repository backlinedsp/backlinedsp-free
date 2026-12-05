// WS-127 (ADR-0012, el motor es la barrera): con SHOW activo el motor rechaza snapshot.setKeyTrigger, session.new y
// session.load con `show.locked` sin tocar el estado; session.save sigue permitida; sin SHOW funcionan como antes.
// Motor real con cliente, sin dispositivos ni ventanas. Nombres de TEST_CASE en ASCII (ctest).

#include "Ws025Support.h"
#include "engine/ShowMode.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using json = nlohmann::json;

TEST_CASE("ws127 policy: the three commands are locked and session.save is not", "[ws127][show]")
{
    CHECK(isLockedByShowMode(SnapshotSetKeyTrigger{SnapshotId{1}, "F1"}));
    CHECK(isLockedByShowMode(SessionNew{}));
    CHECK(isLockedByShowMode(SessionLoad{"a.wstage"}));
    CHECK_FALSE(isLockedByShowMode(SessionSave{}));
}

TEST_CASE("ws127 engine: snapshot.setKeyTrigger is show.locked in SHOW and unchanged state", "[ws127][show][engine]")
{
    TestEngine e(routingSession());
    const auto before = e.state().at("snapshots");
    REQUIRE(e.call(ShowSet{true}).ok);
    CHECK(errorCodeOf(e.call(SnapshotSetKeyTrigger{SnapshotId{1}, "F7"})) == "show.locked");
    CHECK(e.state().at("snapshots") == before);
    REQUIRE(e.call(ShowSet{false}).ok);
    CHECK(e.call(SnapshotSetKeyTrigger{SnapshotId{1}, "F7"}).ok);
    CHECK(e.state().at("snapshots").at("sn1").at("keyTrigger") == "F7");
}

TEST_CASE("ws127 engine: session.new is show.locked in SHOW and unchanged state", "[ws127][show][engine]")
{
    TestEngine e(routingSession());
    const auto before = e.state().at("channels");
    REQUIRE(e.call(ShowSet{true}).ok);
    CHECK(errorCodeOf(e.call(SessionNew{})) == "show.locked");
    CHECK(e.state().at("channels") == before);
    REQUIRE(e.call(ShowSet{false}).ok);
    CHECK(e.call(SessionNew{}).ok);
    CHECK(e.state().at("channels") != before);
}

TEST_CASE("ws127 engine: session.load is show.locked in SHOW and session.save still works", "[ws127][show][engine]")
{
    TestEngine e(routingSession());
    const auto file = (e.dataDir.path / "ws025.wstage").string();
    const auto before = e.state().at("channels");
    REQUIRE(e.call(ShowSet{true}).ok);
    // Guardar sigue permitido en SHOW; cargar no, aunque el archivo exista y sea valido.
    CHECK(e.call(SessionSave{}).ok);
    CHECK(errorCodeOf(e.call(SessionLoad{file})) == "show.locked");
    CHECK(e.state().at("channels") == before);
    REQUIRE(e.call(ShowSet{false}).ok);
    CHECK(e.call(SessionLoad{file}).ok);
    CHECK(e.state().at("channels") == before);
}
