// WS-090: quitar un bus desde la UI contra el motor real con audio simulado (EngineImpl en el propio proceso). Crear un
// bus, mandarle envios, quitarlo y comprobar que el estado queda sin el bus ni los envios, y que el audio sigue
// procesando bloques. Sin hardware, sin ventanas y sin entrada simulada. Nombres de TEST_CASE solo ASCII.

#include "Ws060aSupport.h"
#include "backlinedsp/ui/rack/RemoveLogic.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws060a;

namespace
{
const ChannelView* viewOf(const RackState& st, ChannelId id)
{
    for (const auto& c : st.channels)
        if (c.id == id)
            return &c;
    return nullptr;
}

/// Cuantos envios del documento crudo apuntan al canal `target` (ej. "ch6").
int rawSendsTo(const nlohmann::json& doc, const std::string& target)
{
    int count = 0;
    for (const auto& [id, channel] : doc["channels"].items())
        if (channel.contains("sends"))
            for (const auto& send : channel["sends"])
                if (send.value("to", std::string()) == target)
                    ++count;
    return count;
}
} // namespace

TEST_CASE("ws090 protocol: quitar un bus con envios los poda, el estado queda limpio y el audio sigue",
          "[ws090][protocol]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    const auto baseChannels = rig.source.state().channels.size();

    // Un bus nuevo desde la UI y tres envios: dos hacia el bus nuevo y uno hacia el bus que ya traia la sesion.
    REQUIRE(rig.source.addBus("Bus 6", 2) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == baseChannels + 1; }));
    const ChannelId bus = rig.source.state().channels.back().id;
    const ChannelId otherBus{5};
    REQUIRE(viewOf(rig.source.state(), otherBus) != nullptr);
    REQUIRE(rig.source.addSend(ChannelId{1}, SendTarget::toBus(bus), false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return viewOf(rig.source.state(), bus)->sendSources.size() == 1; }));
    REQUIRE(rig.source.addSend(ChannelId{2}, SendTarget::toBus(bus), true) == CommandResult::Ok);
    REQUIRE(rig.source.addSend(ChannelId{1}, SendTarget::toBus(otherBus), false) == CommandResult::Ok);
    REQUIRE(rig.waitFor(
        [&]
        {
            return viewOf(rig.source.state(), bus)->sendSources.size() == 2 &&
                   viewOf(rig.source.state(), otherBus)->sendSources.size() == 1;
        }));

    // El plan que ve el usuario: confirmacion con quien envia.
    const auto plan = planChannelRemoval(rig.source.state(), bus);
    REQUIRE(plan.allowed());
    CHECK(plan.bus);
    CHECK(plan.needsConfirm);
    CHECK(plan.sendCount == 2);
    CHECK(plan.confirmDetail.find("2 env") == 0);

    // El audio procesa antes de la baja (el dispositivo simulado entrega bloques en su propio hilo).
    auto* sim = rig.sim.load();
    REQUIRE(sim != nullptr);
    const auto blocksBefore = sim->blocksProcessed();
    REQUIRE(rig.waitFor([&] { return sim->blocksProcessed() >= blocksBefore + 8; }));

    REQUIRE(rig.source.removeChannel(bus) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return viewOf(rig.source.state(), bus) == nullptr; }));

    // Estado proyectado: sin el bus y sin los envios que le llegaban; el envio al otro bus se queda.
    const auto& st = rig.source.state();
    CHECK(st.channels.size() == baseChannels);
    CHECK(viewOf(st, ChannelId{1})->sends.size() == 1);
    CHECK(viewOf(st, ChannelId{2})->sends.empty());
    CHECK(viewOf(st, otherBus)->sendSources == std::vector<ChannelId>{ChannelId{1}});
    CHECK_FALSE(rig.source.chainState(bus).valid);

    // Estado crudo del motor: lo mismo, sin envios colgando.
    const auto raw = rig.rawState();
    CHECK_FALSE(raw["channels"].contains(toString(bus)));
    CHECK(rawSendsTo(raw, toString(bus)) == 0);
    CHECK(rawSendsTo(raw, toString(otherBus)) == 1);

    // El audio sigue: el dispositivo continua abierto y procesa bloques con el grafo nuevo.
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    CHECK(raw["engine"]["audio"]["state"] == "running");
    const auto blocksAfterRemoval = sim->blocksProcessed();
    CHECK(rig.waitFor([&] { return sim->blocksProcessed() >= blocksAfterRemoval + 16; }));
    CHECK(rig.source.state().io.engine == EngineState::Running);
    CHECK(rig.source.state().io.lastError.empty());

    // Quitar lo que ya no existe: el motor lo dice y no pasa nada mas.
    CHECK(rig.source.removeChannel(bus) == CommandResult::NotFound);
}

TEST_CASE("ws090 protocol: SHOW bloquea la baja en la UI y en el motor, y los canales 1 a 4 ya no son fijos",
          "[ws090][protocol][show]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    const ChannelId otherBus{5};
    REQUIRE(viewOf(rig.source.state(), otherBus) != nullptr);

    // WS-197: ch1 a ch4 se quitan como cualquier otro.
    for (const std::uint32_t n : {1u, 2u, 3u, 4u})
    {
        const auto plan = planChannelRemoval(rig.source.state(), ChannelId{n});
        CHECK(plan.allowed());
    }
    CHECK(planChannelRemoval(rig.source.state(), otherBus).allowed());

    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    const auto plan = planChannelRemoval(rig.source.state(), otherBus);
    CHECK(plan.block == RemoveBlock::ShowMode);
    CHECK(rig.source.removeChannel(otherBus) == CommandResult::Locked);
    CHECK(viewOf(rig.source.state(), otherBus) != nullptr);

    REQUIRE(rig.source.setShowMode(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().showMode; }));
    CHECK(planChannelRemoval(rig.source.state(), otherBus).allowed());
}
