// WS-252 (b): el bus de escucha en MockEngine (la fuente simulada que usan los tests de la interfaz): sin publicarla
// es un motor anterior (Unsupported), y publicada valida las salidas, bloquea las salidas en SHOW (no el nivel ni el
// punto) y quita los solos al cambiar su destino. Sin JUCE. Nombres sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
std::unique_ptr<MockEngine> loadEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

ListenRequest outputs(std::vector<int> out)
{
    ListenRequest request;
    request.outputs = std::move(out);
    return request;
}
} // namespace

TEST_CASE("ws252b mock: an engine that does not publish the listen is unsupported and shows nothing",
          "[ws252b][ui][mock]")
{
    auto engine = loadEngine();
    CHECK_FALSE(engine->state().listen.known);
    CHECK(engine->setListen(outputs({7, 8})) == CommandResult::Unsupported);
    CHECK(engine->clearListen() == CommandResult::Unsupported);
    CHECK_FALSE(engine->state().listen.designated);
}

TEST_CASE("ws252b mock: designating, adjusting and clearing the listen publishes it", "[ws252b][ui][mock]")
{
    auto engine = loadEngine();
    engine->setListenPublished(true);
    auto changes = 0;
    engine->setListener([&](const RackChange& change) { changes += change.listen ? 1 : 0; });
    REQUIRE(engine->state().listen.known);
    CHECK_FALSE(engine->state().listen.designated);
    CHECK(engine->state().listen.reason == "none");
    CHECK(engine->state().listen.freeOutputs == std::vector<int>{4, 7, 8}); // ch1-ch3 y el bus 5-6 usan las demás

    CHECK(engine->setListen(outputs({3, 4})) == CommandResult::Invalid); // 3 es la salida de ch3
    CHECK(engine->setListen(outputs({7, 7})) == CommandResult::Invalid);
    CHECK(engine->setListen(outputs({})) == CommandResult::Invalid);
    CHECK(engine->setListen(outputs({1, 2, 3})) == CommandResult::Invalid);
    ListenRequest levelOnly;
    levelOnly.levelDb = -3.0f;
    CHECK(engine->setListen(levelOnly) == CommandResult::Invalid); // sin escucha no hay nivel que ajustar

    REQUIRE(engine->setListen(outputs({7, 8})) == CommandResult::Ok);
    const auto& listen = engine->state().listen;
    CHECK(listen.designated);
    CHECK(listen.available);
    CHECK(listen.reason == "ok");
    CHECK(listen.outputs == std::vector<int>{7, 8});
    CHECK_FALSE(listen.afl);
    CHECK(listen.levelDb == -10.0f);
    CHECK(changes == 1);
    CHECK(engine->setListen(outputs({7, 8})) == CommandResult::NoChange);

    ListenRequest adjust;
    adjust.afl = true;
    adjust.levelDb = -20.0f;
    REQUIRE(engine->setListen(adjust) == CommandResult::Ok);
    CHECK(engine->state().listen.afl);
    CHECK(engine->state().listen.levelDb == -20.0f);
    CHECK(engine->setListen(adjust) == CommandResult::NoChange);

    REQUIRE(engine->clearListen() == CommandResult::Ok);
    CHECK_FALSE(engine->state().listen.designated);
    CHECK(engine->clearListen() == CommandResult::NoChange);
}

TEST_CASE("ws252b mock: SHOW locks the listen outputs but not the point or the level", "[ws252b][ui][mock][show]")
{
    auto engine = loadEngine();
    engine->setListenPublished(true);
    REQUIRE(engine->setListen(outputs({7, 8})) == CommandResult::Ok);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK(engine->setListen(outputs({4})) == CommandResult::Locked);
    CHECK(engine->clearListen() == CommandResult::Locked);
    ListenRequest adjust;
    adjust.levelDb = -6.0f;
    adjust.afl = true;
    CHECK(engine->setListen(adjust) == CommandResult::Ok);
    CHECK(engine->state().listen.levelDb == -6.0f);
    CHECK(engine->state().listen.outputs == std::vector<int>{7, 8});
}

TEST_CASE("ws252b mock: changing where the solos sound clears them, and the state lists who is in solo",
          "[ws252b][ui][mock]")
{
    auto engine = loadEngine();
    engine->setListenPublished(true);
    REQUIRE(engine->setListen(outputs({7, 8})) == CommandResult::Ok);
    REQUIRE(engine->setSolo(ChannelId{1}, true) == CommandResult::Ok);
    CHECK(engine->state().listen.soloActive == std::vector<ChannelId>{ChannelId{1}});
    CHECK(engine->state().listen.soloOnListen);

    ListenRequest level;
    level.levelDb = -12.0f;
    REQUIRE(engine->setListen(level) == CommandResult::Ok); // el nivel no cambia el destino
    CHECK(engine->state().listen.soloActive.size() == 1);

    REQUIRE(engine->setListen(outputs({4})) == CommandResult::Ok);
    CHECK(engine->state().listen.soloActive.empty());
    REQUIRE(engine->setSolo(ChannelId{2}, true) == CommandResult::Ok);
    REQUIRE(engine->clearListen() == CommandResult::Ok);
    CHECK(engine->state().listen.soloActive.empty());
}
