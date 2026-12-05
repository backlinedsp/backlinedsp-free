// WS-166 (b): avisos y toma del envío. Lógica pura y motor simulado (MockEngine), sin JUCE: quitar un grupo avisa de
// quién sale por él y a dónde pasará (y el motor simulado aplica la regla D8), el aviso previo de latencia de «Va a»
// (`routeLatencyChanges`) y la toma del envío (`send.set {from}`: textos, opciones, una orden por cambio, lo publicado
// se LEE y no se deduce de `pre`). Nombres de TEST_CASE sólo ASCII (ctest en Windows); etiqueta [ws166b].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/RemoveLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
ChannelModel input(std::uint32_t id, const char* name, int in)
{
    auto c = makeChannel(id, name, in, 0);
    c.out = {1, 2};
    return c;
}

ChannelModel bus(std::uint32_t id, const char* name, BusRole role)
{
    auto c = makeChannel(id, name, 0, 0);
    c.kind = ChannelKind::Bus;
    c.out = {1, 2};
    c.busRole = role;
    return c;
}

const std::string kBateria = "5 Bater\xC3\xAD"
                             "a";

/// 1 Voz, 2 Bombo, 3 Caja, 4 Reverb (bus de efecto), 5 Bateria (grupo), 6 Sala (grupo), todos por Sal 1-2.
std::unique_ptr<MockEngine> drumEngine()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    s.channels = {input(1, "Voz", 1),
                  input(2, "Bombo", 2),
                  input(3, "Caja", 2),
                  bus(4, "Reverb", BusRole::Fx),
                  bus(5,
                      "Bater\xC3\xAD"
                      "a",
                      BusRole::Group),
                  bus(6, "Sala", BusRole::Group)};
    s.nextId.ch = 7;
    s.nextId.pl = 1;
    auto e = std::make_unique<MockEngine>(std::move(s), EditionLimits::unlimited());
    e->simulateDevicePorts(4, 4);
    return e;
}

const ChannelView& view(const MockEngine& e, std::uint32_t id)
{
    const ChannelView* found = nullptr;
    for (const auto& c : e.state().channels)
        if (c.id == ch(id))
            found = &c;
    REQUIRE(found != nullptr);
    return *found;
}

/// Sesión de la toma: la de ChainTestSupport con una unión «⊕» en «Bajo» (in -> pl3 y pl4 -> nd1 -> pre).
SessionModel tapSession()
{
    auto s = makeSession();
    auto& bajo = s.channels[1];
    bajo.nodes.push_back({makeNodeId(NodeSpace::Host, 1), HostNodeKind::Sum});
    bajo.routing = {link(epIn(), epPlugin(3)), link(epIn(), epPlugin(4)), link(epPlugin(3), epNode(1)),
                    link(epPlugin(4), epNode(1)), link(epNode(1), epPre())};
    s.nextId.nd = 2; // nd1 ya es la unión: los envíos nuevos nacen desde nd2
    return s;
}

NodeId sendOf(const MockEngine& e, std::uint32_t channel)
{
    const auto& v = view(e, channel);
    REQUIRE(!v.sends.empty());
    return v.sends.front().id;
}

std::vector<std::string> ids(const std::vector<ChoiceEntry>& entries)
{
    std::vector<std::string> out;
    for (const auto& x : entries)
        out.push_back(x.id);
    return out;
}
} // namespace

// ---- b-CA1: quitar un grupo
// ----------------------------------------------------------------------------------------------

TEST_CASE("ws166b remove plan: removing a group says who goes out through it and where they will go",
          "[ws166b][logic][remove]")
{
    auto e = drumEngine();
    REQUIRE(e->setChannelOutBus(ch(2), ch(5)) == CommandResult::Ok);
    REQUIRE(e->setChannelOutBus(ch(3), ch(5)) == CommandResult::Ok);
    const auto plan = planChannelRemoval(e->state(), ch(5));
    REQUIRE(plan.allowed());
    CHECK(plan.outCount == 2);
    CHECK(plan.outHeirs == "Sal 1-2");
    CHECK(plan.needsConfirm); // antes un grupo sin envíos ni plugins se quitaba sin preguntar
    CHECK(plan.confirmDetail == "Salen por él: 2 Bombo, 3 Caja; pasarán a Sal 1-2.");
    CHECK(plan.confirmTitle.find("Bater") != std::string::npos);
    // Un solo canal: singular.
    REQUIRE(e->setChannelOutBus(ch(3), ch(6)) == CommandResult::Ok);
    const auto one = planChannelRemoval(e->state(), ch(5));
    CHECK(one.outCount == 1);
    CHECK(one.confirmDetail == "Salen por él: 2 Bombo; pasará a Sal 1-2.");
}

TEST_CASE("ws166b remove plan: a group that goes out through another group hands its channels to that group",
          "[ws166b][logic][remove]")
{
    auto e = drumEngine();
    REQUIRE(e->setChannelOutBus(ch(2), ch(5)) == CommandResult::Ok);
    REQUIRE(e->setChannelOutBus(ch(5), ch(6)) == CommandResult::Ok); // Bateria sale sólo por Sala
    const auto plan = planChannelRemoval(e->state(), ch(5));
    CHECK(plan.outHeirs == "6 Sala");
    CHECK(plan.confirmDetail == "Salen por él: 2 Bombo; pasará a 6 Sala.");
    // Con las dos (salida física y grupo) se dicen las dos.
    auto both = e->state();
    for (auto& c : both.channels)
        if (c.id == ch(5))
            c.out = {3, 4};
    CHECK(planChannelRemoval(both, ch(5)).outHeirs == "6 Sala + Sal 3-4");
    // Sin ninguna salida: lo dice.
    for (auto& c : both.channels)
        if (c.id == ch(5))
        {
            c.out.clear();
            c.outBus = ChannelId{};
        }
    CHECK(planChannelRemoval(both, ch(5)).confirmDetail == "Salen por él: 2 Bombo; pasará a quedarse sin salida.");
}

TEST_CASE("ws166b remove plan: a bus nobody goes out through keeps the old text and a channel is not a group",
          "[ws166b][logic][remove]")
{
    auto e = drumEngine();
    const auto empty = planChannelRemoval(e->state(), ch(6));
    CHECK(empty.outCount == 0);
    CHECK(empty.outHeirs.empty());
    CHECK_FALSE(empty.needsConfirm);
    CHECK(empty.confirmDetail.empty());
    const auto voz = planChannelRemoval(e->state(), ch(1));
    CHECK(voz.outCount == 0);
    CHECK_FALSE(voz.needsConfirm);
    // El texto de siempre (envíos) sigue y el aviso del grupo se suma sin pisarlo.
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(ch(5)), false) == CommandResult::Ok);
    REQUIRE(e->setChannelOutBus(ch(2), ch(5)) == CommandResult::Ok);
    const auto both = planChannelRemoval(e->state(), ch(5));
    CHECK(both.confirmDetail.find("1 env") == 0);
    CHECK(both.confirmDetail.find("Salen por \xC3\xA9l: 2 Bombo; pasar\xC3\xA1 a Sal 1-2.") != std::string::npos);
    // SHOW sigue bloqueando.
    REQUIRE(e->setShowMode(true) == CommandResult::Ok);
    CHECK_FALSE(planChannelRemoval(e->state(), ch(5)).allowed());
}

TEST_CASE("ws166b mock: removing a group sends its channels out through the physical outputs of the group",
          "[ws166b][logic][remove]")
{
    auto e = drumEngine();
    REQUIRE(e->setChannelPatch(ch(5), false, {3, 4}) == CommandResult::Ok); // la Bateria sale por Sal 3-4
    REQUIRE(e->setChannelOutBus(ch(2), ch(5)) == CommandResult::Ok);
    REQUIRE(e->setChannelOutBus(ch(3), ch(5)) == CommandResult::Ok);
    CHECK(view(*e, 2).out.empty());
    const int before = e->commandCount();
    REQUIRE(e->removeChannel(ch(5)) == CommandResult::Ok);
    CHECK(e->commandCount() == before + 1); // UNA orden
    // Ya no hay un `outBus` huérfano («→ ?»): salen por las salidas físicas del grupo.
    for (const auto id : {2u, 3u})
    {
        CHECK_FALSE(view(*e, id).outBus.isValid());
        CHECK(view(*e, id).out == std::vector<int>{3, 4});
        CHECK(stripRoute(e->state(), view(*e, id), 40).out == "\xE2\x86\x92 Sal 3-4");
    }
    CHECK(view(*e, 1).out == std::vector<int>{1, 2}); // los demás, intactos
}

TEST_CASE("ws166b mock: removing a group that goes out through another group hands the channels to that group",
          "[ws166b][logic][remove]")
{
    auto e = drumEngine();
    REQUIRE(e->setChannelOutBus(ch(5), ch(6)) == CommandResult::Ok); // Bateria sale sólo por Sala
    REQUIRE(e->setChannelOutBus(ch(2), ch(5)) == CommandResult::Ok); // Bombo sale sólo por Bateria
    REQUIRE(view(*e, 5).out.empty());
    REQUIRE(e->removeChannel(ch(5)) == CommandResult::Ok);
    CHECK(view(*e, 2).outBus == ch(6)); // hereda el grupo de la Bateria
    CHECK(view(*e, 2).out.empty());     // y, como la Bateria no tenía salida física, no gana ninguna
    CHECK(stripRoute(e->state(), view(*e, 2), 40).out == "\xE2\x86\x92 5 Sala"); // Sala es ahora la quinta del Rack
    // Una sesión sin canales huérfanos: nadie queda apuntando a un bus que ya no existe.
    for (const auto& c : e->state().channels)
        CHECK(c.outBus != ch(5));
}

// ---- b-CA2: aviso previo de latencia
// -------------------------------------------------------------------------------------

namespace
{
/// Voz 5,5 ms, la Bateria (grupo) 2,7 ms, el resto 0.
ChannelLatencyFn latencies(float voz = 5.5f, float group = 2.7f)
{
    return [voz, group](ChannelId id)
    {
        if (id == ch(1))
            return voz;
        if (id == ch(5))
            return group;
        return 0.0f;
    };
}

bool near(float a, float b)
{
    return std::fabs(a - b) < 0.001f;
}

RouteEntry toGroup(std::uint32_t id)
{
    RouteEntry r;
    r.kind = RouteEntry::Kind::Group;
    r.group = ch(id);
    return r;
}

RouteEntry toPorts(std::vector<int> ports)
{
    RouteEntry r;
    r.ports = std::move(ports);
    return r;
}
} // namespace

TEST_CASE("ws166b latency: going through a group that adds latency changes the latency of the output group",
          "[ws166b][logic][latency]")
{
    auto e = drumEngine();
    // Voz (5,5 ms) comparte Sal 1-2 con todos: el grupo de salidas tarda 5,5 ms. Con la Bateria detrás: 5,5 + 2,7.
    const auto changes = routeLatencyChanges(e->state(), ch(1), toGroup(5), latencies());
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].ports == std::vector<int>{1, 2});
    CHECK(changes[0].name == "la salida 1-2");
    CHECK(near(changes[0].beforeMs, 5.5f));
    CHECK(near(changes[0].afterMs, 8.2f));
    const auto text = routeLatencyWarningText(changes);
    CHECK(text.find("La salida 1-2 pasar\xC3\xA1 de 5,5 a 8,2 ms.") == 0);
    CHECK(text.find("Los dem\xC3\xA1s canales") != std::string::npos);
    CHECK(routeLatencyWarningTitle("Voz") == "\xC2\xBF"
                                             "Cambiar la salida de \xC2\xAB"
                                             "Voz\xC2\xBB?");
    const auto buttons = routeLatencyWarningEntries();
    REQUIRE(buttons.size() == 2);
    CHECK(buttons[0].id == "route-latency-keep");
    CHECK(buttons[0].text == "No cambiar");
    CHECK(buttons[1].id == "route-latency-apply");
    CHECK(buttons[1].text == "Cambiar");
}

TEST_CASE("ws166b latency: a channel that is not the slowest changes nothing and an empty latency source says nothing",
          "[ws166b][logic][latency]")
{
    auto e = drumEngine();
    // Bombo (0 ms) hacia la Bateria (2,7 ms): su ruta pasa a 2,7 ms pero el grupo ya tardaba 5,5 por la Voz.
    CHECK(routeLatencyChanges(e->state(), ch(2), toGroup(5), latencies()).empty());
    // Sin dato del motor (todo 0) no se inventa nada.
    CHECK(routeLatencyChanges(e->state(), ch(1), toGroup(5), latencies(0.0f, 0.0f)).empty());
    CHECK(routeLatencyChanges(e->state(), ch(1), toGroup(5), {}).empty());
    // «+ Nuevo grupo…» hereda las salidas del canal: nada cambia.
    RouteEntry created;
    created.kind = RouteEntry::Kind::NewGroup;
    CHECK(routeLatencyChanges(e->state(), ch(1), created, latencies()).empty());
    // Un canal que no existe.
    CHECK(routeLatencyChanges(e->state(), ch(99), toGroup(5), latencies()).empty());
    // Una latencia que casi no cambia (< 0,05 ms) no avisa.
    CHECK(routeLatencyChanges(e->state(), ch(1), toGroup(5), latencies(5.5f, 0.01f)).empty());
}

TEST_CASE("ws166b latency: the slowest channel leaving the output group speeds up the others",
          "[ws166b][logic][latency]")
{
    auto e = drumEngine();
    // La Voz (5,5 ms) se queda sin salida: el resto de Sal 1-2 pasa a lo que tarde el siguiente (la Bateria, 2,7 ms).
    const auto none = routeLatencyChanges(e->state(), ch(1), toPorts({}), latencies());
    REQUIRE(none.size() == 1);
    CHECK(none[0].ports == std::vector<int>{1, 2}); // los dos canales con el mismo cambio, juntos
    CHECK(near(none[0].beforeMs, 5.5f));
    CHECK(near(none[0].afterMs, 2.7f));
    // Va a Sal 3: el grupo 1-2 baja y el 3 (nadie más) no avisa porque nadie más sale por ahí.
    const auto moved = routeLatencyChanges(e->state(), ch(1), toPorts({3}), latencies());
    REQUIRE(moved.size() == 1);
    CHECK(moved[0].ports == std::vector<int>{1, 2});
    CHECK(near(moved[0].afterMs, 2.7f));
}

TEST_CASE("ws166b latency: moving to an output group where others already go out warns about that group",
          "[ws166b][logic][latency]")
{
    auto e = drumEngine();
    // Bombo y Caja salen sólo por Sal 3-4; la Voz (5,5 ms) llega: ese grupo pasa de 0 a 5,5 ms.
    REQUIRE(e->setChannelPatch(ch(2), false, {3, 4}) == CommandResult::Ok);
    REQUIRE(e->setChannelPatch(ch(3), false, {3, 4}) == CommandResult::Ok);
    const auto into = routeLatencyChanges(e->state(), ch(1), toPorts({3, 4}), latencies());
    // Sal 1-2 (Reverb, Bateria, Sala: 2,7 ms) pierde a la Voz y Sal 3-4 la gana.
    REQUIRE(into.size() == 2);
    CHECK(into[0].name == "la salida 1-2");
    CHECK(near(into[0].beforeMs, 5.5f));
    CHECK(near(into[0].afterMs, 2.7f));
    CHECK(into[1].name == "la salida 3-4");
    CHECK(near(into[1].beforeMs, 0.0f));
    CHECK(near(into[1].afterMs, 5.5f));
    const auto text = routeLatencyWarningText(into);
    CHECK(text.find("La salida 1-2 pasar\xC3\xA1 de 5,5 a 2,7 ms; la salida 3-4 pasar\xC3\xA1 de 0,0 a 5,5 ms.") == 0);
}

TEST_CASE("ws166b latency: joining an output group warns about it and moving between empty outputs warns nobody",
          "[ws166b][logic][latency]")
{
    auto e = drumEngine();
    REQUIRE(e->setChannelPatch(ch(1), false, {3, 4}) == CommandResult::Ok); // la Voz sola en Sal 3-4
    // Pasa a Sal 1-2 (donde nadie tiene latencia propia): el grupo 1-2 sube a 5,5 y hay otros canales allí.
    const auto back = routeLatencyChanges(e->state(), ch(1), toPorts({1, 2}), latencies());
    REQUIRE(back.size() == 1);
    CHECK(back[0].name == "la salida 1-2");
    CHECK(near(back[0].beforeMs, 2.7f));
    CHECK(near(back[0].afterMs, 5.5f));
    // Cambiar de una salida libre a otra libre no avisa de nada: no hay a quién retrasar.
    CHECK(routeLatencyChanges(e->state(), ch(1), toPorts({4}), latencies()).empty());
}

// ---- b-CA3: la toma del envío
// --------------------------------------------------------------------------------------------

TEST_CASE("ws166b tap: texts say where each send takes the signal from", "[ws166b][logic][tap]")
{
    MockEngine e(tapSession(), EditionLimits::unlimited());
    const auto voz = e.chainState(ch(1));
    const auto bajo = e.chainState(ch(2));
    SendTap tap;
    CHECK(sendTapText(voz, tap) == "Final del canal");
    tap.kind = SendTap::Kind::Pre;
    CHECK(sendTapText(voz, tap) == "Final del canal, antes del fader");
    tap.kind = SendTap::Kind::Input;
    CHECK(sendTapText(voz, tap) == "Entrada (seca)");
    tap.kind = SendTap::Kind::Plugin;
    tap.plugin = pl(1);
    CHECK(sendTapText(voz, tap) == "Despu\xC3\xA9s de \xC2\xAB"
                                   "EQ voz\xC2\xBB");
    tap.plugin = pl(99);
    CHECK(sendTapText(voz, tap) == "Despu\xC3\xA9s de un plugin que ya no est\xC3\xA1");
    tap.kind = SendTap::Kind::Node;
    tap.node = makeNodeId(NodeSpace::Host, 1);
    CHECK(sendTapText(bajo, tap) == "Despu\xC3\xA9s de \xE2\x8A\x95 2 ramas");
    tap.node = makeNodeId(NodeSpace::Host, 9);
    CHECK(sendTapText(bajo, tap) == "Despu\xC3\xA9s de una uni\xC3\xB3n que ya no est\xC3\xA1");
}

TEST_CASE("ws166b tap: the menu offers the end of the channel, each union, each plugin and the dry input",
          "[ws166b][logic][tap]")
{
    MockEngine e(tapSession(), EditionLimits::unlimited());
    SendTap classic;
    const auto bajo = sendTapEntries(e.chainState(ch(2)), classic, false);
    // De la salida hacia la entrada: unión, plugins (de la misma columna por fila) y la entrada.
    CHECK(ids(bajo) == std::vector<std::string>{"tap:out", "tap:nd:1", "tap:pl:3", "tap:pl:4", "tap:in"});
    CHECK(bajo[0].text == "Final del canal");
    CHECK(bajo[1].text == "Despu\xC3\xA9s de \xE2\x8A\x95 2 ramas");
    CHECK(bajo[2].text == "Despu\xC3\xA9s de \xC2\xAB"
                          "Comp bajo\xC2\xBB");
    CHECK(bajo[4].text == "Entrada (seca)");
    CHECK(bajo[0].current);
    for (std::size_t i = 1; i < bajo.size(); ++i)
        CHECK_FALSE(bajo[i].current);
    for (const auto& x : bajo)
    {
        CHECK_FALSE(x.dimmed);
        CHECK(x.reason.empty());
    }
    // Una cadena lineal: plugins en orden inverso.
    CHECK(ids(sendTapEntries(e.chainState(ch(1)), classic, false)) ==
          std::vector<std::string>{"tap:out", "tap:pl:2", "tap:pl:1", "tap:in"});
    // La vigente lleva la marca (y la clásica pre también cuenta como «Final del canal»).
    SendTap after;
    after.kind = SendTap::Kind::Plugin;
    after.plugin = pl(4);
    const auto marked = sendTapEntries(e.chainState(ch(2)), after, false);
    CHECK(marked[3].current);
    CHECK_FALSE(marked[0].current);
    SendTap pre;
    pre.kind = SendTap::Kind::Pre;
    CHECK(sendTapEntries(e.chainState(ch(2)), pre, false)[0].current);
    // Con SHOW la toma es routing: todas atenuadas con el motivo.
    for (const auto& x : sendTapEntries(e.chainState(ch(2)), classic, true))
    {
        CHECK(x.dimmed);
        CHECK(x.reason == routingShowReason());
    }
}

TEST_CASE("ws166b tap: ids round trip and nonsense is refused", "[ws166b][logic][tap]")
{
    CHECK(sendTapFromId("tap:out")->kind == SendTap::Kind::Trim);
    CHECK(sendTapFromId("tap:in")->kind == SendTap::Kind::Input);
    const auto plugin = sendTapFromId("tap:pl:12");
    REQUIRE(plugin.has_value());
    CHECK(plugin->kind == SendTap::Kind::Plugin);
    CHECK(plugin->plugin == pl(12));
    const auto node = sendTapFromId("tap:nd:3");
    REQUIRE(node.has_value());
    CHECK(node->kind == SendTap::Kind::Node);
    CHECK(node->node == makeNodeId(NodeSpace::Host, 3));
    for (const char* bad : {"", "tap", "tap:pl:", "tap:pl:0", "tap:pl:x", "tap:nd:-1", "group:5", "tap:xx:1"})
        CHECK_FALSE(sendTapFromId(bad).has_value());
    MockEngine e(tapSession(), EditionLimits::unlimited());
    REQUIRE(e.addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    CHECK(applySendTap(e, ch(1), sendOf(e, 1), "nonsense") == CommandResult::Invalid);
}

TEST_CASE("ws166b tap: one order per change, the level and mute stay and the published tap is what the row says",
          "[ws166b][logic][tap]")
{
    MockEngine e(tapSession(), EditionLimits::unlimited());
    REQUIRE(e.addSend(ch(1), SendTarget::toBus(ch(3)), false, -9.0f, false) == CommandResult::Ok);
    const auto send = sendOf(e, 1);
    REQUIRE(view(e, 1).sends.front().tap.kind == SendTap::Kind::Trim); // la clásica post-fader
    const int before = e.commandCount();

    SendTap tap;
    tap.kind = SendTap::Kind::Plugin;
    tap.plugin = pl(1);
    REQUIRE(e.setSendTap(ch(1), send, tap) == CommandResult::Ok);
    CHECK(e.commandCount() == before + 1);
    CHECK(view(e, 1).sends.front().tap == tap);
    CHECK(view(e, 1).sends.front().gainDb == -9.0f); // nivel y mute no se tocan
    CHECK_FALSE(view(e, 1).sends.front().mute);
    CHECK(e.setSendTap(ch(1), send, tap) == CommandResult::NoChange);
    CHECK(e.commandCount() == before + 1); // lo que no cambia no cuenta

    tap.kind = SendTap::Kind::Input;
    tap.plugin = PluginId{};
    REQUIRE(e.setSendTap(ch(1), send, tap) == CommandResult::Ok);
    CHECK(view(e, 1).sends.front().tap.kind == SendTap::Kind::Input);
    CHECK(e.commandCount() == before + 2);

    // Con una toma intermedia, Post/Pre no cambia la toma publicada.
    REQUIRE(e.setSendPre(ch(1), send, true) == CommandResult::Ok);
    CHECK(view(e, 1).sends.front().tap.kind == SendTap::Kind::Input);

    // La clásica vuelve a la que diga `pre` (aquí pre = true): «Final del canal, antes del fader».
    REQUIRE(applySendTap(e, ch(1), send, "tap:out") == CommandResult::Ok);
    CHECK(view(e, 1).sends.front().tap.kind == SendTap::Kind::Pre);
    CHECK(sendTapText(e.chainState(ch(1)), view(e, 1).sends.front().tap) == "Final del canal, antes del fader");
    // Y en una toma clásica, cambiar Post/Pre SÍ cambia la toma publicada (trim <-> pre): se lee, no se supone.
    REQUIRE(e.setSendPre(ch(1), send, false) == CommandResult::Ok);
    CHECK(view(e, 1).sends.front().tap.kind == SendTap::Kind::Trim);
    CHECK(applySendTap(e, ch(1), send, "tap:out") == CommandResult::NoChange);
}

TEST_CASE("ws166b tap: unions, other channels, missing things, loops and SHOW", "[ws166b][logic][tap]")
{
    MockEngine e(tapSession(), EditionLimits::unlimited());
    REQUIRE(e.addSend(ch(2), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    const auto send = sendOf(e, 2);
    SendTap tap;
    tap.kind = SendTap::Kind::Node;
    tap.node = makeNodeId(NodeSpace::Host, 1);
    REQUIRE(e.setSendTap(ch(2), send, tap) == CommandResult::Ok);
    CHECK(view(e, 2).sends.front().tap == tap);
    // Nada que no sea del propio canal.
    tap = SendTap{};
    tap.kind = SendTap::Kind::Plugin;
    tap.plugin = pl(1); // de «Voz»
    CHECK(e.setSendTap(ch(2), send, tap) == CommandResult::Invalid);
    tap.plugin = pl(77); // no existe
    CHECK(e.setSendTap(ch(2), send, tap) == CommandResult::NotFound);
    tap.kind = SendTap::Kind::Node;
    tap.node = makeNodeId(NodeSpace::Host, 42);
    CHECK(e.setSendTap(ch(2), send, tap) == CommandResult::NotFound);
    CHECK(e.setSendTap(ch(2), makeNodeId(NodeSpace::Host, 50), SendTap{}) == CommandResult::NotFound);
    CHECK(e.setSendTap(ch(99), send, SendTap{}) == CommandResult::NotFound);
    CHECK(view(e, 2).sends.front().tap.kind == SendTap::Kind::Node); // todo o nada
    // Un envío a la key de un plugin no puede tomarse tras ese mismo plugin (bucle): la sesión ya trae el envío de
    // «Voz» a la key de «Comp voz» tomado tras «EQ voz».
    {
        auto looped = tapSession();
        SendModel toKey;
        toKey.id = makeNodeId(NodeSpace::Host, 5);
        toKey.toSidechain = pl(2);
        toKey.from = epPlugin(1);
        looped.channels[0].sends = {toKey};
        MockEngine l(std::move(looped), EditionLimits::unlimited());
        const auto key = toKey.id;
        SendTap loop;
        loop.kind = SendTap::Kind::Plugin;
        loop.plugin = pl(2);
        CHECK(l.setSendTap(ch(1), key, loop) == CommandResult::Invalid);      // tras el propio plugin: bucle
        CHECK(l.setSendTap(ch(1), key, SendTap{}) == CommandResult::Invalid); // la clásica (tras el fader) también
        SendTap dry;
        dry.kind = SendTap::Kind::Input;
        CHECK(l.setSendTap(ch(1), key, dry) == CommandResult::Ok); // la entrada seca sí vale
        CHECK(l.state().channels.front().sends.front().tap.kind == SendTap::Kind::Input);
    }
    // SHOW: es routing.
    REQUIRE(e.setShowMode(true) == CommandResult::Ok);
    const int before = e.commandCount();
    CHECK(e.setSendTap(ch(2), send, SendTap{}) == CommandResult::Locked);
    CHECK(e.commandCount() == before);
}

TEST_CASE("ws166b tap: the canvas draws the cable of the send from its tap", "[ws166b][logic][tap]")
{
    MockEngine e(tapSession(), EditionLimits::unlimited());
    REQUIRE(e.addSend(ch(2), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    const auto send = sendOf(e, 2);
    const auto edgeTo = [&](const ChainState& st) -> const ChainEdgeView*
    {
        for (const auto& edge : st.edges)
            if (edge.to == send)
                return &edge;
        return nullptr;
    };
    auto st = e.chainState(ch(2));
    REQUIRE(edgeTo(st) != nullptr);
    CHECK(edgeTo(st)->from == trimNode(2)); // la clásica
    CHECK(edgeTo(st)->fixed);
    REQUIRE(applySendTap(e, ch(2), send, "tap:pl:3") == CommandResult::Ok);
    st = e.chainState(ch(2));
    CHECK(edgeTo(st)->from == plNode(3));
    REQUIRE(applySendTap(e, ch(2), send, "tap:nd:1") == CommandResult::Ok);
    CHECK(edgeTo(e.chainState(ch(2)))->from == makeNodeId(NodeSpace::Host, 1));
    REQUIRE(applySendTap(e, ch(2), send, "tap:in") == CommandResult::Ok);
    CHECK(edgeTo(e.chainState(ch(2)))->from == inNode(2));
    REQUIRE(applySendTap(e, ch(2), send, "tap:out") == CommandResult::Ok);
    CHECK(edgeTo(e.chainState(ch(2)))->from == trimNode(2));
}

TEST_CASE("ws166b tap: the canvas marks the node a send leaves from and the classic tap has no mark",
          "[ws166b][logic][tap]")
{
    MockEngine e(tapSession(), EditionLimits::unlimited());
    REQUIRE(e.addSend(ch(2), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    REQUIRE(e.addSend(ch(2), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    const auto canvas = consoleCanvas(e.chainState(ch(2)));
    CHECK(tapMarkersFor(e.state(), canvas).empty()); // las dos clásicas: salen del fin de canal
    const auto first = view(e, 2).sends[0].id;
    const auto second = view(e, 2).sends[1].id;
    REQUIRE(applySendTap(e, ch(2), first, "tap:nd:1") == CommandResult::Ok);
    auto marks = tapMarkersFor(e.state(), consoleCanvas(e.chainState(ch(2))));
    REQUIRE(marks.size() == 1);
    CHECK(marks[0].node == makeNodeId(NodeSpace::Host, 1));
    CHECK(marks[0].text == "\xE2\x86\x92 Bus FX");
    // Dos envíos del mismo nodo se juntan en una marca.
    REQUIRE(applySendTap(e, ch(2), second, "tap:nd:1") == CommandResult::Ok);
    marks = tapMarkersFor(e.state(), consoleCanvas(e.chainState(ch(2))));
    REQUIRE(marks.size() == 1);
    CHECK(marks[0].text == "\xE2\x86\x92 Bus FX \xC2\xB7 \xE2\x86\x92 Bus FX");
    // Uno tras un plugin y otro desde la entrada: dos nodos.
    REQUIRE(applySendTap(e, ch(2), first, "tap:pl:3") == CommandResult::Ok);
    REQUIRE(applySendTap(e, ch(2), second, "tap:in") == CommandResult::Ok);
    marks = tapMarkersFor(e.state(), consoleCanvas(e.chainState(ch(2))));
    REQUIRE(marks.size() == 2);
    CHECK(marks[0].node == plNode(3));
    CHECK(marks[1].node == inNode(2));
    // Un canal que no existe no da marcas.
    CHECK(tapMarkersFor(e.state(), ChainState{}).empty());
}

TEST_CASE("ws166b tap: the send rows carry the published tap and the text of where it comes from",
          "[ws166b][logic][tap]")
{
    MockEngine e(tapSession(), EditionLimits::unlimited());
    REQUIRE(e.addSend(ch(1), SendTarget::toBus(ch(3)), false, -6.0f, false) == CommandResult::Ok);
    REQUIRE(applySendTap(e, ch(1), sendOf(e, 1), "tap:pl:1") == CommandResult::Ok);
    auto rows = channelSendRows(e.state(), ch(1), false);
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].exists());
    CHECK(rows[0].tap.kind == SendTap::Kind::Plugin);
    fillSendTapTexts(rows, [&e](ChannelId c) { return e.chainState(c); });
    CHECK(rows[0].tapText == "Despu\xC3\xA9s de \xC2\xAB"
                             "EQ voz\xC2\xBB");
    // Una fila sin envío no tiene toma que decir.
    const auto none = channelSendRows(e.state(), ch(2), false);
    REQUIRE(none.size() == 1);
    CHECK_FALSE(none[0].exists());
    auto copy = none;
    fillSendTapTexts(copy, [&e](ChannelId c) { return e.chainState(c); });
    CHECK(copy[0].tapText.empty());
    CHECK(sendTapMenuTitle(rows[0], false) == "Toma del env\xC3\xADo a 3 Bus FX");
    CHECK(sendTapMenuTitle(rows[0], true) == "Toma del env\xC3\xADo de 1 Voz a 3 Bus FX");
}

// ---- Correcciones tras QA de la parte b
// ---------------------------------------------------------------------------------

TEST_CASE("ws166b qa remove plan: a channel that already has its own outputs keeps them, as the engine does",
          "[ws166b][logic][remove][qa]")
{
    auto e = drumEngine();
    REQUIRE(e->setChannelOutBus(ch(2), ch(5)) == CommandResult::Ok);
    REQUIRE(e->setChannelOutBus(ch(3), ch(5)) == CommandResult::Ok);
    // Otro cliente dejó a «Bombo» con salida física Y grupo a la vez.
    auto rack = e->state();
    for (auto& c : rack.channels)
        if (c.id == ch(2))
            c.out = {3};
    const auto plan = planChannelRemoval(rack, ch(5));
    CHECK(plan.confirmDetail.find("Salen por \xC3\xA9l: 2 Bombo (pasa a Sal 3), 3 Caja (pasa a Sal 1-2).") == 0);
    // El motor simulado hace lo mismo que el motor real (`purgeChannelRouting`): Bombo conserva Sal 3.
    auto both = drumEngine();
    REQUIRE(both->setChannelOutBus(ch(2), ch(5)) == CommandResult::Ok);
    REQUIRE(both->setChannelOutBus(ch(3), ch(5)) == CommandResult::Ok);
    REQUIRE(both->setChannelPatch(ch(2), false, {3}) == CommandResult::Ok);
    REQUIRE(view(*both, 2).outBus == ch(5)); // el patch no quita el grupo: quedan las dos a la vez
    REQUIRE(both->removeChannel(ch(5)) == CommandResult::Ok);
    CHECK(view(*both, 2).out == std::vector<int>{3});
    CHECK_FALSE(view(*both, 2).outBus.isValid());
    CHECK(view(*both, 3).out == std::vector<int>{1, 2});
}

TEST_CASE("ws166b qa tap: the published from wins and pre is only the fallback for an engine that does not publish it",
          "[ws166b][logic][tap][qa]")
{
    // Sin `from` (un motor antiguo, o el MockEngine con la toma clásica): la clásica que diga `pre`.
    auto s = makeSession();
    SendModel plain{makeNodeId(NodeSpace::Host, 1), ch(3), PluginId{}, true, 0.0f, false, std::nullopt};
    s.channels[0].sends = {plain};
    s.nextId.nd = 2;
    MockEngine fallback(s, EditionLimits::unlimited());
    CHECK(view(fallback, 1).sends.front().tap.kind == SendTap::Kind::Pre);
    // Con `from` publicado manda el `from`, aunque `pre` diga otra cosa (trim con pre = true no debería pasar, pero se
    // lee).
    s.channels[0].sends.front().from = Endpoint{EndpointKind::Trim, 0};
    MockEngine published(s, EditionLimits::unlimited());
    CHECK(view(published, 1).sends.front().tap.kind == SendTap::Kind::Trim);
    s.channels[0].sends.front().pre = false;
    s.channels[0].sends.front().from = Endpoint{EndpointKind::Pre, 0};
    MockEngine publishedPre(s, EditionLimits::unlimited());
    CHECK(view(publishedPre, 1).sends.front().tap.kind == SendTap::Kind::Pre);
    s.channels[0].sends.front().from = Endpoint{EndpointKind::In, 0};
    MockEngine dry(s, EditionLimits::unlimited());
    CHECK(view(dry, 1).sends.front().tap.kind == SendTap::Kind::Input);
}
