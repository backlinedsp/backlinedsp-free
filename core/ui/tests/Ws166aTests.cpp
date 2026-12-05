// WS-166 (a): «Va a» con grupos. Lógica pura y motor simulado (MockEngine), sin JUCE: `goesToEntries` (las salidas
// físicas, los grupos con su bucle atenuado y «+ Nuevo grupo…»), `applyGoesTo` (UNA orden por elección), el texto del
// pie de la tira («→ 5 Baterí" "a»), las filas de envío sin grupos, «Salen por aquí» y «Hasta la PA» con la latencia
// del grupo. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
const std::string kArrow = "\xE2\x86\x92"; // →
const std::string kDot = "\xC2\xB7";       // ·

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

/// 1 Voz, 2 Bombo, 3 Caja, 4 Reverb (bus de efecto), 5 Bateria (grupo), 6 Sala (grupo). Dispositivo de 2 entradas y 2
/// salidas.
SessionModel drumSession()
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
    return s;
}

std::unique_ptr<MockEngine> drumEngine(EditionLimits limits = EditionLimits::unlimited())
{
    auto e = std::make_unique<MockEngine>(drumSession(), limits);
    e->simulateDevicePorts(2, 2);
    return e;
}

const RouteEntry* find(const std::vector<RouteEntry>& entries, const std::string& id)
{
    for (const auto& e : entries)
        if (e.id == id)
            return &e;
    return nullptr;
}

const std::string kBateria = "5 Bater\xC3\xAD"
                             "a";
} // namespace

TEST_CASE("ws166a goes to: physical outputs first, then groups without the own channel, then new group",
          "[ws166a][logic]")
{
    auto e = drumEngine();
    const auto entries = goesToEntries(e->state(), ch(2), false);
    // Salidas físicas: Sin salida, Sal 1, Sal 2, Sal 1-2.
    REQUIRE(entries.size() >= 7);
    CHECK(entries[0].id == "route:none");
    CHECK(entries[0].kind == RouteEntry::Kind::Physical);
    CHECK_FALSE(entries[0].separatorBefore);
    const auto* bateria = find(entries, "group:5");
    const auto* sala = find(entries, "group:6");
    const auto* created = find(entries, "group:new");
    REQUIRE(bateria != nullptr);
    REQUIRE(sala != nullptr);
    REQUIRE(created != nullptr);
    CHECK(bateria->kind == RouteEntry::Kind::Group);
    CHECK(bateria->group == ch(5));
    CHECK(bateria->text == kArrow + " " + kBateria);
    CHECK(sala->text == kArrow + " 6 Sala");
    CHECK(created->kind == RouteEntry::Kind::NewGroup);
    CHECK(created->text == "+ Nuevo grupo\xE2\x80\xA6");
    // Una línea justo antes de los grupos y los grupos después de todas las físicas.
    CHECK(bateria->separatorBefore);
    CHECK_FALSE(sala->separatorBefore);
    CHECK_FALSE(created->separatorBefore);
    const auto firstGroup = std::find_if(entries.begin(), entries.end(),
                                         [](const RouteEntry& x) { return x.kind != RouteEntry::Kind::Physical; });
    for (auto it = firstGroup; it != entries.end(); ++it)
        CHECK(it->kind != RouteEntry::Kind::Physical);
    // El bus de efecto no se ofrece como grupo; el propio canal tampoco (un grupo puede ir a otro, no a sí mismo).
    CHECK(find(entries, "group:4") == nullptr);
    const auto fromBateria = goesToEntries(e->state(), ch(5), false);
    CHECK(find(fromBateria, "group:5") == nullptr);
    CHECK(find(fromBateria, "group:6") != nullptr);
    CHECK_FALSE(bateria->dimmed);
    CHECK_FALSE(created->dimmed);
    CHECK(created->reason.empty());
}

TEST_CASE("ws166a goes to: the group the channel goes by is the current one and sin salida is not", "[ws166a][logic]")
{
    auto e = drumEngine();
    REQUIRE(applyGoesTo(*e, ch(2), *find(goesToEntries(e->state(), ch(2), false), "group:5")) == CommandResult::Ok);
    const auto entries = goesToEntries(e->state(), ch(2), false);
    CHECK(find(entries, "group:5")->current);
    CHECK_FALSE(find(entries, "group:6")->current);
    for (const auto& x : entries)
        if (x.kind == RouteEntry::Kind::Physical)
            CHECK_FALSE(x.current); // saliendo sólo por el grupo, ninguna física es la vigente (ni «Sin salida»)
    // Un canal sin grupo conserva su salida física vigente.
    const auto other = goesToEntries(e->state(), ch(3), false);
    CHECK(find(other, "route:1,2")->current);
    CHECK_FALSE(find(other, "group:5")->current);
}

TEST_CASE("ws166a goes to: a group that would close a loop is dimmed with the reason and the current one never is",
          "[ws166a][logic]")
{
    auto e = drumEngine();
    // Bateria (5) sale por Sala (6): Sala no puede salir por Bateria, ni Bateria por sí misma.
    REQUIRE(applyGoesTo(*e, ch(5), *find(goesToEntries(e->state(), ch(5), false), "group:6")) == CommandResult::Ok);
    const auto fromSala = goesToEntries(e->state(), ch(6), false);
    const auto* loop = find(fromSala, "group:5");
    REQUIRE(loop != nullptr);
    CHECK(loop->dimmed);
    CHECK(loop->reason.find("bucle") != std::string::npos);
    CHECK(loop->reason.find("Sala") != std::string::npos);
    CHECK(applyGoesTo(*e, ch(6), *loop) ==
          CommandResult::Invalid); // si se manda igual, el motor (routing.cycle) lo rechaza
    // Un envío también cierra el bucle: Sala (6) envía a Reverb (4); Reverb sale por Sala? No: Sala no puede enviarle.
    auto f = drumEngine();
    REQUIRE(f->addSend(ch(5), SendTarget::toBus(ch(4)), false, -6.0f, false) == CommandResult::Ok);
    REQUIRE(applyGoesTo(*f, ch(4), *find(goesToEntries(f->state(), ch(4), false), "group:5")) ==
            CommandResult::Invalid);
    CHECK(find(goesToEntries(f->state(), ch(4), false), "group:5")->dimmed); // Bateria ya llega a Reverb
    // El grupo por el que ya sale se ve aunque cerrara un bucle (el que suena nunca se esconde ni se atenúa).
    CHECK_FALSE(find(goesToEntries(e->state(), ch(5), false), "group:6")->dimmed);
}

TEST_CASE("ws166a goes to: with SHOW everything is dimmed with the reason, also the new group", "[ws166a][logic]")
{
    auto e = drumEngine();
    const auto entries = goesToEntries(e->state(), ch(2), true);
    REQUIRE_FALSE(entries.empty());
    for (const auto& x : entries)
    {
        CHECK(x.dimmed);
        CHECK(x.reason == routeShowReason());
    }
    CHECK(find(entries, "group:new") != nullptr);
}

TEST_CASE("ws166a goes to: the new group is dimmed with the limit reason when no more channels fit", "[ws166a][logic]")
{
    auto e = drumEngine();
    auto rack = e->state();
    rack.limits.channels = static_cast<int>(rack.channels.size());
    const auto entries = goesToEntries(rack, ch(2), false);
    const auto* created = find(entries, "group:new");
    REQUIRE(created != nullptr);
    CHECK(created->dimmed);
    CHECK(created->reason.find("6 de 6") != std::string::npos);
    CHECK_FALSE(find(entries, "group:5")->dimmed); // elegir un grupo que ya existe no gasta canales
}

TEST_CASE("ws166a goes to: no device, no inactive channel and no unknown channel give a list", "[ws166a][logic]")
{
    auto noDevice = drumEngine();
    auto rack = noDevice->state();
    rack.io.outputNames.clear(); // sin dispositivo no hay salidas que ofrecer (ni grupos)
    CHECK(goesToEntries(rack, ch(2), false).empty());
    auto withDevice = drumEngine();
    CHECK(goesToEntries(withDevice->state(), ch(77), false).empty());
}

TEST_CASE("ws166a apply: choosing a group is one channel.set order, the current group sends none", "[ws166a][logic]")
{
    auto e = drumEngine();
    int changes = 0;
    e->setListener([&changes](const RackChange&) { ++changes; });
    const auto entries = goesToEntries(e->state(), ch(2), false);
    REQUIRE(applyGoesTo(*e, ch(2), *find(entries, "group:5")) == CommandResult::Ok);
    CHECK(changes == 1);
    const auto* bombo = viewOf(e->state(), ch(2));
    REQUIRE(bombo != nullptr);
    CHECK(bombo->outBus == ch(5));
    CHECK(bombo->out.empty());
    // Caja al mismo grupo: otra orden y el grupo ya junta a los dos.
    REQUIRE(applyGoesTo(*e, ch(3), *find(goesToEntries(e->state(), ch(3), false), "group:5")) == CommandResult::Ok);
    CHECK(changes == 2);
    CHECK(channelsOutTo(e->state(), ch(5)) == std::vector<ChannelId>{ch(2), ch(3)});
    // La vigente no manda nada.
    CHECK(applyGoesTo(*e, ch(2), *find(goesToEntries(e->state(), ch(2), false), "group:5")) == CommandResult::NoChange);
    CHECK(changes == 2);
}

TEST_CASE("ws166a apply: from a group back to a physical output is one order that clears the group", "[ws166a][logic]")
{
    auto e = drumEngine();
    REQUIRE(applyGoesTo(*e, ch(2), *find(goesToEntries(e->state(), ch(2), false), "group:5")) == CommandResult::Ok);
    int changes = 0;
    e->setListener([&changes](const RackChange&) { ++changes; });
    REQUIRE(applyGoesTo(*e, ch(2), *find(goesToEntries(e->state(), ch(2), false), "route:1,2")) == CommandResult::Ok);
    CHECK(changes == 1);
    const auto* bombo = viewOf(e->state(), ch(2));
    CHECK_FALSE(bombo->outBus.isValid());
    CHECK(bombo->out == std::vector<int>{1, 2});
    CHECK(channelsOutTo(e->state(), ch(5)).empty());
    // Y «Sin salida» desde un grupo: también una orden, sin grupo y sin salida.
    REQUIRE(applyGoesTo(*e, ch(2), *find(goesToEntries(e->state(), ch(2), false), "group:6")) == CommandResult::Ok);
    REQUIRE(applyGoesTo(*e, ch(2), *find(goesToEntries(e->state(), ch(2), false), "route:none")) == CommandResult::Ok);
    CHECK_FALSE(viewOf(e->state(), ch(2))->outBus.isValid());
    CHECK(viewOf(e->state(), ch(2))->out.empty());
}

TEST_CASE("ws166a apply: the new group is created with the channel inside it in one order", "[ws166a][logic]")
{
    auto e = drumEngine();
    int changes = 0;
    e->setListener([&changes](const RackChange&) { ++changes; });
    const auto entries = goesToEntries(e->state(), ch(2), false);
    REQUIRE(applyGoesTo(*e, ch(2), *find(entries, "group:new"), "Percusi\xC3\xB3n") == CommandResult::Ok);
    CHECK(changes == 1);
    REQUIRE(e->state().channels.size() == 7);
    const auto& made = e->state().channels.back();
    CHECK(made.name == "Percusi\xC3\xB3n");
    CHECK(made.bus);
    CHECK(made.busRole == BusRole::Group);
    CHECK(made.out == std::vector<int>{1, 2}); // hereda la salida física del canal
    const auto* bombo = viewOf(e->state(), ch(2));
    CHECK(bombo->outBus == made.id);
    CHECK(bombo->out.empty());
    CHECK(stripRoute(e->state(), ch(2), 40, 2).out == kArrow + " 7 Percusi\xC3\xB3n");
    // Nombre vacío: Invalid y nada cambia.
    CHECK(applyGoesTo(*e, ch(3), *find(goesToEntries(e->state(), ch(3), false), "group:new"), "") ==
          CommandResult::Invalid);
    CHECK(e->state().channels.size() == 7);
}

TEST_CASE("ws166a apply: SHOW locks, a missing channel is not found and the limit is reached", "[ws166a][logic]")
{
    auto e = drumEngine();
    const auto entries = goesToEntries(e->state(), ch(2), false);
    const auto group = *find(entries, "group:5");
    const auto created = *find(entries, "group:new");
    CHECK(applyGoesTo(*e, ch(77), group) == CommandResult::NotFound);
    CHECK(applyGoesTo(*e, ch(77), created, "X") == CommandResult::NotFound);
    REQUIRE(e->setShowMode(true) == CommandResult::Ok);
    CHECK(applyGoesTo(*e, ch(2), group) == CommandResult::Locked);
    CHECK(applyGoesTo(*e, ch(2), created, "X") == CommandResult::Locked);
    CHECK_FALSE(viewOf(e->state(), ch(2))->outBus.isValid());
    CHECK(e->state().channels.size() == 6);
    // Un grupo que no es un bus o que es el propio canal: Invalid.
    RouteEntry bad;
    bad.kind = RouteEntry::Kind::Group;
    bad.group = ch(3);
    REQUIRE(e->setShowMode(false) == CommandResult::Ok);
    CHECK(applyGoesTo(*e, ch(2), bad) == CommandResult::Invalid);
    bad.group = ch(2);
    CHECK(applyGoesTo(*e, ch(2), bad) == CommandResult::Invalid);
    bad.group = ch(99);
    CHECK(applyGoesTo(*e, ch(2), bad) == CommandResult::NotFound);
    // Sin cupo: Free de 6 canales.
    auto fewChannels = EditionLimits::unlimited();
    fewChannels.channels = 6;
    auto limited = drumEngine(fewChannels);
    CHECK(applyGoesTo(*limited, ch(2), *find(goesToEntries(limited->state(), ch(2), false), "group:new"), "Nuevo") ==
          CommandResult::LimitReached);
}

TEST_CASE("ws166a route text: the strip and the column say the group", "[ws166a][logic]")
{
    auto e = drumEngine();
    CHECK(stripRoute(e->state(), ch(2), 40, 2).out == kArrow + " Sal 1-2");
    REQUIRE(applyGoesTo(*e, ch(2), *find(goesToEntries(e->state(), ch(2), false), "group:5")) == CommandResult::Ok);
    const auto route = stripRoute(e->state(), ch(2), 40, 2);
    CHECK(route.out == kArrow + " " + kBateria);
    CHECK_FALSE(route.outMissing);
    CHECK(groupRouteCaption(e->state(), *viewOf(e->state(), ch(2))) == kBateria);
    CHECK(groupRouteCaption(e->state(), *viewOf(e->state(), ch(3))).empty()); // sin grupo no hay nada que añadir
    // Una orden de otro cliente puede dejar salida física y grupo a la vez: «→ Sal 1-2 + 5 Baterí" "a».
    auto both = e->state();
    for (auto& c : both.channels)
        if (c.id == ch(2))
            c.out = {1, 2};
    CHECK(stripRoute(both, ch(2), 40, 2).out == kArrow + " Sal 1-2 + " + kBateria);
    CHECK(groupRouteCaption(both, *viewOf(both, ch(2))) == "Sal 1-2 + " + kBateria);
    // El pie entero lleva el texto del grupo.
    const auto footer = footerLayout(e->state(), *viewOf(e->state(), ch(2)), 2, 219, 44, 4, 9,
                                     [](const std::string& s) { return static_cast<int>(s.size()) * 7; });
    CHECK(footer.outFull == kArrow + " " + kBateria);
    // El grupo que desaparece (sesión dañada) no rompe el texto.
    auto broken = e->state();
    for (auto& c : broken.channels)
        if (c.id == ch(2))
            c.outBus = ch(99);
    CHECK(stripRoute(broken, ch(2), 40, 2).out == kArrow + " ?");
}

TEST_CASE("ws166a send rows: groups are not listed unless the channel already sends to them", "[ws166a][logic]")
{
    auto e = drumEngine();
    auto rows = channelSendRows(e->state(), ch(2), false);
    REQUIRE(rows.size() == 1); // sólo Reverb (bus de efecto); Baterí" "a y Sala son grupos
    CHECK(rows[0].bus == ch(4));
    // Un envío que ya suena a un grupo nunca se esconde.
    REQUIRE(e->addSend(ch(2), SendTarget::toBus(ch(5)), false, -9.0f, false) == CommandResult::Ok);
    rows = channelSendRows(e->state(), ch(2), false);
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].bus == ch(4));
    CHECK(rows[1].bus == ch(5));
    CHECK(rows[1].exists());
    CHECK(rows[1].gainDb == -9.0f);
    // «Recibe de» del grupo: el canal que ya le envía, y no los demás.
    const auto receives = busReceiveRows(e->state(), ch(5), false);
    REQUIRE(receives.size() == 1);
    CHECK(receives[0].from == ch(2));
}

TEST_CASE("ws166a receives: a group lists who goes out through it, with its fader level", "[ws166a][logic]")
{
    auto e = drumEngine();
    REQUIRE(e->setTrimDb(ch(2), -3.0f) == CommandResult::Ok);
    CHECK(groupMembersText(e->state(), ch(5)).empty());
    REQUIRE(applyGoesTo(*e, ch(2), *find(goesToEntries(e->state(), ch(2), false), "group:5")) == CommandResult::Ok);
    REQUIRE(applyGoesTo(*e, ch(3), *find(goesToEntries(e->state(), ch(3), false), "group:5")) == CommandResult::Ok);
    const auto members = groupMembers(e->state(), ch(5));
    REQUIRE(members.size() == 2);
    CHECK(members[0].channel == ch(2));
    CHECK(members[0].label == "2 Bombo");
    CHECK(members[0].gainDb == -3.0f);
    CHECK(members[1].label == "3 Caja");
    const auto text = groupMembersText(e->state(), ch(5));
    CHECK(text.find("Salen por aqu\xC3\xAD: 2 Bombo ") == 0);
    CHECK(text.find(" " + kDot + " 3 Caja ") != std::string::npos);
    // El resumen de la Entrada del grupo cuenta a los que salen por él.
    const auto receives = busReceives(e->state(), ch(5));
    CHECK(receives.channels == 2);
    CHECK(receives.summary.find("2 Bombo") == 0);
    // Un bus de efecto sin nadie: igual que siempre.
    CHECK(busReceives(e->state(), ch(4)).channels == 0);
    CHECK(groupMembersText(e->state(), ch(4)).empty());
}

TEST_CASE("ws166a canales: the row of a bus says Grupo or Bus de efecto and a channel says where it goes",
          "[ws166a][logic]")
{
    auto e = drumEngine();
    auto rows = channelsRows(e->state());
    REQUIRE(rows.size() == 6);
    CHECK(rows[3].patchText == "Bus de efecto " + kDot + " Sal 1-2");
    CHECK(rows[4].patchText == "Grupo " + kDot + " Sal 1-2");
    CHECK(rows[1].patchText == "Ent 2 " + kDot + " Sal 1-2");
    REQUIRE(applyGoesTo(*e, ch(2), *find(goesToEntries(e->state(), ch(2), false), "group:5")) == CommandResult::Ok);
    rows = channelsRows(e->state());
    CHECK(rows[1].patchText == "Ent 2 " + kDot + " " + kArrow + " " + kBateria);
    CHECK(rows[1].accessible.find(kBateria) != std::string::npos);
}

TEST_CASE("ws166a name: Grupo N proposes the first free name and a taken or empty name is refused", "[ws166a][logic]")
{
    auto e = drumEngine();
    // Hay 2 grupos: el siguiente es «Grupo 3».
    CHECK(proposedGroupName(e->state()) == "Grupo 3");
    auto rack = e->state();
    rack.channels[0].name = "Grupo 3";
    CHECK(proposedGroupName(rack) == "Grupo 4");
    CHECK(groupNameProblem(e->state(), "").find("nombre") != std::string::npos);
    CHECK(groupNameProblem(e->state(), "   ").find("nombre") != std::string::npos);
    CHECK(groupNameProblem(e->state(), "Voz").find("Voz") != std::string::npos);
    CHECK(groupNameProblem(e->state(), "  Voz ").find("Voz") != std::string::npos);
    CHECK(groupNameProblem(e->state(), "Percusi\xC3\xB3n").empty());
}

TEST_CASE("ws166a latency: Hasta la PA adds the latency of every group the channel goes through", "[ws166a][logic]")
{
    ChainState st;
    st.valid = true;
    st.name = "Voz";
    st.latencyFromEngine = true;
    st.pathLatencyKnown = true;
    st.totalLatencyMs = 5.5f;
    const auto none = paLatencyWithGroups(st, {});
    CHECK(none.text == paLatencyText(st));
    CHECK(none.detail.empty());
    const auto one = paLatencyWithGroups(st, {{"Bater\xC3\xAD"
                                               "a",
                                               1.3f}});
    CHECK(one.text == "Hasta la PA 6,8 ms (motor)");
    CHECK(one.detail == "Voz 5,5 ms + Bater\xC3\xAD"
                        "a 1,3 ms = 6,8 ms");
    const auto two = paLatencyWithGroups(st, {{"Bater\xC3\xAD"
                                               "a",
                                               1.3f},
                                              {"Sala", 0.7f}});
    CHECK(two.text == "Hasta la PA 7,5 ms (motor)");
    CHECK(two.detail == "Voz 5,5 ms + Bater\xC3\xAD"
                        "a 1,3 ms + Sala 0,7 ms = 7,5 ms");
    // Sin dato del motor no se inventa una suma.
    st.pathLatencyKnown = false;
    st.totalLatencyMs = 0.0f;
    const auto unknown = paLatencyWithGroups(st, {{"Bater\xC3\xAD"
                                                   "a",
                                                   1.3f}});
    CHECK(unknown.text == "Hasta la PA: sin dato del motor");
    CHECK(unknown.detail.empty());
}

TEST_CASE("ws166a engine: a group out of a group is accepted and a cycle through it is refused", "[ws166a][logic]")
{
    auto e = drumEngine();
    // Bombo -> Bateria -> Sala (un grupo puede salir por otro).
    REQUIRE(e->setChannelOutBus(ch(5), ch(6)) == CommandResult::Ok);
    REQUIRE(e->setChannelOutBus(ch(2), ch(5)) == CommandResult::Ok);
    CHECK(e->setChannelOutBus(ch(6), ch(5)) == CommandResult::Invalid); // routing.cycle
    CHECK(e->setChannelOutBus(ch(5), ch(5)) == CommandResult::Invalid); // sobre sí mismo
    CHECK(e->setChannelOutBus(ch(2), ch(3)) == CommandResult::Invalid); // no es un bus
    CHECK(e->setChannelOutBus(ch(2), ch(99)) == CommandResult::NotFound);
    CHECK(e->setChannelOutBus(ch(99), ch(5)) == CommandResult::NotFound);
    // Quitar el grupo sin tocar la salida física.
    REQUIRE(e->setChannelOutBus(ch(2), ChannelId{}) == CommandResult::Ok);
    CHECK_FALSE(viewOf(e->state(), ch(2))->outBus.isValid());
    CHECK(viewOf(e->state(), ch(2))->out.empty());
    CHECK(e->setChannelOutBus(ch(2), ChannelId{}) == CommandResult::NoChange);
    // Una salida física que el dispositivo no tiene: Invalid y nada cambia.
    CHECK(e->setChannelOutBus(ch(2), ChannelId{}, std::vector<int>{5}) == CommandResult::Invalid);
}

// ---- Correcciones tras QA
// ---------------------------------------------------------------------------------------------

TEST_CASE("ws166a qa: the header of a group says GRUPO and how many channels go out through it", "[ws166a][logic][qa]")
{
    auto e = drumEngine();
    // Un bus de efecto sigue como hoy.
    CHECK(stripOriginCaption(*viewOf(e->state(), ch(4)), 2, 2) == "BUS " + kDot +
                                                                      " Env\xC3\xAD"
                                                                      "os");
    CHECK(stripOriginCaption(*viewOf(e->state(), ch(5)), 2, 2) == "GRUPO " + kDot + " sin canales");
    REQUIRE(applyGoesTo(*e, ch(2), *find(goesToEntries(e->state(), ch(2), false), "group:5")) == CommandResult::Ok);
    CHECK(stripOriginCaption(*viewOf(e->state(), ch(5)), 2, 2) == "GRUPO " + kDot + " 1 canal");
    REQUIRE(applyGoesTo(*e, ch(3), *find(goesToEntries(e->state(), ch(3), false), "group:5")) == CommandResult::Ok);
    CHECK(stripOriginCaption(*viewOf(e->state(), ch(5)), 2, 2) == "GRUPO " + kDot + " 2 canales");
    CHECK(viewOf(e->state(), ch(5))->outSources == std::vector<ChannelId>{ch(2), ch(3)});
    CHECK(stripOriginCaption(*viewOf(e->state(), ch(6)), 2, 2) == "GRUPO " + kDot + " sin canales");
    // Un canal normal no cambia.
    CHECK(stripOriginCaption(*viewOf(e->state(), ch(3)), 2, 2).rfind("Ent 2", 0) == 0);
}

TEST_CASE("ws166a qa: a group name has the same rules as a channel name and the loop reason is spaced",
          "[ws166a][logic][qa]")
{
    auto e = drumEngine();
    CHECK(groupNameProblem(e->state(), std::string(41, 'x')).find("40") != std::string::npos);
    CHECK(groupNameProblem(e->state(), std::string(40, 'x')).empty());
    CHECK(groupNameProblem(e->state(), "a\nb").find("control") != std::string::npos);
    // «Crearía un bucle: «G» ya llega a «H»» (con espacio tras los dos puntos).
    REQUIRE(applyGoesTo(*e, ch(5), *find(goesToEntries(e->state(), ch(5), false), "group:6")) == CommandResult::Ok);
    const auto fromSala = goesToEntries(e->state(), ch(6), false);
    const auto* loop = find(fromSala, "group:5");
    REQUIRE(loop != nullptr);
    CHECK(loop->reason.find("bucle: \xC2\xAB") != std::string::npos);
    // Un canal mono hereda su salida mono y el grupo nace con ella.
    auto mono = drumEngine();
    REQUIRE(mono->setChannelPatch(ch(2), false, {1}) == CommandResult::Ok);
    REQUIRE(applyGoesTo(*mono, ch(2), *find(goesToEntries(mono->state(), ch(2), false), "group:new"), "Mono") ==
            CommandResult::Ok);
    CHECK(mono->state().channels.back().out == std::vector<int>{1});
    CHECK(viewOf(mono->state(), ch(2))->in == std::vector<int>{2});
}
