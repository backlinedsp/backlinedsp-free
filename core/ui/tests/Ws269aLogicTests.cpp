// WS-269 (d2a): los módulos del motor simulados de MockEngine (la fuente de los tests de la interfaz) y la entrada de
// paleta atenuada como dato. Sin JUCE ni ventanas. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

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

EngineModules modulesWith(std::string id, std::string stateJson)
{
    EngineModules modules;
    modules.active = {id};
    modules.state[id] = std::move(stateJson);
    return modules;
}
} // namespace

TEST_CASE("ws269a mock engine modules", "[ws269a][ui][mock]")
{
    auto engine = loadEngine();
    int moduleChanges = 0;
    int otherChanges = 0;
    engine->setListener(
        [&](const RackChange& change)
        {
            moduleChanges += change.modules ? 1 : 0;
            otherChanges += (change.top || !change.channels.empty()) ? 1 : 0;
        });

    // Sin módulos: nada activo, y el valor por defecto no avisa.
    CHECK(engine->engineModules().active.empty());
    engine->setEngineModules({});
    CHECK(moduleChanges == 0);

    // Un valor nuevo avisa una vez; el mismo otra vez, ninguna. No marca nada más.
    engine->setEngineModules(modulesWith("test.mod", R"({"v":1})"));
    CHECK(moduleChanges == 1);
    CHECK(otherChanges == 0);
    engine->setEngineModules(modulesWith("test.mod", R"({"v":1})"));
    CHECK(moduleChanges == 1);
    engine->setEngineModules(modulesWith("test.mod", R"({"v":2})"));
    CHECK(moduleChanges == 2);
    CHECK(engine->engineModules().state.at("test.mod") == R"({"v":2})");

    // sendExtensionCommand: Invalid (tipo mal formado, datos que no son un objeto), Unsupported (módulo no activo), Ok.
    int replies = 0;
    ExtensionReply seen;
    const auto onReply = [&](const ExtensionReply& reply)
    {
        ++replies;
        seen = reply;
    };
    CHECK(engine->sendExtensionCommand("sin-forma", "{}", onReply) == CommandResult::Invalid);
    CHECK(engine->sendExtensionCommand("test.mod", "{}", onReply) == CommandResult::Invalid); // faltan segmentos
    CHECK(engine->sendExtensionCommand("test.mod.ask", "[1,2]", onReply) == CommandResult::Invalid);
    CHECK(engine->sendExtensionCommand("test.mod.ask", "no es json", onReply) == CommandResult::Invalid);
    CHECK(engine->sendExtensionCommand("otro.modulo.ask", "{}", onReply) == CommandResult::Unsupported);
    CHECK(engine->sendExtensionCommand("test.modular.ask", "{}", onReply) == CommandResult::Unsupported); // prefijo
    CHECK(engine->extensionCommands().empty());
    engine->update(1.0);
    CHECK(replies == 0); // lo rechazado no llama al callback

    CHECK(engine->sendExtensionCommand("test.mod.ask", R"({"a":1})", onReply) == CommandResult::Ok);
    CHECK(engine->sendExtensionCommand("test.mod.empty", "", onReply) == CommandResult::Ok);
    REQUIRE(engine->extensionCommands().size() == 2);
    CHECK(engine->extensionCommands()[0].first == "test.mod.ask");
    CHECK(engine->extensionCommands()[0].second == R"({"a":1})");
    CHECK(replies == 0); // la respuesta sólo sale en update()
    engine->update(2.0);
    CHECK(replies == 2);
    CHECK(seen.ok);
    CHECK(seen.data.empty());
    engine->update(3.0);
    CHECK(replies == 2); // una sola vez

    // La respuesta fijada con setExtensionReply.
    ExtensionReply wanted;
    wanted.ok = true;
    wanted.data = R"({"state":"trial"})";
    engine->setExtensionReply("test.mod.ask", wanted);
    CHECK(engine->sendExtensionCommand("test.mod.ask", "{}", onReply) == CommandResult::Ok);
    engine->update(4.0);
    CHECK(replies == 3);
    CHECK(seen.data == R"({"state":"trial"})");
    ExtensionReply failed;
    failed.ok = false;
    failed.errorCode = "test.mod.failed";
    engine->setExtensionReply("test.mod.ask", failed);
    CHECK(engine->sendExtensionCommand("test.mod.ask", "{}", onReply) == CommandResult::Ok);
    engine->update(5.0);
    CHECK_FALSE(seen.ok);
    CHECK(seen.errorCode == "test.mod.failed");

    // Un módulo que deja de estar activo: Unsupported.
    engine->setEngineModules({});
    CHECK(moduleChanges == 3);
    CHECK(engine->sendExtensionCommand("test.mod.ask", "{}", onReply) == CommandResult::Unsupported);
}

TEST_CASE("ws269a palette command keeps dimmed and hint through the filter", "[ws269a][palette]")
{
    PaletteCommand locked;
    locked.action = PaletteAction::Extension;
    locked.title = "Procesos del equipo";
    locked.extensionId = "x.open";
    locked.dimmed = true;
    locked.hint = "Pro · sin licencia";
    PaletteCommand free;
    free.action = PaletteAction::Extension;
    free.title = "Procesos libres";
    free.extensionId = "x.free";

    RackState state;
    const auto list = buildPaletteCommands(state, true, KeyMap::defaults(), false, 0, false, {locked, free});
    const auto found = filterPaletteCommands(list, "procesos");
    REQUIRE(found.size() == 2);
    const auto it = std::find_if(found.begin(), found.end(), [](const PaletteCommand& c) { return c.dimmed; });
    REQUIRE(it != found.end());
    CHECK(it->hint == "Pro · sin licencia");
    CHECK(it->extensionId == "x.open");
    CHECK_FALSE(PaletteCommand{}.dimmed);
}
