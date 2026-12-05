// WS-249 (a): las sesiones en MockEngine (la fuente simulada de los tests de la interfaz): nueva, abrir, guardar como,
// volver a lo guardado y recientes, con las mismas reglas que el motor (SHOW, rutas vacias, el nombre que cambia, una
// reciente que no se encuentra). Sin JUCE ni disco (los archivos «guardados» son simulados). Nombres sólo ASCII.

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
} // namespace

TEST_CASE("ws249a mock: save as renames the session, adds a recent and a repeated path moves up", "[ws249a][ui][mock]")
{
    auto engine = loadEngine();
    CHECK(engine->state().recentSessions.empty());
    CHECK(engine->saveSessionAs("") == CommandResult::Invalid);
    CHECK(engine->saveSessionAs("C:/Sesiones/Gira.backline") == CommandResult::Ok);
    CHECK(engine->state().showName == "Gira");
    CHECK(engine->state().sessionPath == "C:/Sesiones/Gira.backline");
    CHECK_FALSE(engine->state().sessionDirty);
    CHECK(engine->saveSessionAs("C:/Sesiones/Otra.backline") == CommandResult::Ok);
    CHECK(engine->saveSessionAs("C:/Sesiones/Gira.backline") == CommandResult::Ok);
    const auto& recent = engine->state().recentSessions;
    REQUIRE(recent.size() == 2);
    CHECK(recent[0].path == "C:/Sesiones/Gira.backline");
    CHECK(recent[0].name == "Gira");
    CHECK(recent[0].exists);
    CHECK(recent[1].path == "C:/Sesiones/Otra.backline");
    CHECK(recent[0].usedAt.size() == 20); // ronda 3: el simulador anota la fecha de uso (ISO UTC) como el motor
    CHECK(recent[0].usedAt.back() == 'Z');
    CHECK(engine->lastSavedAs() == "C:/Sesiones/Gira.backline");
}

TEST_CASE("ws249a mock: new, open and recent removal", "[ws249a][ui][mock]")
{
    auto engine = loadEngine();
    REQUIRE(engine->saveSessionAs("C:/Sesiones/Gira.backline") == CommandResult::Ok);
    CHECK(engine->newSession() == CommandResult::Ok);
    CHECK(engine->state().showName == "Sin t\xC3\xADtulo");
    CHECK(engine->state().sessionPath.empty());
    CHECK(engine->state().channels.empty());
    CHECK(engine->loadSession("") == CommandResult::Invalid);
    CHECK(engine->loadSession("C:/Sesiones/NoExiste.backline") == CommandResult::NotFound);
    CHECK(engine->loadSession("C:/Sesiones/Gira.backline") == CommandResult::Ok);
    CHECK(engine->state().showName == "Gira");

    engine->setRecentSessions(
        {{"C:/Sesiones/Gira.backline", "Gira", true}, {"C:/Sesiones/Perdida.backline", "Perdida", true}});
    REQUIRE(engine->state().recentSessions.size() == 2);
    CHECK(engine->state().recentSessions[0].exists);       // la «guardo» este simulador
    CHECK_FALSE(engine->state().recentSessions[1].exists); // no existe ni en disco ni simulada: «no se encuentra»
    CHECK(engine->removeRecentSession("C:/Sesiones/Perdida.backline") == CommandResult::Ok);
    CHECK(engine->removeRecentSession("C:/Sesiones/Perdida.backline") == CommandResult::NoChange);
    CHECK(engine->clearRecentSessions() == CommandResult::Ok);
    CHECK(engine->clearRecentSessions() == CommandResult::NoChange);
    CHECK(engine->state().recentSessions.empty());
}

TEST_CASE("ws249a mock: revert goes back to the saved file, or to an empty session, and SHOW blocks it",
          "[ws249a][ui][mock]")
{
    auto engine = loadEngine();
    CHECK(engine->revertSession() == CommandResult::NoChange); // no viene de un autoguardado
    REQUIRE(engine->saveSessionAs("C:/Sesiones/Gira.backline") == CommandResult::Ok);
    engine->simulateRecovered("C:/Sesiones/Gira.backline", 1763900000000);
    CHECK(engine->state().sessionRecovered);
    CHECK(engine->state().sessionDirty);
    CHECK(engine->state().sessionRecoveredAtMs == 1763900000000);
    CHECK(engine->revertSession() == CommandResult::Ok);
    CHECK_FALSE(engine->state().sessionRecovered);
    CHECK_FALSE(engine->state().sessionDirty);
    CHECK(engine->state().sessionPath == "C:/Sesiones/Gira.backline");

    engine->simulateRecovered("", 1763900000000); // nunca se guardo
    CHECK(engine->revertSession() == CommandResult::Ok);
    CHECK(engine->state().showName == "Sin t\xC3\xADtulo");
    CHECK(engine->state().sessionPath.empty());
    CHECK_FALSE(engine->state().sessionRecovered);

    engine->simulateRecovered("C:/Sesiones/Gira.backline", 1);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK(engine->revertSession() == CommandResult::Locked);
    CHECK(engine->newSession() == CommandResult::Locked);
    CHECK(engine->loadSession("C:/Sesiones/Gira.backline") == CommandResult::Locked);
    CHECK(engine->saveSessionAs("C:/Sesiones/Otra.backline") == CommandResult::Ok); // guardar sigue permitido
}

TEST_CASE("ws249a mock: a read-only session cannot be saved over its own path", "[ws249a][ui][mock]")
{
    auto engine = loadEngine();
    REQUIRE(engine->saveSessionAs("C:/Sesiones/Futura.backline") == CommandResult::Ok);
    engine->setSessionInfo(false, "C:/Sesiones/Futura.backline", true);
    CHECK(engine->saveSessionAs("C:/Sesiones/Futura.backline") == CommandResult::Invalid); // el motor: session.readOnly
    CHECK(engine->saveSessionAs("C:/Sesiones/Copia.backline") == CommandResult::Ok);
    CHECK_FALSE(engine->state().sessionReadOnly);
}
