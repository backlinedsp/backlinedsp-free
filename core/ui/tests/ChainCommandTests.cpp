// WS-044: comandos de la vista Cadena en IRackSource/MockEngine (conectar, envios, nodos, bus, volver a cadena) y su
// relacion con el modo SHOW. Nombres solo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainState.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>

using namespace chain_test;

namespace
{
ChannelShape shapeOf(const MockEngine& e, ChannelId id)
{
    const auto* v = viewOf(e.state(), id);
    REQUIRE(v != nullptr);
    return v->shape;
}
} // namespace

TEST_CASE("Cadena: desconectar y reconectar mantiene el RackState.shape al dia", "[chain][commands]")
{
    auto e = makeEngine();
    CHECK(shapeOf(*e, ch(2)) == ChannelShape::Linear);

    // Quitar el cable in -> pl3 lo deja huerfano: ya no es una cadena.
    REQUIRE(e->disconnect(ch(2), epIn(), epPlugin(3), InputPort::Main) == CommandResult::Ok);
    CHECK(shapeOf(*e, ch(2)) == ChannelShape::NotAChain);
    CHECK(viewOf(e->state(), ch(2))->shapeReason == "conexiones libres");
    CHECK(e->chainState(ch(2)).freeForm);

    // Volver a conectar lo deja lineal, pero sigue en forma libre hasta "volver a cadena".
    REQUIRE(e->connect(ch(2), epIn(), epPlugin(3), InputPort::Main) == CommandResult::Ok);
    CHECK(shapeOf(*e, ch(2)) == ChannelShape::Linear);
    CHECK(e->chainState(ch(2)).canReturnToLinear);
    CHECK(e->connect(ch(2), epIn(), epPlugin(3), InputPort::Main) == CommandResult::NoChange);
    CHECK(e->disconnect(ch(2), epIn(), epPlugin(4), InputPort::Main) == CommandResult::NotFound);

    // Un routing vacio significa "forma lineal": la ultima conexion de un canal no se puede quitar.
    CHECK(e->disconnect(ch(4), epIn(), epPre(), InputPort::Main) == CommandResult::Invalid);
    CHECK_FALSE(e->chainState(ch(4)).freeForm);
}

TEST_CASE("Cadena: un ciclo se rechaza, tambien el que pasa por otros canales", "[chain][commands]")
{
    auto e = makeEngine();
    // pl3 -> pl4 ya esta en la cadena: pl4 -> pl3 cerraria un ciclo.
    CHECK(e->connect(ch(2), epPlugin(4), epPlugin(3), InputPort::Main) == CommandResult::Invalid);
    CHECK(shapeOf(*e, ch(2)) == ChannelShape::Linear);
    CHECK_FALSE(e->chainState(ch(2)).freeForm); // un comando rechazado deja el estado intacto

    // ch1 -> key de pl3 (ch2) y ch2 -> key de pl1 (ch1): ciclo entre canales.
    REQUIRE(e->addSend(ch(1), SendTarget::toSidechain(pl(3)), false) == CommandResult::Ok);
    CHECK(e->addSend(ch(2), SendTarget::toSidechain(pl(1)), false) == CommandResult::Invalid);
    CHECK(e->state().channels[1].sends.empty());
}

TEST_CASE("Cadena: extremos inexistentes dan NotFound y los incoherentes Invalid", "[chain][commands]")
{
    auto e = makeEngine();
    CHECK(e->connect(ch(99), epIn(), epPlugin(3), InputPort::Main) == CommandResult::NotFound);
    CHECK(e->connect(ch(2), epIn(), epPlugin(77), InputPort::Main) == CommandResult::NotFound);
    CHECK(e->connect(ch(2), epIn(), epPlugin(1), InputPort::Main) == CommandResult::NotFound); // pl1 es de ch1
    CHECK(e->connect(ch(2), epOther(99), epPlugin(3), InputPort::Sidechain) == CommandResult::NotFound);
    CHECK(e->connect(ch(2), epIn(), epNode(5), InputPort::Main) == CommandResult::NotFound);
    CHECK(e->connect(ch(2), epPre(), epPlugin(3), InputPort::Main) ==
          CommandResult::Invalid); // el pre no es una salida
    CHECK(e->connect(ch(2), epIn(), epIn(), InputPort::Main) == CommandResult::Invalid);
    CHECK(e->connect(ch(2), epPlugin(3), epPlugin(3), InputPort::Main) == CommandResult::Invalid);
    CHECK(e->connect(ch(2), epIn(), epPre(), InputPort::Sidechain) == CommandResult::Invalid); // key solo a plugins
}

TEST_CASE("Cadena: una key solo entra en un plugin que tiene bus de sidechain", "[chain][commands]")
{
    auto s = makeSession();
    s.plugins[2].sidechainChannels = 0; // pl3: se sabe que no tiene bus
    s.plugins[3].sidechainChannels = 2; // pl4: tiene
    MockEngine e(s, EditionLimits::unlimited());
    CHECK(e.connect(ch(2), epOther(1), epPlugin(3), InputPort::Sidechain) == CommandResult::Invalid);
    CHECK(e.addSend(ch(1), SendTarget::toSidechain(pl(3)), false) == CommandResult::Invalid);
    CHECK(e.connect(ch(2), epOther(1), epPlugin(4), InputPort::Sidechain) == CommandResult::Ok);
    CHECK(shapeOf(e, ch(2)) == ChannelShape::SidechainRouting);
    const auto st = e.chainState(ch(2));
    CHECK(st.findNode(plNode(4))->badge.find("KEY") == 0);
    // Sin dato (nullopt) se permite: el motor real lo confirmara al preparar el plugin.
    CHECK(e.addSend(ch(1), SendTarget::toSidechain(pl(5)), true) == CommandResult::Ok);
}

TEST_CASE("Cadena: envios a un bus", "[chain][commands]")
{
    auto e = makeEngine();
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    REQUIRE(e->addSend(ch(2), SendTarget::toBus(ch(3)), true) == CommandResult::Ok);
    const auto* v1 = viewOf(e->state(), ch(1));
    REQUIRE(v1->sends.size() == 1);
    CHECK(v1->sends[0].text == "\xE2\x86\x92 Bus FX");
    CHECK(shapeOf(*e, ch(1)) == ChannelShape::Linear);                            // un envio no rompe la forma lineal
    CHECK(e->chainState(ch(3)).nodes.size() > e->chainState(ch(4)).nodes.size()); // el bus ve los dos envios entrar

    CHECK(e->addSend(ch(1), SendTarget::toBus(ch(2)), false) == CommandResult::Invalid); // ch2 no es un bus
    CHECK(e->addSend(ch(3), SendTarget::toBus(ch(3)), false) == CommandResult::Invalid); // a si mismo
    CHECK(e->addSend(ch(1), SendTarget::toBus(ch(99)), false) == CommandResult::NotFound);
    CHECK(e->addSend(ch(99), SendTarget::toBus(ch(3)), false) == CommandResult::NotFound);
    CHECK(e->addSend(ch(1), SendTarget{}, false) == CommandResult::Invalid);             // sin destino
    CHECK(e->addSend(ch(1), SendTarget{ch(3), pl(3)}, false) == CommandResult::Invalid); // dos destinos
    CHECK(e->addSend(ch(1), SendTarget::toSidechain(pl(77)), false) == CommandResult::NotFound);

    const auto sendId = e->chainState(ch(1)).sends.front().id;
    CHECK(e->removeSend(ch(1), sendId) == CommandResult::Ok);
    CHECK(viewOf(e->state(), ch(1))->sends.empty());
    CHECK(e->removeSend(ch(1), sendId) == CommandResult::NotFound);
}

TEST_CASE("Cadena: el nivel de un envio sigue operativo con SHOW y el resto del routing no", "[chain][commands]")
{
    auto e = makeEngine();
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    REQUIRE(e->addSumNode(ch(2)) == CommandResult::Ok);
    const auto sendId = e->chainState(ch(1)).sends.front().id;
    const auto sumId = makeNodeId(NodeSpace::Host, 2); // nd1 fue el envio

    REQUIRE(e->setShowMode(true) == CommandResult::Ok);
    CHECK(e->setSendLevel(ch(1), sendId, -9.0f, true) == CommandResult::Ok);
    const auto sv = e->chainState(ch(1)).sends.front();
    CHECK(sv.gainDb == -9.0f);
    CHECK(sv.mute);
    CHECK(e->setSendLevel(ch(1), sendId, -9.0f, true) == CommandResult::NoChange);

    CHECK(e->connect(ch(2), epIn(), epNode(2), InputPort::Main) == CommandResult::Locked);
    CHECK(e->disconnect(ch(2), epIn(), epPlugin(3), InputPort::Main) == CommandResult::Locked);
    CHECK(e->addSumNode(ch(2)) == CommandResult::Locked);
    CHECK(e->removeHostNode(ch(2), sumId) == CommandResult::Locked);
    CHECK(e->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Locked);
    CHECK(e->removeSend(ch(1), sendId) == CommandResult::Locked);
    CHECK(e->addBus("Otro", 2) == CommandResult::Locked);
    CHECK(e->toLinear(ch(2)) == CommandResult::Locked);

    for (const auto c : {RackCommand::Connect, RackCommand::Disconnect, RackCommand::AddSumNode,
                         RackCommand::RemoveHostNode, RackCommand::AddSend, RackCommand::RemoveSend,
                         RackCommand::AddBus, RackCommand::ToLinear, RackCommand::SetSendPre})
        CHECK(isLockedByShowMode(c));
    CHECK_FALSE(isLockedByShowMode(RackCommand::SetSendLevel));
}

TEST_CASE("Cadena: nodos Sum propios", "[chain][commands]")
{
    auto e = makeEngine();
    REQUIRE(e->addSumNode(ch(2)) == CommandResult::Ok);
    const auto st = e->chainState(ch(2));
    CHECK(st.shape == ChannelShape::HostNodes);
    CHECK(shapeOf(*e, ch(2)) == ChannelShape::HostNodes);
    const auto sum = makeNodeId(NodeSpace::Host, 1);
    REQUIRE(st.findNode(sum) != nullptr);
    CHECK(st.findNode(sum)->kind == ChainNodeKind::Sum);

    // Se conecta como cualquier nodo y quitarlo se lleva sus cables.
    CHECK(e->connect(ch(2), epPlugin(3), epNode(1), InputPort::Main) == CommandResult::Ok);
    CHECK(e->connect(ch(2), epNode(1), epPre(), InputPort::Main) == CommandResult::Ok);
    CHECK(e->chainState(ch(2)).edges.size() == 7); // 3 de la cadena + 2 nuevos + pre -> trim -> salida
    REQUIRE(e->removeHostNode(ch(2), sum) == CommandResult::Ok);
    const auto after = e->chainState(ch(2));
    CHECK(after.findNode(sum) == nullptr);
    CHECK(after.shape == ChannelShape::Linear); // los cables de la cadena original siguen ahi
    CHECK(e->removeHostNode(ch(2), sum) == CommandResult::NotFound);
    CHECK(e->removeHostNode(ch(2), plNode(3)) == CommandResult::NotFound); // un plugin no es un nodo propio
    CHECK(e->removeHostNode(ch(99), sum) == CommandResult::NotFound);
}

TEST_CASE("Cadena: crear un bus cuenta como canal", "[chain][commands]")
{
    auto e = makeEngine();
    const auto before = e->state().channels.size();
    REQUIRE(e->addBus("Reverb", 2) == CommandResult::Ok);
    REQUIRE(e->state().channels.size() == before + 1);
    const auto& bus = e->state().channels.back();
    CHECK(bus.bus);
    CHECK(bus.name == "Reverb");
    CHECK(bus.in.empty());
    CHECK(e->chainState(bus.id).isBus);
    CHECK(e->addBus("", 2) == CommandResult::Invalid);
    CHECK(e->addBus("Mono", 3) == CommandResult::Invalid);

    // Con los limites de referencia (4 canales) la sesion de prueba ya esta llena.
    MockEngine freeEngine(makeSession(), kReferenceLimits);
    CHECK(freeEngine.addBus("Otro", 2) == CommandResult::LimitReached);
}

TEST_CASE("Cadena: volver a cadena solo si el routing es una cadena", "[chain][commands]")
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    MockEngine e(s, EditionLimits::unlimited());
    CHECK(e.toLinear(ch(2)) == CommandResult::Invalid);  // ramas paralelas: no se puede
    CHECK(e.toLinear(ch(1)) == CommandResult::NoChange); // ya es lineal
    CHECK(e.toLinear(ch(99)) == CommandResult::NotFound);

    // Quitar una rama lo deja como cadena: ahora si.
    REQUIRE(e.disconnect(ch(2), epIn(), epPlugin(4), InputPort::Main) == CommandResult::Ok);
    REQUIRE(e.disconnect(ch(2), epPlugin(4), epPre(), InputPort::Main) == CommandResult::Ok);
    CHECK(e.chainState(ch(2)).shape == ChannelShape::NotAChain); // pl4 huerfano
    CHECK(e.toLinear(ch(2)) == CommandResult::Invalid);
    REQUIRE(e.connect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main) == CommandResult::Ok);
    REQUIRE(e.disconnect(ch(2), epPlugin(3), epPre(), InputPort::Main) == CommandResult::Ok);
    REQUIRE(e.connect(ch(2), epPlugin(4), epPre(), InputPort::Main) == CommandResult::Ok);
    CHECK(e.chainState(ch(2)).canReturnToLinear);
    REQUIRE(e.toLinear(ch(2)) == CommandResult::Ok);
    CHECK_FALSE(e.chainState(ch(2)).freeForm);
    CHECK(e.session().channels[1].routing.empty());
    CHECK(e.session().channels[1].chain == std::vector<PluginId>{pl(3), pl(4)});
}

TEST_CASE("Cadena: cada comando avisa al oyente de los canales cuyo grafo cambio", "[chain][commands]")
{
    auto e = makeEngine();
    std::vector<RackChange> changes;
    e->setListener([&](const RackChange& c) { changes.push_back(c); });
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    REQUIRE(changes.size() == 1);
    const auto& c = changes.back();
    CHECK(std::find(c.chains.begin(), c.chains.end(), ch(1)) != c.chains.end());
    CHECK(std::find(c.chains.begin(), c.chains.end(), ch(3)) != c.chains.end()); // el bus tambien cambia su grafo
    REQUIRE(e->setSendLevel(ch(1), e->chainState(ch(1)).sends.front().id, -3.0f, false) == CommandResult::Ok);
    CHECK(std::find(changes.back().chains.begin(), changes.back().chains.end(), ch(1)) != changes.back().chains.end());
    // Un comando rechazado no avisa.
    const auto n = changes.size();
    CHECK(e->connect(ch(2), epPlugin(4), epPlugin(3), InputPort::Main) == CommandResult::Invalid);
    CHECK(changes.size() == n);
}

TEST_CASE("Cadena: quitar un plugin cierra la cadena y limpia envios a su key", "[chain][commands]")
{
    auto e = makeEngine();
    REQUIRE(e->connect(ch(2), epIn(), epPlugin(3), InputPort::Main) == CommandResult::NoChange);
    REQUIRE(e->disconnect(ch(2), epIn(), epPlugin(3), InputPort::Main) == CommandResult::Ok);
    REQUIRE(e->connect(ch(2), epIn(), epPlugin(3), InputPort::Main) == CommandResult::Ok); // forma libre y lineal
    REQUIRE(e->addSend(ch(1), SendTarget::toSidechain(pl(4)), false) == CommandResult::Ok);

    REQUIRE(e->removePlugin(pl(3)) == CommandResult::Ok); // in -> pl3 -> pl4 pasa a in -> pl4
    CHECK(shapeOf(*e, ch(2)) == ChannelShape::Linear);
    CHECK(e->chainState(ch(2)).canReturnToLinear);
    REQUIRE(e->removePlugin(pl(4)) == CommandResult::Ok); // y la key de ch1 desaparece con su destino
    CHECK(viewOf(e->state(), ch(1))->sends.empty());
    CHECK(shapeOf(*e, ch(2)) == ChannelShape::Linear);
}

TEST_CASE("Cadena: el Rack solo edita canales lineales; un grafo es de sololectura", "[chain][commands]")
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    MockEngine e(s, EditionLimits::unlimited());
    CHECK(shapeOf(e, ch(2)) == ChannelShape::Parallel);
    CHECK(e.movePlugin(pl(3), ch(2), 2) == CommandResult::Invalid);
    CHECK(e.movePlugin(pl(1), ch(2), 0) == CommandResult::Invalid); // a un grafo tampoco
    CHECK(e.copyPlugin(pl(1), ch(2), 0) == CommandResult::Invalid);

    // Un canal libre cuyo routing es una cadena se normaliza al editarlo desde el Rack.
    auto s2 = makeSession();
    s2.channels[0].routing = {link(epIn(), epPlugin(1)), link(epPlugin(1), epPlugin(2)), link(epPlugin(2), epPre())};
    MockEngine e2(s2, EditionLimits::unlimited());
    REQUIRE(e2.chainState(ch(1)).freeForm);
    REQUIRE(e2.movePlugin(pl(2), ch(1), 0) == CommandResult::Ok);
    CHECK_FALSE(e2.chainState(ch(1)).freeForm);
    CHECK(e2.session().channels[0].chain == std::vector<PluginId>{pl(2), pl(1)});
    CHECK(shapeOf(e2, ch(1)) == ChannelShape::Linear);
    REQUIRE(e2.addPlugin(ch(1), "Nuevo") == CommandResult::Ok);
    CHECK(shapeOf(e2, ch(1)) == ChannelShape::Linear);
}

// ---- WS-044 (b) -----------------------------------------------------------------------------------------------------

TEST_CASE("Cadena b: setSendPre cambia la toma del envio y actualiza la cadena", "[chain][commands][b]")
{
    auto e = makeEngine();
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    const auto id = e->chainState(ch(1)).sends.front().id;
    CHECK_FALSE(e->chainState(ch(1)).sends.front().pre);

    CHECK(e->setSendPre(ch(1), id, false) == CommandResult::NoChange);
    REQUIRE(e->setSendPre(ch(1), id, true) == CommandResult::Ok);
    CHECK(e->chainState(ch(1)).sends.front().pre);
    // El envio pre-fader nace del nodo Pre: el cable de toma cambia de origen.
    const auto st = e->chainState(ch(1));
    bool fromPre = false;
    for (const auto& edge : st.edges)
        if (edge.from == preNode(1) && edge.to == id)
            fromPre = true;
    CHECK(fromPre);
    REQUIRE(e->setSendPre(ch(1), id, false) == CommandResult::Ok);
    CHECK_FALSE(e->chainState(ch(1)).sends.front().pre);
}

TEST_CASE("Cadena b: setSendPre rechaza lo que no existe y SHOW lo bloquea", "[chain][commands][b]")
{
    auto e = makeEngine();
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    const auto id = e->chainState(ch(1)).sends.front().id;
    CHECK(e->setSendPre(ch(9), id, true) == CommandResult::NotFound);
    CHECK(e->setSendPre(ch(1), makeNodeId(NodeSpace::Host, 99), true) == CommandResult::NotFound);
    REQUIRE(e->setShowMode(true) == CommandResult::Ok);
    CHECK(e->setSendPre(ch(1), id, true) == CommandResult::Locked);
    CHECK_FALSE(e->chainState(ch(1)).sends.front().pre);
    // El nivel, en cambio, sigue operativo.
    CHECK(e->setSendLevel(ch(1), id, -4.0f, false) == CommandResult::Ok);
}

TEST_CASE("Cadena b: una fuente sin setSendPre contesta Unsupported", "[chain][commands][b]")
{
    // El valor por defecto de la interfaz se prueba llamando a la implementacion de la clase base.
    struct Probe
    {
        static CommandResult call(IRackSource& s)
        {
            return s.IRackSource::setSendPre(ChannelId{1}, NodeId{1}, true);
        }
    };
    auto e = makeEngine();
    CHECK(Probe::call(*e) == CommandResult::Unsupported);
}
