// WS-162: Cadena con routing libre, fase 1 (datos). Deteccion de bucles, bus con plugin y
// envio en una orden, y lo mismo en el MockEngine. Logica pura, sin JUCE. Nombres de TEST_CASE solo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdio>
#include <limits>
#include <string>

using namespace chain_test;

namespace
{
PluginRef reverbRef()
{
    PluginRef r;
    r.format = PluginFormatId::Vst3;
    r.uid = "uid-reverb-plate";
    r.name = "Reverb plate";
    r.vendor = "Fabricante";
    return r;
}

/// ch1 Voz, ch2 Bajo, ch3 Bus FX, ch4 Guitarra + ch5 "Delay" (bus). ch3 -> ch5 ya enviado.
std::unique_ptr<MockEngine> engineWithTwoBuses()
{
    auto e = makeEngine();
    REQUIRE(e->addBus("Delay", 2) == CommandResult::Ok);
    REQUIRE(e->addSend(ch(3), SendTarget::toBus(ch(5)), false) == CommandResult::Ok);
    return e;
}
} // namespace

TEST_CASE("ws162 destinations: a send that would close a loop A to B to A is detected and the mock rejects it",
          "[ws162]")
{
    auto e = engineWithTwoBuses(); // ch3 -> ch5
    const auto rack = e->state();

    CHECK(sendWouldLoop(rack, ch(5), ch(3)));
    CHECK(sendWouldLoop(rack, ch(5), ch(5)));
    CHECK_FALSE(sendWouldLoop(rack, ch(3), ch(5)));
    CHECK_FALSE(sendWouldLoop(rack, ch(1), ch(3)));

    // El motor simulado lo rechaza igual.
    CHECK(e->addSend(ch(5), SendTarget::toBus(ch(3)), false) == CommandResult::Invalid);
}

TEST_CASE("ws162 proposedBusName: reverb family or the plugin name, never repeated", "[ws162]")
{
    auto e = makeEngine();
    const auto& rack = e->state();
    CHECK(proposedBusName(rack, PluginFamily::Reverb, "Valhalla VintageVerb") == "Reverb");
    CHECK(proposedBusName(rack, PluginFamily::DelayMod, "EchoBoy") == "EchoBoy");
    CHECK(proposedBusName(rack, PluginFamily::Other, "") == "Bus");
    CHECK(proposedBusName(rack, PluginFamily::Dynamics, "Voz") == "Voz 2"); // ya hay un canal «Voz»
    REQUIRE(e->addBus("Reverb", 2) == CommandResult::Ok);
    CHECK(proposedBusName(e->state(), PluginFamily::Reverb, "x") == "Reverb 2");
}

TEST_CASE("ws162 mock: addSend with initial level and mute, and the old overload keeps 0 dB", "[ws162]")
{
    auto e = makeEngine();
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(ch(3)), false, kNewSendClosedDb, false) == CommandResult::Ok);
    REQUIRE(e->addSend(ch(2), SendTarget::toBus(ch(3)), true, -6.0f, true) == CommandResult::Ok);
    REQUIRE(e->addSend(ch(4), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    const auto& st = e->state();
    CHECK(viewOf(st, ch(1))->sends[0].gainDb == kNewSendClosedDb);
    CHECK(viewOf(st, ch(1))->sends[0].toBus == ch(3));
    CHECK_FALSE(viewOf(st, ch(1))->sends[0].mute);
    CHECK(viewOf(st, ch(2))->sends[0].gainDb == -6.0f);
    CHECK(viewOf(st, ch(2))->sends[0].mute);
    CHECK(viewOf(st, ch(2))->sends[0].pre);
    CHECK(viewOf(st, ch(4))->sends[0].gainDb == 0.0f);
    CHECK(e->chainState(ch(1)).sends[0].gainDb == kNewSendClosedDb);
    CHECK(kNewSendClosedDb == kMinDb);
    // Un valor no finito se rechaza y no cambia nada.
    CHECK(e->addSend(ch(1), SendTarget::toBus(ch(3)), false, std::numeric_limits<float>::infinity(), false) ==
          CommandResult::Invalid);
    CHECK(viewOf(e->state(), ch(1))->sends.size() == 1);
}

TEST_CASE("ws162 mock: setSendTarget keeps id level mute and tap, rejects loops, and SHOW locks it", "[ws162]")
{
    auto e = engineWithTwoBuses();
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(ch(3)), true, -12.0f, true) == CommandResult::Ok);
    const auto node = viewOf(e->state(), ch(1))->sends[0].id;

    REQUIRE(e->setSendTarget(ch(1), node, SendTarget::toBus(ch(5))) == CommandResult::Ok);
    const auto& send = viewOf(e->state(), ch(1))->sends[0];
    CHECK(send.id == node);
    CHECK(send.toBus == ch(5));
    CHECK(send.gainDb == -12.0f);
    CHECK(send.mute);
    CHECK(send.pre);
    CHECK(send.text.find("Delay") != std::string::npos);
    CHECK(e->setSendTarget(ch(1), node, SendTarget::toBus(ch(5))) == CommandResult::NoChange);

    // Un envio de Bus FX a Delay existe: cambiar su destino a si mismo o dar un bucle es Invalid y no toca nada.
    const auto fxSend = viewOf(e->state(), ch(3))->sends[0].id;
    CHECK(e->setSendTarget(ch(3), fxSend, SendTarget::toBus(ch(3))) == CommandResult::Invalid);
    CHECK(e->setSendTarget(ch(1), node, SendTarget::toBus(ch(2))) == CommandResult::Invalid); // ch2 no es un bus
    CHECK(e->setSendTarget(ch(1), node, SendTarget{}) == CommandResult::Invalid);
    CHECK(e->setSendTarget(ch(1), node, SendTarget::toBus(ch(99))) == CommandResult::NotFound);
    CHECK(e->setSendTarget(ch(1), makeNodeId(NodeSpace::Host, 99), SendTarget::toBus(ch(3))) ==
          CommandResult::NotFound);
    CHECK(e->setSendTarget(ch(99), node, SendTarget::toBus(ch(3))) == CommandResult::NotFound);
    // A una key de otro canal: cambia el destino a un plugin y conserva el resto.
    REQUIRE(e->setSendTarget(ch(1), node, SendTarget::toSidechain(pl(3))) == CommandResult::Ok);
    CHECK(viewOf(e->state(), ch(1))->sends[0].toSidechain == pl(3));
    CHECK_FALSE(viewOf(e->state(), ch(1))->sends[0].toBus.isValid());
    CHECK(viewOf(e->state(), ch(1))->sends[0].gainDb == -12.0f);
    // Bucle por bus: ch3 ya envia a ch5; que ch5 envie a ch3 cerraria el ciclo.
    REQUIRE(e->addSend(ch(5), SendTarget::toBus(ch(3)), false) == CommandResult::Invalid);

    REQUIRE(e->setShowMode(true) == CommandResult::Ok);
    CHECK(e->setSendTarget(ch(1), node, SendTarget::toBus(ch(3))) == CommandResult::Locked);
    CHECK(e->setSendLevel(ch(1), node, -3.0f, false) == CommandResult::Ok); // nivel y mute valen en SHOW
}

TEST_CASE("ws162 mock: addBusWithPlugin creates bus plugin and send in one step with the sender's output", "[ws162]")
{
    auto e = makeEngine();
    const auto channelsBefore = e->state().channels.size();
    BusWithPluginRequest req;
    req.name = "Reverb";
    req.plugin = reverbRef();
    req.from = ch(2); // Bajo: sale por la 2
    REQUIRE(e->addBusWithPlugin(req) == CommandResult::Ok);
    const auto& st = e->state();
    REQUIRE(st.channels.size() == channelsBefore + 1);
    const auto& bus = st.channels.back();
    CHECK(bus.bus);
    CHECK(bus.name == "Reverb");
    CHECK(bus.out == std::vector<int>{2}); // la del canal que envia
    REQUIRE(bus.slots.size() == 1);
    CHECK(bus.slots[0].label == "Reverb plate");
    const auto& sends = viewOf(st, ch(2))->sends;
    REQUIRE(sends.size() == 1);
    CHECK(sends[0].toBus == bus.id);
    CHECK_FALSE(sends[0].pre);                  // post-fader (D6)
    CHECK(sends[0].gainDb == kNewSendClosedDb); // cerrado (D6)
    CHECK_FALSE(sends[0].mute);

    // Sin plugin: bus vacio, con el envio igualmente; mono y pre-fader con nivel dado.
    BusWithPluginRequest empty;
    empty.name = "Vacio";
    empty.width = 1;
    empty.from = ch(1);
    empty.pre = true;
    empty.gainDb = -3.0f;
    REQUIRE(e->addBusWithPlugin(empty) == CommandResult::Ok);
    CHECK(e->state().channels.back().slots.empty());
    CHECK(viewOf(e->state(), ch(1))->sends.back().pre);
    CHECK(viewOf(e->state(), ch(1))->sends.back().gainDb == -3.0f);
}

TEST_CASE("ws162 mock: addBusWithPlugin is all or nothing and respects Free limits and SHOW", "[ws162]")
{
    BusWithPluginRequest req;
    req.name = "Reverb";
    req.plugin = reverbRef();
    req.from = ch(1);

    auto free = makeEngine(kReferenceLimits); // 4 canales y 5 plugins: no cabe nada
    const auto before = free->state();
    CHECK(free->addBusWithPlugin(req) == CommandResult::LimitReached);
    CHECK(free->state().channels.size() == before.channels.size());
    CHECK(viewOf(free->state(), ch(1))->sends.empty());

    auto noPlugins = makeEngine(EditionLimits{10, 5, 1}); // cabe el canal, no el plugin: no queda un bus a medias
    CHECK(noPlugins->addBusWithPlugin(req) == CommandResult::LimitReached);
    CHECK(noPlugins->state().channels.size() == 4);
    req.plugin.reset(); // pero un bus vacio si cabe
    CHECK(noPlugins->addBusWithPlugin(req) == CommandResult::Ok);
    CHECK(noPlugins->state().channels.size() == 5);

    auto e = makeEngine();
    req.plugin = reverbRef();
    BusWithPluginRequest bad = req;
    bad.name.clear();
    CHECK(e->addBusWithPlugin(bad) == CommandResult::Invalid);
    bad = req;
    bad.width = 3;
    CHECK(e->addBusWithPlugin(bad) == CommandResult::Invalid);
    bad = req;
    bad.from = ch(99);
    CHECK(e->addBusWithPlugin(bad) == CommandResult::NotFound);
    CHECK(e->state().channels.size() == 4);

    REQUIRE(e->setShowMode(true) == CommandResult::Ok);
    CHECK(e->addBusWithPlugin(req) == CommandResult::Locked);
    CHECK(e->state().channels.size() == 4);
}

TEST_CASE("ws162 show policy: changing a send target is structural", "[ws162]")
{
    CHECK(isLockedByShowMode(RackCommand::SetSendTarget));
    CHECK_FALSE(ShowModePolicy{true}.isAllowed(RackCommand::SetSendTarget));
    CHECK(ShowModePolicy{false}.isAllowed(RackCommand::SetSendTarget));
    CHECK(ShowModePolicy{true}.isAllowed(RackCommand::SetSendLevel));
}

// Demostracion de uso real (08-funcionamiento.log): las funciones sobre una sesion de ejemplo, con la salida impresa.
TEST_CASE("ws162 demo: real use of the pure functions and the mock source on an example session", "[ws162][demo]")
{
    auto e = makeEngine();
    REQUIRE(e->addBus("Delay", 2) == CommandResult::Ok);
    REQUIRE(e->addSend(ch(3), SendTarget::toBus(ch(5)), false) == CommandResult::Ok);
    BusWithPluginRequest req;
    req.name = proposedBusName(e->state(), PluginFamily::Reverb, "Reverb plate");
    req.plugin = reverbRef();
    req.from = ch(2);
    std::printf("proposedBusName(Reverb) = \"%s\"\n", req.name.c_str());
    std::printf("addBusWithPlugin(from=ch2, gain=%.0f dB, post) -> result %d\n", static_cast<double>(req.gainDb),
                static_cast<int>(e->addBusWithPlugin(req)));
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(ch(6)), true, -12.0f, false) == CommandResult::Ok);
    const auto& rack = e->state();
    for (const auto& c : rack.channels)
    {
        std::printf("canal ch%u \"%s\"%s out=[", c.id.value, c.name.c_str(), c.bus ? " (bus)" : "");
        for (const int o : c.out)
            std::printf("%d ", o);
        std::printf("] envios:");
        for (const auto& s : c.sends)
            std::printf(" {%s gain=%.1f mute=%d pre=%d}", s.text.c_str(), static_cast<double>(s.gainDb), s.mute, s.pre);
        std::printf("\n");
    }
    const auto sendId = viewOf(rack, ch(1))->sends[0].id;
    std::printf("\nsetSendTarget(ch1, send, ch5) -> %d\n",
                static_cast<int>(e->setSendTarget(ch(1), sendId, SendTarget::toBus(ch(5)))));
    const auto moved = viewOf(e->state(), ch(1))->sends[0];
    std::printf("  tras mover: id igual=%d destino=\"%s\" gain=%.1f pre=%d\n", moved.id == sendId, moved.text.c_str(),
                static_cast<double>(moved.gainDb), moved.pre);
    CHECK(moved.id == sendId);
}

// WS-212: cobertura del texto de motivos vivos que sólo ejercían los tests borrados de destinos de envío.
TEST_CASE("ws212 reasons: the loop reason names both channels", "[ws212][logic]")
{
    auto e = engineWithTwoBuses(); // ch3 Bus FX -> ch5 Delay
    // Desde Delay, la fila de Bus FX cerraria ch5 -> ch3 -> ch5.
    const auto rows = channelSendRows(e->state(), ch(5), false);
    const auto it = std::find_if(rows.begin(), rows.end(), [](const SendRow& r) { return r.bus == ch(3); });
    REQUIRE(it != rows.end());
    CHECK(it->locked);
    CHECK(it->lockedReason.find("bucle") != std::string::npos);
    CHECK(it->lockedReason.find("Bus FX") != std::string::npos);
    CHECK(it->lockedReason.find("Delay") != std::string::npos);
}

TEST_CASE("ws212 reasons: the Free reason of the new group entry says how many channels there are", "[ws212][logic]")
{
    auto session = makeSession();
    auto limits = EditionLimits::unlimited();
    limits.channels = static_cast<int>(session.channels.size());
    MockEngine engine(session, limits);
    const auto entries = goesToEntries(engine.state(), ch(1), false);
    const auto it =
        std::find_if(entries.begin(), entries.end(), [](const RouteEntry& r) { return r.id == "group:new"; });
    REQUIRE(it != entries.end());
    CHECK(it->dimmed);
    const auto n = std::to_string(session.channels.size());
    CHECK(it->reason == "Edici\xC3\xB3n Free: ya hay " + n + " de " + n + " canales");
}
