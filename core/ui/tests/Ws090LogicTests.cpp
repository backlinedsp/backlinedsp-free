// WS-090: quitar buses y canales desde la app. Logica pura (plan de baja, textos, canales base, SHOW) y el motor
// simulado (poda de envios y cables). Sin JUCE. Nombres de TEST_CASE solo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/RemoveLogic.h"

#include <catch2/catch_test_macros.hpp>

using namespace chain_test;

namespace
{
/// Sesion de prueba mas dos canales extra (ch5, ch6) y un bus vacio (ch7).
std::unique_ptr<MockEngine> extendedEngine()
{
    auto e = makeEngine();
    REQUIRE(e->addChannel("Extra A") == CommandResult::Ok);
    REQUIRE(e->addChannel("Extra B") == CommandResult::Ok);
    REQUIRE(e->addBus("Bus vacio", 2) == CommandResult::Ok);
    return e;
}
} // namespace

TEST_CASE("ws090 logic: joinNames separa con comas y una y final", "[ws090][logic]")
{
    CHECK(joinNames({}) == "");
    CHECK(joinNames({"Voz"}) == "Voz");
    CHECK(joinNames({"Voz", "Bajo"}) == "Voz y Bajo");
    CHECK(joinNames({"Voz", "Bajo", "Voz"}) == "Voz, Bajo y Voz");
}

TEST_CASE("ws090 logic: un bus con envios pide confirmacion y nombra a quien envia", "[ws090][logic]")
{
    auto e = extendedEngine();
    const ChannelId bus = e->state().channels.back().id;
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(bus), false) == CommandResult::Ok);
    REQUIRE(e->addSend(ch(2), SendTarget::toBus(bus), true) == CommandResult::Ok);
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(bus), true) == CommandResult::Ok);

    const auto plan = planChannelRemoval(e->state(), bus);
    CHECK(plan.allowed());
    CHECK(plan.bus);
    CHECK(plan.actionText == "Quitar bus");
    CHECK(plan.doneText == "Bus quitado");
    CHECK(plan.needsConfirm);
    CHECK(plan.sendCount == 3);
    CHECK(plan.confirmTitle == "\xC2\xBFQuitar el bus Bus vacio?");
    CHECK(plan.confirmDetail == "3 env\xC3\xADos de Voz, Voz y Bajo se quitar\xC3\xA1n.");

    const auto entries = removeConfirmEntries(plan);
    REQUIRE(entries.size() == 2);
    CHECK(entries[0].id == "remove-keep");
    CHECK(entries[1].id == "remove-confirm");
    CHECK(entries[1].text == "Quitar bus");
}

TEST_CASE("ws090 logic: sin envios ni plugins la baja es directa y un solo envio va en singular", "[ws090][logic]")
{
    auto e = extendedEngine();
    const ChannelId bus = e->state().channels.back().id;
    auto plan = planChannelRemoval(e->state(), bus);
    CHECK(plan.allowed());
    CHECK_FALSE(plan.needsConfirm);
    CHECK(plan.confirmDetail.empty());

    REQUIRE(e->addSend(ch(2), SendTarget::toBus(bus), false) == CommandResult::Ok);
    plan = planChannelRemoval(e->state(), bus);
    CHECK(plan.needsConfirm);
    CHECK(plan.confirmDetail == "1 env\xC3\xADo de Bajo se quitar\xC3\xA1.");

    // El bus de la sesion lleva un plugin: tambien se avisa de que se descarga.
    const auto withPlugin = planChannelRemoval(e->state(), ch(3));
    CHECK(withPlugin.needsConfirm);
    CHECK(withPlugin.confirmDetail == "1 plugin se descargar\xC3\xA1.");
}

TEST_CASE("ws090 logic: los cables key hacia la entrada de otro canal tambien se avisan", "[ws090][logic]")
{
    auto s = makeSession();
    ChannelModel extra = makeChannel(5, "Extra A", 4, 4);
    s.channels.push_back(extra);
    ChannelModel extra2 = makeChannel(6, "Extra B", 5, 5);
    s.channels.push_back(extra2);
    s.nextId.ch = 7;
    // ch1 lee la entrada de ch6 como key: link(OtherIn ch6 -> pl1 key).
    s.channels[0].routing = {link(epIn(), epPlugin(1)), link(epPlugin(1), epPlugin(2)), link(epPlugin(2), epPre()),
                             link(epOther(6), epPlugin(2), InputPort::Sidechain)};
    MockEngine e(s, EditionLimits::unlimited());
    const auto* view = viewOf(e.state(), ch(6));
    REQUIRE(view != nullptr);
    CHECK(view->keySources == std::vector<ChannelId>{ch(1)});
    const auto plan = planChannelRemoval(e.state(), ch(6));
    CHECK(plan.allowed());
    CHECK(plan.actionText == "Quitar canal");
    CHECK(plan.needsConfirm);
    CHECK(plan.confirmDetail == "1 cable key de Voz se quitar\xC3\xA1.");
}

TEST_CASE("ws090 logic: cualquier canal se puede quitar, tambien los cuatro primeros (WS-197)", "[ws090][logic][ws197]")
{
    auto e = extendedEngine();
    for (const std::uint32_t n : {1u, 2u, 4u, 5u, 6u})
    {
        const auto plan = planChannelRemoval(e->state(), ch(n));
        CHECK(plan.allowed());
        CHECK(plan.block == RemoveBlock::None);
        CHECK(plan.blockReason.empty());
        CHECK_FALSE(channelMenuEntries(plan).front().dimmed);
        CHECK(channelMenuEntries(plan).front().id == "remove-channel");
    }
    // Con plugins sigue pidiendo confirmacion.
    CHECK(planChannelRemoval(e->state(), ch(1)).needsConfirm);

    CHECK(planChannelRemoval(e->state(), ch(99)).block == RemoveBlock::NotFound);
}

TEST_CASE("ws090 logic: el modo SHOW bloquea la baja con su motivo y el motor la rechaza", "[ws090][logic][show]")
{
    auto e = extendedEngine();
    const ChannelId bus = e->state().channels.back().id;
    REQUIRE(e->setShowMode(true) == CommandResult::Ok);
    const auto plan = planChannelRemoval(e->state(), bus);
    CHECK_FALSE(plan.allowed());
    CHECK(plan.block == RemoveBlock::ShowMode);
    CHECK(plan.blockReason.find("SHOW") != std::string::npos);
    CHECK(channelMenuEntries(plan).front().dimmed);
    CHECK(e->removeChannel(bus) == CommandResult::Locked);
    CHECK(isLockedByShowMode(RackCommand::RemoveChannel));
    REQUIRE(e->setShowMode(false) == CommandResult::Ok);
    CHECK(planChannelRemoval(e->state(), bus).allowed());
}

TEST_CASE("ws090 logic: tras quitar, la Cadena vuelve al canal anterior o al siguiente si era el primero",
          "[ws090][logic]")
{
    auto e = extendedEngine();
    CHECK(channelAfterRemoval(e->state(), e->state().channels.back().id) ==
          e->state().channels[e->state().channels.size() - 2].id);
    CHECK(channelAfterRemoval(e->state(), ch(1)) == ch(2));
    CHECK(channelAfterRemoval(e->state(), ch(3)) == ch(2));
    RackState empty;
    CHECK_FALSE(channelAfterRemoval(empty, ch(1)).isValid());
}

TEST_CASE("ws090 mock: quitar un bus se lleva sus envios y su plan desaparece del estado", "[ws090][mock]")
{
    auto e = extendedEngine();
    const ChannelId bus = e->state().channels.back().id;
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(bus), false) == CommandResult::Ok);
    REQUIRE(e->addSend(ch(2), SendTarget::toBus(bus), false) == CommandResult::Ok);
    REQUIRE(e->addSend(ch(2), SendTarget::toBus(ch(3)), false) == CommandResult::Ok); // este se queda
    REQUIRE(viewOf(e->state(), bus)->sendSources.size() == 2);

    const auto before = e->state().channels.size();
    REQUIRE(e->removeChannel(bus) == CommandResult::Ok);
    CHECK(e->state().channels.size() == before - 1);
    CHECK(viewOf(e->state(), bus) == nullptr);
    CHECK(viewOf(e->state(), ch(1))->sends.empty());
    REQUIRE(viewOf(e->state(), ch(2))->sends.size() == 1); // el envio al otro bus sigue
    CHECK(viewOf(e->state(), ch(3))->sendSources == std::vector<ChannelId>{ch(2)});
    CHECK(e->chainState(bus).valid == false);
    CHECK(e->removeChannel(bus) == CommandResult::NotFound);
}
