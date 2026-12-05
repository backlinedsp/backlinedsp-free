// WS-166 (a): «Va a» con grupos sobre widgets JUCE sin ventana conectados a MockEngine (nada en el escritorio, ninguna
// entrada simulada, ningún dispositivo): el pie de la tira del Rack («→ 5 Baterí" "a»), la columna de la Cadena («Va a:
// 5 Baterí" "a», «Hasta la PA» sumando el grupo, «Recibe de» con «Salen por aquí») y el selector de Salida de Canales,
// los tres con la misma lista; crear un grupo con el canal dentro en una orden, SHOW y los objetivos táctiles. Nombres
// de TEST_CASE sólo ASCII; etiqueta [ws166a].

#include "AlertsProbe.h"
#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/ChannelsView.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

const std::string kArrow = "\xE2\x86\x92";
const std::string kBateria = "5 Bater\xC3\xAD"
                             "a";

/// 1 Voz (EQ de 1,3 ms), 2 Bombo, 3 Caja, 4 Reverb (bus de efecto), 5 Bateria (grupo, con un plugin de 2,7 ms), 6 Sala
/// (grupo). Dispositivo de 2 entradas y 2 salidas.
SessionModel drumSession()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 0);
    voz.out = {1, 2};
    voz.chain = {PluginId{3}};
    auto bombo = makeChannel(2, "Bombo", 2, 0);
    bombo.out = {1, 2};
    auto caja = makeChannel(3, "Caja", 2, 0);
    caja.out = {1, 2};
    auto reverb = makeChannel(4, "Reverb", 0, 0);
    reverb.kind = ChannelKind::Bus;
    reverb.out = {1, 2};
    auto bateria = makeChannel(5,
                               "Bater\xC3\xAD"
                               "a",
                               0, 0);
    bateria.kind = ChannelKind::Bus;
    bateria.busRole = BusRole::Group;
    bateria.out = {1, 2};
    bateria.chain = {PluginId{4}};
    auto sala = makeChannel(6, "Sala", 0, 0);
    sala.kind = ChannelKind::Bus;
    sala.busRole = BusRole::Group;
    sala.out = {1, 2};
    s.channels = {voz, bombo, caja, reverb, bateria, sala};
    s.plugins = {makePlugin(3, "EQ voz"), makePlugin(4, "Comp bateria")};
    s.nextId.ch = 7;
    s.nextId.pl = 5;
    return s;
}

struct Rig
{
    explicit Rig(Density d = Density::Normal, EditionLimits limits = EditionLimits::unlimited()) : density(d)
    {
        engine = std::make_unique<MockEngine>(drumSession(), limits);
        engine->simulateDevicePorts(2, 2);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(d == Density::Touch ? 1280 : 1366, d == Density::Touch ? 800 : 768);
    }
    /// Órdenes que han cambiado algo en el motor simulado (cada una avisa una vez): `MockEngine::commandCount`.
    int orders() const
    {
        return engine->commandCount();
    }
    ChannelColumn* column(std::uint32_t channel) const
    {
        for (int i = 0; i < static_cast<int>(engine->state().channels.size()); ++i)
            if (engine->state().channels[static_cast<std::size_t>(i)].id == ch(channel))
                return rack->column(i);
        return nullptr;
    }
    const ChannelView& view(std::uint32_t channel) const
    {
        const ChannelView* found = nullptr;
        for (const auto& c : engine->state().channels)
            if (c.id == ch(channel))
                found = &c;
        REQUIRE(found != nullptr);
        return *found;
    }
    int notices() const
    {
        return alertsprobe::rackNotices(*rack).count();
    }
    ChainView* chain(std::uint32_t channel)
    {
        rack->showMode(Mode::Chain);
        auto* v = rack->chainView();
        REQUIRE(v != nullptr);
        v->setChannel(ch(channel));
        return v;
    }
    ChannelsView* channels(std::uint32_t channel)
    {
        rack->showMode(Mode::Channels);
        auto* v = rack->channelsView();
        REQUIRE(v != nullptr);
        v->selectChannel(ch(channel));
        return v;
    }

    Density density;
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

int expectedTarget(Density d)
{
    return d == Density::Touch ? 56 : 44;
}

void collectButtons(juce::Component& c, std::vector<juce::Component*>& out)
{
    for (auto* child : c.getChildren())
    {
        if (dynamic_cast<WsButton*>(child) != nullptr && child->isVisible())
            out.push_back(child);
        collectButtons(*child, out);
    }
}

std::vector<std::string> ids(const std::vector<ChoiceEntry>& entries)
{
    std::vector<std::string> out;
    for (const auto& e : entries)
        if (!e.separator)
            out.push_back(e.id);
    return out;
}

const ChoiceEntry* findChoice(const std::vector<ChoiceEntry>& entries, const std::string& id)
{
    for (const auto& e : entries)
        if (e.id == id)
            return &e;
    return nullptr;
}
} // namespace

// ---- el pie de la tira del Rack
// --------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws166a widget rack: Va a lists the groups and Bombo and Caja go to a new group in six taps",
                 "[ws166a][widget][rack]")
{
    Rig r;
    auto* bombo = r.column(2);
    auto* caja = r.column(3);
    REQUIRE(bombo != nullptr);
    REQUIRE(caja != nullptr);
    CHECK(bombo->routeRow().text().toStdString() == kArrow + " Sal 1-2");
    const int noticesBefore = r.notices();

    bombo->routeRow().onClick(); // toque 1
    REQUIRE(r.rack->routeMenuOpen());
    const auto& entries = r.rack->routeMenuPanel()->entries();
    // Físicas (Sin salida, Sal 1, Sal 2, Sal 1-2), una línea, los dos grupos y «+ Nuevo grupo…».
    const auto listed = ids(entries);
    REQUIRE(listed.size() == 7);
    CHECK(listed[4] == "group:5");
    CHECK(listed[5] == "group:6");
    CHECK(listed[6] == "group:new");
    CHECK(std::count_if(entries.begin(), entries.end(), [](const ChoiceEntry& e) { return e.separator; }) == 1);
    CHECK(findChoice(entries, "group:5")->text == kArrow + " " + kBateria);
    CHECK(findChoice(entries, "group:new")->text == "+ Nuevo grupo\xE2\x80\xA6");
    for (const auto& e : entries)
        if (!e.separator)
            CHECK_FALSE(e.dimmed);

    REQUIRE(r.rack->chooseRouteMenuEntry("group:new")); // toque 2
    CHECK_FALSE(r.rack->routeMenuOpen());
    auto* entry = r.rack->templateEntryPanel();
    REQUIRE(entry != nullptr);
    REQUIRE(entry->isOpen());
    CHECK(entry->title().toStdString() == "Nuevo grupo");
    CHECK(entry->name().toStdString() == "Grupo 3"); // hay dos grupos: propone el tercero
    const int ordersBefore = r.orders();
    entry->setName(juce::String::fromUTF8("Bater\xC3\xAD"
                                          "a 2")); // toque 3: tocar el campo y escribir
    REQUIRE(entry->submit());                      // toque 4: «Crear»
    CHECK(r.orders() == ordersBefore + 1);         // UNA orden: crear el grupo y meter el canal
    REQUIRE(r.engine->state().channels.size() == 7);
    CHECK(r.view(7).name == "Bater\xC3\xAD"
                            "a 2");
    CHECK(r.view(7).busRole == BusRole::Group);
    CHECK(r.view(2).outBus == ch(7));
    CHECK(r.view(2).out.empty());
    CHECK(r.column(2)->routeRow().text().toStdString() == kArrow + " 7 Bater\xC3\xAD"
                                                                   "a 2");

    r.column(3)->routeRow().onClick(); // las columnas se rehacen al crear el grupo // toque 5
    REQUIRE(r.rack->routeMenuOpen());
    REQUIRE(findChoice(r.rack->routeMenuPanel()->entries(), "group:7") != nullptr);
    REQUIRE(r.rack->chooseRouteMenuEntry("group:7")); // toque 6
    CHECK(r.orders() == ordersBefore + 2);
    CHECK(r.view(3).outBus == ch(7));
    CHECK(r.column(3)->routeRow().text().toStdString() == kArrow + " 7 Bater\xC3\xAD"
                                                                   "a 2");
    CHECK(r.notices() == noticesBefore); // sin aviso redundante: la tira ya lo dice

    // Volver a una salida física es una orden y «Va a» marca la vigente.
    r.column(3)->routeRow().onClick(); // las columnas se rehacen al crear el grupo
    const auto* current = findChoice(r.rack->routeMenuPanel()->entries(), "group:7");
    REQUIRE(current != nullptr);
    CHECK(current->current);
    CHECK(current->text.find("actual") != std::string::npos);
    const int before = r.orders();
    REQUIRE(r.rack->chooseRouteMenuEntry("route:1,2"));
    CHECK(r.orders() == before + 1);
    CHECK(r.view(3).out == std::vector<int>{1, 2});
    CHECK_FALSE(r.view(3).outBus.isValid());
    CHECK(r.column(3)->routeRow().text().toStdString() == kArrow + " Sal 1-2");
}

TEST_CASE_METHOD(JuceFixture, "ws166a widget rack: the new group panel refuses an empty or repeated name",
                 "[ws166a][widget][rack]")
{
    Rig r;
    r.column(2)->routeRow().onClick();
    REQUIRE(r.rack->chooseRouteMenuEntry("group:new"));
    auto* entry = r.rack->templateEntryPanel();
    REQUIRE(entry != nullptr);
    entry->setName("");
    CHECK_FALSE(entry->submit());
    CHECK(entry->error().isNotEmpty());
    CHECK(r.engine->state().channels.size() == 6);
    entry->setName("Sala"); // ya hay un canal con ese nombre
    CHECK_FALSE(entry->submit());
    CHECK(entry->error().toStdString().find("Sala") != std::string::npos);
    CHECK(entry->isOpen());
    CHECK(r.engine->state().channels.size() == 6);
    entry->cancel(); // cancelar no crea nada
    CHECK(r.engine->state().channels.size() == 6);
    CHECK_FALSE(r.view(2).outBus.isValid());
}

TEST_CASE_METHOD(JuceFixture, "ws166a widget rack: with SHOW the list is dimmed with the reason and nothing is created",
                 "[ws166a][widget][rack][show]")
{
    Rig r;
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    r.column(2)->routeRow().onClick();
    REQUIRE(r.rack->routeMenuOpen());
    auto* panel = r.rack->routeMenuPanel();
    CHECK(panel->message().toStdString() == routeShowReason());
    const auto listed = ids(panel->entries());
    REQUIRE(listed.size() == 7);
    for (const auto& e : panel->entries())
        if (!e.separator)
        {
            CHECK(e.dimmed);
            CHECK_FALSE(e.enabled);
            CHECK(e.reason == routeShowReason());
        }
    const int ordersBefore = r.orders();
    const int noticesBefore = r.notices();
    REQUIRE(r.rack->chooseRouteMenuEntry("group:new"));
    CHECK_FALSE(r.rack->routeMenuOpen());
    REQUIRE(r.rack->templateEntryPanel() == nullptr); // ni se pide el nombre
    CHECK(r.notices() == noticesBefore + 1);          // el único aviso: por qué no se puede
    CHECK(alertsprobe::rackNotices(*r.rack).queue().items().back().text == routeShowReason());
    r.column(2)->routeRow().onClick();
    REQUIRE(r.rack->chooseRouteMenuEntry("group:5"));
    CHECK(r.orders() == ordersBefore);
    CHECK(r.engine->state().channels.size() == 6);
    CHECK_FALSE(r.view(2).outBus.isValid());
}

TEST_CASE_METHOD(JuceFixture, "ws166a widget rack: a group that would close a loop is dimmed with its reason",
                 "[ws166a][widget][rack]")
{
    Rig r;
    REQUIRE(r.engine->setChannelOutBus(ch(5), ch(6)) == CommandResult::Ok); // Baterí" "a sale por Sala
    r.column(6)->routeRow().onClick();
    REQUIRE(r.rack->routeMenuOpen());
    const auto* loop = findChoice(r.rack->routeMenuPanel()->entries(), "group:5");
    REQUIRE(loop != nullptr);
    CHECK(loop->dimmed);
    CHECK(loop->reason.find("bucle") != std::string::npos);
    const int notices = r.notices();
    REQUIRE(r.rack->chooseRouteMenuEntry("group:5"));
    CHECK(r.notices() == notices + 1); // dice por qué
    CHECK_FALSE(r.view(6).outBus.isValid());
}

// ---- la columna de la Cadena
// -----------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws166a widget chain: the column says the group, Va a offers the same list and Hasta la PA adds the "
                 "latency of the group",
                 "[ws166a][widget][chain]")
{
    Rig r;
    auto* chain = r.chain(1);
    auto& column = chain->column();
    CHECK(column.data().route.toStdString() == "Va a: Sal 1-2");
    CHECK(column.data().paDetail.isEmpty());
    column.routeCell().onClick();
    REQUIRE(chain->overlayOpen());
    // La MISMA lista que el Rack: los ids salen de `goesToEntries`.
    const auto expected = goesToEntries(r.engine->state(), ch(1), false);
    std::vector<std::string> expectedIds;
    for (const auto& e : expected)
        expectedIds.push_back(e.id);
    CHECK(ids(chain->overlayEntries()) == expectedIds);
    CHECK(std::count_if(chain->overlayEntries().begin(), chain->overlayEntries().end(),
                        [](const ChoiceEntry& e) { return e.separator; }) == 1);
    const int ordersBefore = r.orders();
    REQUIRE(chain->chooseEntry("group:5"));
    // WS-166 (b): la Voz (1,3 ms) detrás de la Bateria (2,7 ms) cambia la latencia de la salida 1-2: avisa y espera.
    REQUIRE(chain->routeLatencyWarningOpen());
    CHECK(r.orders() == ordersBefore);
    REQUIRE(chain->chooseEntry("route-latency-apply"));
    CHECK(r.orders() == ordersBefore + 1);
    CHECK(r.view(1).outBus == ch(5));
    chain->refresh();
    CHECK(column.data().route.toStdString() == "Va a: " + kBateria);
    // «Hasta la PA»: la del canal (1,3 ms del EQ) más la del grupo (2,7 ms de su plugin).
    const auto own = r.engine->chainState(ch(1)).totalLatencyMs;
    const auto group = r.engine->chainState(ch(5)).totalLatencyMs;
    REQUIRE(own > 0.0f);
    REQUIRE(group > 0.0f);
    const auto text = column.data().pa.toStdString();
    CHECK(text.find("Hasta la PA ") == 0);
    CHECK(text == paLatencyWithGroups(r.engine->chainState(ch(1)), {{"Bater\xC3\xAD"
                                                                     "a",
                                                                     group}})
                      .text);
    const auto detail = column.data().paDetail.toStdString();
    CHECK(detail.find("Voz ") == 0);
    CHECK(detail.find(" + Bater\xC3\xAD"
                      "a ") != std::string::npos);
    CHECK(detail.find(" = ") != std::string::npos);
    CHECK_FALSE(column.paDetailBounds().isEmpty());
    CHECK(column.paDetailBounds().getBottom() <= column.faderSlider().getY());
    // Volver a una salida física quita el desglose.
    column.routeCell().onClick();
    REQUIRE(chain->chooseEntry("route:1,2"));
    REQUIRE(chain->routeLatencyWarningOpen()); // WS-166 (b): vuelve a cambiar la latencia de la salida 1-2
    REQUIRE(chain->chooseEntry("route-latency-apply"));
    chain->refresh();
    CHECK(column.data().route.toStdString() == "Va a: Sal 1-2");
    CHECK(column.data().paDetail.isEmpty());
    CHECK(column.paDetailBounds().isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws166a widget chain: the new group asks for the name and creates it in one order",
                 "[ws166a][widget][chain]")
{
    Rig r;
    auto* chain = r.chain(2);
    chain->column().routeCell().onClick();
    REQUIRE(chain->chooseEntry("group:new"));
    CHECK_FALSE(chain->overlayOpen());
    REQUIRE(chain->levelEntry().isOpen());
    CHECK(chain->levelEntry().title().toStdString() == "Nuevo grupo");
    CHECK(chain->levelEntry().name().toStdString() == "Grupo 3");
    chain->levelEntry().setName("Sala");
    CHECK_FALSE(chain->levelEntry().submit()); // nombre repetido: sigue abierto
    CHECK(chain->levelEntry().isOpen());
    const int ordersBefore = r.orders();
    chain->levelEntry().setName(juce::String::fromUTF8("Percusi\xC3\xB3n"));
    CHECK(chain->levelEntry().submit());
    CHECK(r.orders() == ordersBefore + 1);
    REQUIRE(r.engine->state().channels.size() == 7);
    CHECK(r.view(7).busRole == BusRole::Group);
    CHECK(r.view(2).outBus == ch(7));
    chain->refresh();
    CHECK(chain->column().data().route.toStdString() == "Va a: 7 Percusi\xC3\xB3n");
}

TEST_CASE_METHOD(JuceFixture, "ws166a widget chain: with SHOW Va a opens dimmed and the new group says why",
                 "[ws166a][widget][chain][show]")
{
    Rig r;
    auto* chain = r.chain(2);
    std::vector<std::string> statuses;
    chain->onStatus = [&statuses](const juce::String& s, NoticeClass) { statuses.push_back(s.toStdString()); };
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    chain->refresh();
    chain->column().routeCell().onClick();
    REQUIRE(chain->overlayOpen());
    for (const auto& e : chain->overlayEntries())
        if (!e.separator)
            CHECK(e.dimmed);
    CHECK(findChoice(chain->overlayEntries(), "group:new") != nullptr);
    const int ordersBefore = r.orders();
    REQUIRE(chain->chooseEntry("group:new"));
    REQUIRE_FALSE(statuses.empty());
    CHECK(statuses.back() == routeShowReason());
    CHECK_FALSE(chain->levelEntry().isOpen());
    CHECK(r.orders() == ordersBefore);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws166a widget chain: the send rows of a channel do not list the groups and Recibe de of a group "
                 "says who goes out through it",
                 "[ws166a][widget][chain][receives]")
{
    Rig r;
    auto* chain = r.chain(2);
    CHECK(chain->column().rowCount() == 1); // sólo «4 Reverb»
    CHECK(chain->column().rowFor(ch(4)) != nullptr);
    CHECK(chain->column().rowFor(ch(5)) == nullptr);
    REQUIRE(r.engine->setChannelOutBus(ch(2), ch(5)) == CommandResult::Ok);
    REQUIRE(r.engine->setChannelOutBus(ch(3), ch(5)) == CommandResult::Ok);
    auto* group = r.chain(5);
    group->openReceives();
    REQUIRE(group->receives().isOpen());
    const auto members = group->receives().data().members.toStdString();
    CHECK(members.find("Salen por aqu\xC3\xAD: 2 Bombo ") == 0);
    CHECK(members.find("3 Caja ") != std::string::npos);
    CHECK(group->receives().rowCount() == 0); // nadie le envía: el grupo no ofrece una fila por canal
    CHECK_FALSE(group->receives().boxBounds().isEmpty());
    // El texto cabe en la caja del panel.
    CHECK(group->receives().boxBounds().getHeight() > 0);
    group->closeReceives();
    // Un envío que ya suena al grupo sí tiene fila (nunca se esconde).
    REQUIRE(r.engine->addSend(ch(1), SendTarget::toBus(ch(5)), false, -6.0f, false) == CommandResult::Ok);
    group->openReceives();
    CHECK(group->receives().rowCount() == 1);
    CHECK(group->receives().rowFor(ch(1)) != nullptr);
    group->closeReceives();
    auto* voz = r.chain(1);
    CHECK(voz->column().rowFor(ch(5)) != nullptr); // el envío existente se ve
    CHECK(voz->column().rowFor(ch(6)) == nullptr);
    // Un bus de efecto no lleva «Salen por aquí».
    auto* reverb = r.chain(4);
    reverb->openReceives();
    CHECK(reverb->receives().data().members.isEmpty());
}

// ---- Canales
// ---------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws166a widget channels: the Salida selector lists the groups, creates one and goes back with one "
                 "order",
                 "[ws166a][widget][channels]")
{
    Rig r;
    auto* v = r.channels(2);
    const auto& options = v->outputSelect().options();
    const auto expected = goesToEntries(r.engine->state(), ch(2), false);
    REQUIRE(options.size() == expected.size());
    CHECK(v->goesToOptions().size() == expected.size());
    CHECK(options.size() == v->outputOptions().size() + 3); // + dos grupos y «+ Nuevo grupo…»
    // Los grupos van tras una línea: la primera de ellos la lleva y las demás no.
    CHECK(options[v->outputOptions().size()].separatorBefore);
    CHECK_FALSE(options[v->outputOptions().size() + 1].separatorBefore);
    CHECK_FALSE(options.back().separatorBefore);
    CHECK(options[v->outputOptions().size()].text == kArrow + " " + kBateria);
    CHECK(options.back().text == "+ Nuevo grupo\xE2\x80\xA6");
    CHECK(v->outputSelect().text().toStdString() == "Sal 1-2");

    const int ordersBefore = r.orders();
    REQUIRE(v->choosePatchOption(false, static_cast<int>(v->outputOptions().size()))); // «→ 5 Baterí" "a»
    CHECK(r.orders() == ordersBefore + 1);
    CHECK(r.view(2).outBus == ch(5));
    CHECK(r.view(2).out.empty());
    v->selectChannel(ch(2));
    CHECK(v->outputSelect().text().toStdString() == kArrow + " " + kBateria);
    CHECK(v->rowView(1)->row().patchText == "Ent 2 \xC2\xB7 " + kArrow + " " + kBateria);
    for (const auto& o : v->outputOptions())
        CHECK_FALSE(o.current); // saliendo sólo por el grupo ninguna física es la vigente
    CHECK(v->outputSelect().options()[v->outputOptions().size()].ticked);
    // Las filas de los buses dicen «Grupo» y «Bus de efecto».
    CHECK(v->rowView(3)->row().patchText.rfind("Bus de efecto", 0) == 0);
    CHECK(v->rowView(4)->row().patchText.rfind("Grupo", 0) == 0);

    // «+ Nuevo grupo…» para la Caja: pide el nombre y crea el grupo con ella dentro, en una orden.
    v->selectChannel(ch(3));
    const auto lastIndex = static_cast<int>(v->goesToOptions().size()) - 1;
    const int before = r.orders();
    REQUIRE(v->choosePatchOption(false, lastIndex));
    REQUIRE(v->entryOpen());
    CHECK(v->entryPanel().name().toStdString() == "Grupo 3");
    v->entryPanel().setName(juce::String::fromUTF8("Percusi\xC3\xB3n"));
    REQUIRE(v->entryPanel().submit());
    CHECK(r.orders() == before + 1);
    CHECK(r.view(3).outBus == ch(7));

    // Volver a «Sal 1-2» desde el grupo: UNA orden que quita el grupo.
    v->selectChannel(ch(2));
    std::size_t sal12 = 0;
    for (std::size_t i = 0; i < v->outputOptions().size(); ++i)
        if (v->outputOptions()[i].ports == std::vector<int>{1, 2})
            sal12 = i;
    const int again = r.orders();
    REQUIRE(v->choosePatchOption(false, static_cast<int>(sal12)));
    CHECK(r.orders() == again + 1);
    CHECK_FALSE(r.view(2).outBus.isValid());
    CHECK(r.view(2).out == std::vector<int>{1, 2});
}

TEST_CASE_METHOD(JuceFixture, "ws166a widget channels: with SHOW the selector is dimmed and choosing reports the block",
                 "[ws166a][widget][channels][show]")
{
    Rig r;
    auto* v = r.channels(2);
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    v->refresh();
    CHECK(v->outputSelect().getAlpha() < 1.0f);
    const int ordersBefore = r.orders();
    CHECK(v->choosePatchOption(false, static_cast<int>(v->outputOptions().size())));     // un grupo
    CHECK(v->choosePatchOption(false, static_cast<int>(v->goesToOptions().size()) - 1)); // «+ Nuevo grupo…»
    CHECK_FALSE(v->entryOpen());
    CHECK(r.orders() == ordersBefore);
    CHECK_FALSE(r.view(2).outBus.isValid());
    CHECK(r.engine->state().channels.size() == 6);
}

// ---- objetivos táctiles y ayuda
// --------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws166a widget: every option of Va a is a touch target and the new texts have help",
                 "[ws166a][widget][touch][help]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO("densidad " << static_cast<int>(density));
        Rig r(density);
        r.column(2)->routeRow().onClick();
        REQUIRE(r.rack->routeMenuOpen());
        r.rack->routeMenuPanel()->setBounds(r.rack->getLocalBounds());
        std::vector<juce::Component*> buttons;
        collectButtons(*r.rack->routeMenuPanel(), buttons);
        // Salidas físicas (4), grupos (2), «+ Nuevo grupo…» y «Cancelar».
        REQUIRE(buttons.size() >= 8);
        for (auto* b : buttons)
            CHECK(b->getHeight() >= expectedTarget(density));
        r.rack->closeRouteMenu();
        // La Cadena: «Va a» y el panel de nombre.
        auto* chain = r.chain(2);
        CHECK(chain->column().routeCell().getHeight() >= expectedTarget(density));
        chain->column().routeCell().onClick();
        REQUIRE(chain->chooseEntry("group:new"));
        REQUIRE(chain->levelEntry().isOpen());
        CHECK(chain->levelEntry().confirmButton().getHeight() >= expectedTarget(density));
        CHECK(chain->levelEntry().cancelButton().getHeight() >= expectedTarget(density));
        chain->levelEntry().cancel();
    }
    for (const char* id :
         {"chain.route-group", "chain.route-group-off", "chain.route-new-group", "chain.col-route", "channels.output"})
    {
        const auto* entry = help::find(id);
        REQUIRE(entry != nullptr);
        const std::string text(entry->text);
        CHECK(text.find("hover") == std::string::npos);
        CHECK(text.find("clic derecho") == std::string::npos);
    }
}

// ---- Correcciones tras QA
// ---------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws166a qa widget: the chain marks the current output of Va a like the rack",
                 "[ws166a][widget][chain][qa]")
{
    Rig r;
    auto* chain = r.chain(2);
    chain->column().routeCell().onClick();
    const auto* physical = findChoice(chain->overlayEntries(), "route:1,2");
    REQUIRE(physical != nullptr);
    CHECK(physical->current);
    CHECK(physical->text.find("actual") != std::string::npos);
    CHECK(findChoice(chain->overlayEntries(), "group:5")->text.find("actual") == std::string::npos);
    REQUIRE(chain->chooseEntry("group:5"));
    chain->refresh();
    chain->column().routeCell().onClick();
    CHECK(findChoice(chain->overlayEntries(), "group:5")->text.find("actual") != std::string::npos);
    CHECK(findChoice(chain->overlayEntries(), "route:1,2")->text.find("actual") == std::string::npos);
}

TEST_CASE_METHOD(JuceFixture, "ws166a qa widget: a late rejection of the group is noticed in the view that is showing",
                 "[ws166a][widget][rack][qa]")
{
    for (const bool channelsOpened : {false, true})
    {
        INFO(channelsOpened);
        Rig r;
        if (channelsOpened)
        {
            (void)r.channels(2);
            r.rack->showMode(Mode::Rack);
        }
        r.engine->setDeferPatch(true);
        r.column(2)->routeRow().onClick();
        REQUIRE(r.rack->chooseRouteMenuEntry("group:5")); // la orden sale bien; el motor contesta después
        CHECK_FALSE(r.view(2).outBus.isValid());
        const int before = r.notices();
        r.engine->rejectDeferredPatches(CommandResult::Invalid, "crear\xC3\xAD"
                                                                "a un ciclo");
        REQUIRE(r.notices() == before + 1);
        const auto item = alertsprobe::rackNotices(*r.rack).queue().items().back();
        CHECK(item.text.find("No se pudo cambiar la salida de \xC2\xAB"
                             "Bombo\xC2\xBB") != std::string::npos);
        CHECK(item.text.find("ciclo") != std::string::npos);
        CHECK_FALSE(r.view(2).outBus.isValid()); // el estado es el del motor: no cambió
    }
}

TEST_CASE_METHOD(JuceFixture, "ws166a qa widget: accents and enye reach the engine through the name panel",
                 "[ws166a][widget][rack][qa]")
{
    Rig r;
    r.column(2)->routeRow().onClick();
    REQUIRE(r.rack->chooseRouteMenuEntry("group:new"));
    auto* entry = r.rack->templateEntryPanel();
    REQUIRE(entry != nullptr);
    const std::string wanted = "Percusi\xC3\xB3n \xC3\xB1"
                               "and\xC3\xBA";
    entry->setName(juce::String::fromUTF8(wanted.c_str()));
    REQUIRE(entry->submit());
    CHECK(r.engine->state().channels.back().name == wanted);
    CHECK(r.column(2)->routeRow().text().toStdString() == kArrow + " 7 " + wanted);
}

TEST_CASE_METHOD(JuceFixture, "ws166a qa widget: a long name is refused and many groups keep Cancelar reachable",
                 "[ws166a][widget][rack][qa]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO(static_cast<int>(density));
        Rig r(density);
        r.column(2)->routeRow().onClick();
        REQUIRE(r.rack->chooseRouteMenuEntry("group:new"));
        auto* entry = r.rack->templateEntryPanel();
        entry->setName(juce::String(std::string(60, 'x')));
        CHECK_FALSE(entry->submit());
        CHECK(entry->error().toStdString().find("40") != std::string::npos);
        CHECK(r.engine->state().channels.size() == 6);
        entry->cancel();
        // Doce grupos más: la lista se desplaza y «Cancelar» queda dentro de la caja y de la ventana.
        for (int i = 0; i < 12; ++i)
            REQUIRE(r.engine->addGroupFrom(ch(1), "G" + std::to_string(i)) == CommandResult::Ok);
        r.column(3)->routeRow().onClick();
        REQUIRE(r.rack->routeMenuOpen());
        auto* panel = r.rack->routeMenuPanel();
        panel->setBounds(r.rack->getLocalBounds());
        const auto box = panel->boxBounds();
        CHECK(r.rack->getLocalBounds().contains(box));
        WsButton* cancel = nullptr;
        for (auto* child : panel->getChildren())
            if (auto* b = dynamic_cast<WsButton*>(child))
                cancel = b;
        REQUIRE(cancel != nullptr);
        CHECK(box.contains(cancel->getBounds()));
        CHECK(cancel->getHeight() >= expectedTarget(density));
        CHECK(ids(panel->entries()).size() >= 4 + 14 + 1);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws166a qa widget: the Salida selector and the name panel of Canales are touch targets",
                 "[ws166a][widget][channels][touch][qa]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO(static_cast<int>(density));
        Rig r(density);
        auto* v = r.channels(2);
        CHECK(v->outputSelect().getHeight() >= expectedTarget(density));
        REQUIRE(v->choosePatchOption(false, static_cast<int>(v->goesToOptions().size()) - 1));
        REQUIRE(v->entryOpen());
        CHECK(v->entryPanel().confirmButton().getHeight() >= expectedTarget(density));
        CHECK(v->entryPanel().cancelButton().getHeight() >= expectedTarget(density));
        v->entryPanel().cancel();
    }
}
