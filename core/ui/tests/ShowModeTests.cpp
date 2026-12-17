// WS-036: politica del modo SHOW, su aplicacion en MockEngine, el gesto de confirmacion y la proyeccion con
// resolveActiveSet (WS-016). Sin JUCE. Nombres sólo ASCII (ctest en Windows).

#include "backlinedsp/session/ActiveSet.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
std::unique_ptr<MockEngine> loadEngine(MockScenario scenario, EditionLimits limits = kReferenceLimits)
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}
} // namespace

TEST_CASE("Show: la politica bloquea routing, carga, dispositivo, patch, loopback y actualizar o borrar snapshots",
          "[ui][show][policy]")
{
    const ShowModePolicy off{false};
    const ShowModePolicy on{true};

    for (const auto c :
         {RackCommand::MovePlugin, RackCommand::CopyPlugin, RackCommand::RemovePlugin, RackCommand::AddPlugin,
          RackCommand::AddChannel, RackCommand::RemoveChannel, RackCommand::MoveChannel, RackCommand::ChangeDevice,
          RackCommand::ChangeSampleRate, RackCommand::ChangeBufferSize, RackCommand::SetPatch, RackCommand::RunLoopback,
          RackCommand::UpdateSnapshot, RackCommand::DeleteSnapshot})
    {
        CHECK(off.isAllowed(c));
        CHECK_FALSE(on.isAllowed(c));
        CHECK(isLockedByShowMode(c));
    }
    for (const auto c : {RackCommand::SetBypass, RackCommand::SetChainBypass, RackCommand::SetMute,
                         RackCommand::SetSolo, RackCommand::SetTrim, RackCommand::RecallSnapshot,
                         RackCommand::SaveSnapshot, RackCommand::RenameSnapshot, RackCommand::SetSnapshotColour,
                         RackCommand::SetSnapshotTrigger, RackCommand::SetShowMode, RackCommand::ResetXruns})
    {
        CHECK(off.isAllowed(c));
        CHECK(on.isAllowed(c));
        CHECK_FALSE(isLockedByShowMode(c));
    }
}

TEST_CASE("Show: con SHOW activo mover, copiar, quitar y anadir plugin devuelven Locked sin tocar el estado",
          "[ui][show][engine]")
{
    auto engine = loadEngine(MockScenario::Demo);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    const auto before = engine->state().channels;
    const int commands = engine->commandCount();

    CHECK(engine->movePlugin(PluginId{1}, ChannelId{3}, 0) == CommandResult::Locked);
    CHECK(engine->copyPlugin(PluginId{1}, ChannelId{3}, 0) == CommandResult::Locked);
    CHECK(engine->removePlugin(PluginId{1}) == CommandResult::Locked);
    CHECK(engine->addPlugin(ChannelId{1}, "Cargar") == CommandResult::Locked);
    // Un id inexistente tambien responde Locked: la politica se evalua antes de buscar el elemento.
    CHECK(engine->removePlugin(PluginId{999}) == CommandResult::Locked);

    CHECK(engine->state().channels == before);
    CHECK(engine->commandCount() == commands);
}

TEST_CASE("Show: anadir canal y cambiar de dispositivo estan bloqueados con SHOW y funcionan sin SHOW",
          "[ui][show][engine]")
{
    auto engine = loadEngine(MockScenario::Demo, EditionLimits::unlimited());
    const auto channels = engine->state().channels.size();

    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK(engine->addChannel("Nuevo") == CommandResult::Locked);
    CHECK(engine->changeDevice("Interfaz USB") == CommandResult::Locked);
    CHECK(engine->state().channels.size() == channels);
    CHECK(engine->session().audio.deviceName != "Interfaz USB");

    REQUIRE(engine->setShowMode(false) == CommandResult::Ok);
    CHECK(engine->addChannel("Nuevo") == CommandResult::Ok);
    CHECK(engine->state().channels.size() == channels + 1);
    CHECK(engine->state().channels.back().name == "Nuevo");
    CHECK(engine->changeDevice("Interfaz USB") == CommandResult::Ok);
    CHECK(engine->session().audio.deviceName == "Interfaz USB");
    CHECK(engine->changeDevice("") == CommandResult::Invalid);
}

TEST_CASE("Show: bypass, mute, solo, trim y recall siguen operativos con SHOW activo", "[ui][show][engine]")
{
    auto engine = loadEngine(MockScenario::Demo);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);

    CHECK(engine->setBypass(PluginId{1}, true) == CommandResult::Ok);
    CHECK(engine->setChainBypass(ChannelId{2}, true) == CommandResult::Ok);
    CHECK(engine->setMute(ChannelId{1}, true) == CommandResult::Ok);
    CHECK(engine->setSolo(ChannelId{3}, true) == CommandResult::Ok);
    CHECK(engine->setTrimDb(ChannelId{1}, -4.0f) == CommandResult::Ok);
    // Recall (por pasos): con SHOW activo es la accion principal del directo.
    const int before = engine->state().activeSnapshotIndex;
    CHECK(engine->stepSnapshot(+1) == CommandResult::Ok);
    CHECK(engine->state().activeSnapshotIndex == before + 1);
    CHECK(engine->state().showMode);
}

TEST_CASE("Show: el menu del slot responde Locked tambien para Reemplazar, y desbloquea al salir de SHOW",
          "[ui][show][menu]")
{
    auto engine = loadEngine(MockScenario::Demo);
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::Replace, {}}) == CommandResult::NoChange);

    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::Replace, {}}) == CommandResult::Locked);
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::MoveDown, {}}) == CommandResult::Locked);
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::MoveToChannel, ChannelId{2}}) == CommandResult::Locked);
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::CopyToChannel, ChannelId{2}}) == CommandResult::Locked);
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::Remove, {}}) == CommandResult::Locked);
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::ToggleBypass, {}}) == CommandResult::Ok);
    CHECK(describeResult(CommandResult::Locked) == "Bloqueado por el modo SHOW");

    REQUIRE(engine->setShowMode(false) == CommandResult::Ok);
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::MoveDown, {}}) == CommandResult::Ok);
}

TEST_CASE("Show: desactivar exige una pulsacion de 1 s", "[ui][show][confirm]")
{
    ConfirmGesture g;
    g.press(1000);
    CHECK(g.tick(1500) == ConfirmGesture::Outcome::None);
    CHECK(g.holdProgress(1500) > 0.45f);
    CHECK(g.holdProgress(1500) < 0.55f);
    CHECK(g.tick(1999) == ConfirmGesture::Outcome::None);
    CHECK(g.tick(2000) == ConfirmGesture::Outcome::Confirmed);
    // Una vez confirmada no se repite al soltar.
    CHECK(g.tick(2100) == ConfirmGesture::Outcome::None);
    CHECK(g.release(2200) == ConfirmGesture::Outcome::None);
    CHECK_FALSE(g.holding());
}

TEST_CASE("Show: soltar tras cumplir el segundo sin tick tambien confirma, y un toque corto solo arma",
          "[ui][show][confirm]")
{
    ConfirmGesture held;
    held.press(0);
    CHECK(held.release(1200) == ConfirmGesture::Outcome::Confirmed);

    ConfirmGesture tap;
    tap.press(0);
    CHECK(tap.release(120) == ConfirmGesture::Outcome::Armed);
    CHECK(tap.armed(500));
    CHECK_FALSE(tap.armed(120 + ConfirmGesture::doubleTapMs + 1));
}

TEST_CASE("Show: doble toque dentro de la ventana confirma y fuera de ella vuelve a armar", "[ui][show][confirm]")
{
    ConfirmGesture g;
    g.press(0);
    REQUIRE(g.release(100) == ConfirmGesture::Outcome::Armed);
    g.press(600);
    CHECK(g.release(700) == ConfirmGesture::Outcome::Confirmed);
    CHECK_FALSE(g.armed(701));

    // Segundo toque tarde: no confirma, vuelve a armar.
    g.press(5000);
    REQUIRE(g.release(5100) == ConfirmGesture::Outcome::Armed);
    g.press(8000);
    CHECK(g.release(8100) == ConfirmGesture::Outcome::Armed);

    // Cancelar (p. ej. al cambiar el estado desde fuera) borra el armado.
    g.cancel();
    CHECK_FALSE(g.armed(8200));

    // Borrar un snapshot sólo admite pulsación larga: el doble toque no confirma.
    ConfirmGesture holdOnly(false);
    holdOnly.press(0);
    CHECK(holdOnly.release(100) == ConfirmGesture::Outcome::None);
    holdOnly.press(300);
    CHECK(holdOnly.release(400) == ConfirmGesture::Outcome::None);
}

TEST_CASE("Show: la proyeccion usa resolveActiveSet de WS-016 (canal 5 inactivo, 4/4 y 5/5)", "[ui][show][limits]")
{
    auto engine = loadEngine(MockScenario::Demo);
    const auto& st = engine->state();
    const auto active = resolveActiveSet(engine->session(), kReferenceLimits);

    REQUIRE(st.channels.size() == 5);
    CHECK(active.activeChannels.size() == 4);
    CHECK(active.inactiveChannels.size() == 1);
    CHECK_FALSE(st.channels[4].active);
    CHECK(st.usage.channels.used == static_cast<int>(active.activeChannels.size()));
    CHECK(st.usage.pluginInstances.used == static_cast<int>(active.activePlugins.size()));
    CHECK(st.usage.pluginInstances.used == 5);
    CHECK(st.usage.pluginInstances.max == 5);
    // Cada slot activo de la vista es un plugin activo del ActiveSet y viceversa.
    int activeSlots = 0;
    for (const auto& c : st.channels)
        for (const auto& s : c.slots)
            if (s.active)
                ++activeSlots;
    CHECK(activeSlots == static_cast<int>(active.activePlugins.size()));
    // Con el limite lleno no se puede cargar otro plugin (checkCanAddPlugin de LimitChecks).
    CHECK(engine->addPlugin(ChannelId{1}, "Otro") == CommandResult::LimitReached);
}
