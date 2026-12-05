// WS-166 (b): avisos y toma del envío sobre widgets JUCE sin ventana conectados a MockEngine (nada en el escritorio,
// ninguna entrada simulada, ningún dispositivo): el «⋯» de la fila de envío abre SÓLO el menú «Toma» (no selecciona
// nada ni abre otro panel debajo, WS-213), elegir una toma manda UNA orden y la fila dice de dónde sale el envío; con
// SHOW la toma se ve atenuada con su motivo y no cambia (el nivel y el mute siguen vivos); el aviso previo de latencia
// de «Va a» en la Cadena, el Rack y Canales (Cancelar no cambia nada, Cambiar manda una orden); quitar un grupo avisa
// de quién sale por él en el Rack, la Cadena y Canales. Nombres de TEST_CASE sólo ASCII; etiqueta [ws166b].

#include "AlertsProbe.h"
#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/ChannelsView.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/RemoveLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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

/// 1 Voz (EQ voz, pl3, 1,3 ms), 2 Bombo, 3 Caja, 4 Reverb (bus de efecto), 5 Bateria (grupo, con un plugin de 2,7 ms),
/// 6 Sala (grupo). Dispositivo de 2 entradas y 2 salidas. Es la sesión de la parte a.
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
    /// `drumPlugins`: «Bombo» y «Caja» llevan un plugin cada uno (con latencia estimada) y el de «Voz» tiene un nombre
    /// muy largo (QA N1, N8).
    explicit Rig(Density d = Density::Normal, bool drumPlugins = false) : density(d)
    {
        auto session = drumSession();
        if (drumPlugins)
        {
            session.plugins.push_back(makePlugin(8, "Comp bombo"));
            session.plugins.push_back(makePlugin(9, "EQ caja"));
            session.channels[1].chain = {PluginId{8}}; // la latencia estimada sale del id: 8 -> 1,3 ms
            session.channels[2].chain = {PluginId{9}}; // 9 -> 2,7 ms
            session.nextId.pl = 10;
            for (auto& p : session.plugins)
                if (p.id == PluginId{3})
                    p.label = p.ref.name = "EQ param\xC3\xA9trico lineal de fase con un nombre larg\xC3\xADsimo";
        }
        engine = std::make_unique<MockEngine>(std::move(session), EditionLimits::unlimited());
        engine->simulateDevicePorts(2, 2);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(d == Density::Touch ? 1280 : 1366, d == Density::Touch ? 800 : 768);
    }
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
    /// «Voz» manda a «Reverb» (post, −6 dB): la fila de envío con «⋯».
    void sendVozToReverb()
    {
        REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(4)), false, -6.0f, false) == CommandResult::Ok);
    }

    Density density;
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

int expectedTarget(Density d)
{
    return d == Density::Touch ? 56 : 44;
}

std::vector<std::string> ids(const std::vector<ChoiceEntry>& entries)
{
    std::vector<std::string> out;
    for (const auto& e : entries)
        if (!e.separator)
            out.push_back(e.id);
    return out;
}

/// El botón visible del panel cuyo texto es exactamente `text` (nullptr si no hay).
const WsButton* buttonWithText(juce::Component& root, const std::string& text)
{
    for (auto* child : root.getChildren())
    {
        if (const auto* b = dynamic_cast<const WsButton*>(child); b != nullptr && b->text().toStdString() == text)
            return b;
        if (const auto* inner = buttonWithText(*child, text))
            return inner;
    }
    return nullptr;
}

const std::string kEqVoz = "Despu\xC3\xA9s de \xC2\xAB"
                           "EQ voz\xC2\xBB";
} // namespace

// ---- b-CA3: el «⋯» de la fila de envío y el menú «Toma»
// ------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws166b widget chain: the send row says where it takes the signal and the menu changes it in one "
                 "order",
                 "[ws166b][widget][chain][tap]")
{
    Rig r;
    r.sendVozToReverb();
    auto* chain = r.chain(1);
    chain->refresh();
    auto* row = chain->column().rowFor(ch(4));
    REQUIRE(row != nullptr);
    CHECK(row->more.isVisible());
    CHECK(row->data().tapText == "Final del canal");
    CHECK_FALSE(row->tapBounds().isEmpty());
    CHECK(row->tapBounds().getBottom() <= row->fader.getY()); // la línea de la toma no pisa el fader

    row->more.onClick(); // toque 1: «⋯»
    REQUIRE(chain->overlayOpen());
    CHECK(chain->choicePanel().title().toStdString() == "Toma del env\xC3\xADo a 4 Reverb");
    CHECK(ids(chain->overlayEntries()) == std::vector<std::string>{"tap:out", "tap:pl:3", "tap:in"});
    CHECK(chain->overlayEntries().front().current);
    CHECK(chain->overlayEntries().front().text == "Final del canal  \xC2\xB7 actual"); // la vigente se LEE marcada
    {
        // Lo visible: el botón pintado dice «· actual» y va resaltado; los demás, no.
        const auto* shown = buttonWithText(chain->choicePanel(), "Final del canal  \xC2\xB7 actual");
        REQUIRE(shown != nullptr);
        CHECK(shown->isSelected());
        const auto* other = buttonWithText(chain->choicePanel(), kEqVoz);
        REQUIRE(other != nullptr);
        CHECK_FALSE(other->isSelected());
    }
    CHECK(chain->overlayEntries()[1].text == kEqVoz);
    CHECK(chain->overlayEntries().back().text == "Entrada (seca)");

    const int before = r.orders();
    REQUIRE(chain->chooseEntry("tap:pl:3")); // toque 2
    CHECK(r.orders() == before + 1);         // UNA orden
    CHECK_FALSE(chain->overlayOpen());
    CHECK(r.view(1).sends.front().tap.kind == SendTap::Kind::Plugin);
    CHECK(r.view(1).sends.front().gainDb == -6.0f); // el nivel no se toca
    chain->refresh();
    row = chain->column().rowFor(ch(4));
    CHECK(row->data().tapText == kEqVoz);
    CHECK(row->data().gainDb == -6.0f);

    row->more.onClick();
    CHECK(chain->overlayEntries()[1].current); // la vigente va marcada
    CHECK_FALSE(chain->overlayEntries().front().current);
    {
        const auto* shown = buttonWithText(chain->choicePanel(), kEqVoz + "  \xC2\xB7 actual");
        REQUIRE(shown != nullptr);
        CHECK(shown->isSelected());
        CHECK(buttonWithText(chain->choicePanel(), "Final del canal") != nullptr); // ya sin marca
    }
    REQUIRE(chain->chooseEntry("tap:in"));
    CHECK(r.orders() == before + 2);
    chain->refresh();
    CHECK(chain->column().rowFor(ch(4))->data().tapText == "Entrada (seca)");

    // Elegir la vigente no manda nada y no avisa.
    chain->column().rowFor(ch(4))->more.onClick();
    const int notices = alertsprobe::rackNotices(*r.rack).count();
    REQUIRE(chain->chooseEntry("tap:in"));
    CHECK(r.orders() == before + 2);
    CHECK(alertsprobe::rackNotices(*r.rack).count() == notices);

    chain->column().rowFor(ch(4))->more.onClick();
    REQUIRE(chain->chooseEntry("tap:out"));
    CHECK(r.orders() == before + 3);
    chain->refresh();
    CHECK(chain->column().rowFor(ch(4))->data().tapText == "Final del canal");
    // La interfaz LEE la toma publicada: en una toma clásica, Post/Pre cambia lo que dice el texto (trim <-> pre).
    chain->column().rowFor(ch(4))->pre.onClick();
    chain->refresh();
    CHECK(chain->column().rowFor(ch(4))->data().tapText == "Final del canal, antes del fader");
}

TEST_CASE_METHOD(JuceFixture,
                 "ws166b widget chain: the menu opens alone, without selecting anything or opening a panel",
                 "[ws166b][widget][chain][tap]")
{
    Rig r;
    r.sendVozToReverb();
    auto* chain = r.chain(1);
    chain->refresh();
    chain->selectNode(plNode(3)); // el panel del plugin está abierto
    REQUIRE(chain->selectedNode() == plNode(3));
    chain->column().rowFor(ch(4))->more.onClick();
    REQUIRE(chain->overlayOpen());
    CHECK(chain->selectedNode().value == 0); // WS-213: «⋯» no selecciona nada ni deja un panel debajo
    CHECK(chain->selectedEdge() == -1);
    // Cerrar el menú sin elegir no cambia nada.
    const int before = r.orders();
    chain->choicePanel().onCancel();
    CHECK_FALSE(chain->overlayOpen());
    CHECK(r.orders() == before);
    CHECK(chain->selectedNode().value == 0);
    // Una fila sin envío no tiene «⋯» que abrir: dice por qué.
    auto* empty = chain->column().rowFor(ch(5)); // el grupo no ofrece fila
    CHECK(empty == nullptr);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws166b widget chain: with SHOW the taps are dimmed with the reason and the level stays alive",
                 "[ws166b][widget][chain][tap][show]")
{
    Rig r;
    r.sendVozToReverb();
    auto* chain = r.chain(1);
    std::vector<std::string> statuses;
    chain->onStatus = [&statuses](const juce::String& s, NoticeClass) { statuses.push_back(s.toStdString()); };
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    chain->refresh();
    auto* row = chain->column().rowFor(ch(4));
    REQUIRE(row != nullptr);
    CHECK(row->data().tapText == "Final del canal"); // sigue diciendo de dónde sale
    row->more.onClick();
    REQUIRE(chain->overlayOpen());
    CHECK(chain->choicePanel().message().toStdString() == routingShowReason());
    for (const auto& e : chain->overlayEntries())
    {
        CHECK(e.dimmed);
        CHECK(e.reason == routingShowReason());
    }
    const int before = r.orders();
    REQUIRE(chain->chooseEntry("tap:in"));
    CHECK(r.orders() == before); // ninguna orden
    REQUIRE_FALSE(statuses.empty());
    CHECK(statuses.back() == routingShowReason());
    CHECK(r.view(1).sends.front().tap.kind == SendTap::Kind::Trim);
    // El nivel y el mute son mezcla: siguen vivos con SHOW.
    chain->column().rowFor(ch(4))->mute.onClick();
    CHECK(r.orders() == before + 1);
    CHECK(r.view(1).sends.front().mute);
    // Post/Pre es toma clásica: con SHOW no cambia.
    chain->column().rowFor(ch(4))->pre.onClick();
    CHECK(r.orders() == before + 1);
}

TEST_CASE_METHOD(JuceFixture, "ws166b widget chain: Recibe de has the same menu for each channel that sends",
                 "[ws166b][widget][chain][tap][receives]")
{
    Rig r;
    r.sendVozToReverb();
    auto* reverb = r.chain(4);
    reverb->openReceives();
    REQUIRE(reverb->receives().isOpen());
    auto* row = reverb->receives().rowFor(ch(1));
    REQUIRE(row != nullptr);
    CHECK(row->more.isVisible());
    CHECK(row->data().tapText == "Final del canal");
    // Los canales que no mandan nada no tienen toma que elegir.
    REQUIRE(reverb->receives().rowFor(ch(2)) != nullptr);
    CHECK_FALSE(reverb->receives().rowFor(ch(2))->more.isVisible());
    row->more.onClick();
    REQUIRE(reverb->overlayOpen());
    CHECK(reverb->choicePanel().title().toStdString() == "Toma del env\xC3\xADo de 1 Voz a 4 Reverb");
    const int before = r.orders();
    REQUIRE(reverb->chooseEntry("tap:pl:3"));
    CHECK(r.orders() == before + 1);
    CHECK(r.view(1).sends.front().tap.kind == SendTap::Kind::Plugin);
    reverb->refresh();
    CHECK(reverb->receives().rowFor(ch(1))->data().tapText == kEqVoz);
}

TEST_CASE_METHOD(JuceFixture, "ws166b widget chain: the canvas marks the node a send takes its signal from",
                 "[ws166b][widget][chain][tap]")
{
    Rig r;
    r.sendVozToReverb();
    auto* chain = r.chain(1);
    chain->refresh();
    CHECK(chain->canvas().tapMarkers().empty()); // la toma clásica sale del fin de canal: sin marca
    chain->column().rowFor(ch(4))->more.onClick();
    REQUIRE(chain->chooseEntry("tap:pl:3"));
    chain->refresh();
    REQUIRE(chain->canvas().tapMarkers().size() == 1);
    CHECK(chain->canvas().tapMarkers().front().node == plNode(3));
    CHECK(chain->canvas().tapMarkers().front().text == "\xE2\x86\x92 Reverb");
    const auto rect = chain->canvas().tapMarkerRectOf(plNode(3));
    REQUIRE_FALSE(rect.empty());
    const auto* box = chain->canvas().geometry().find(plNode(3));
    REQUIRE(box != nullptr);
    CHECK(rect.y >= box->rect.y + box->rect.h); // bajo el nodo, en el hueco entre filas
    CHECK(rect.x >= box->rect.x - 1);
    CHECK(rect.right() <= chain->canvas().contentWidth() + 1);
    // Tomada de la entrada, la marca pasa al nodo de entrada.
    chain->column().rowFor(ch(4))->more.onClick();
    REQUIRE(chain->chooseEntry("tap:in"));
    chain->refresh();
    REQUIRE(chain->canvas().tapMarkers().size() == 1);
    const auto* marked = chain->state().findNode(chain->canvas().tapMarkers().front().node);
    REQUIRE(marked != nullptr);
    CHECK(marked->kind == ChainNodeKind::Input);
    // Y de vuelta a la clásica no queda marca.
    chain->column().rowFor(ch(4))->more.onClick();
    REQUIRE(chain->chooseEntry("tap:out"));
    chain->refresh();
    CHECK(chain->canvas().tapMarkers().empty());
}

// ---- b-CA2: aviso previo de latencia
// ---------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws166b widget chain: Va a warns before changing the latency of the output group and Cancelar changes "
                 "nothing",
                 "[ws166b][widget][chain][latency]")
{
    Rig r;
    auto* chain = r.chain(1);
    chain->column().routeCell().onClick();
    const int before = r.orders();
    REQUIRE(chain->chooseEntry("group:5")); // Voz (1,3 ms) detrás de la Bateria (2,7 ms): 2,7 -> 4,0
    CHECK(r.orders() == before);            // aún no se ha aplicado nada
    REQUIRE(chain->overlayOpen());
    CHECK(chain->routeLatencyWarningOpen());
    CHECK(ids(chain->overlayEntries()) == std::vector<std::string>{"route-latency-keep", "route-latency-apply"});
    // QA N5: «Cambiar» es la acción principal (resaltada); «No cambiar», secundaria.
    REQUIRE(buttonWithText(chain->choicePanel(), "Cambiar") != nullptr);
    CHECK(buttonWithText(chain->choicePanel(), "Cambiar")->isSelected());
    REQUIRE(buttonWithText(chain->choicePanel(), "No cambiar") != nullptr);
    CHECK_FALSE(buttonWithText(chain->choicePanel(), "No cambiar")->isSelected());
    CHECK(chain->choicePanel().title().toStdString() == "\xC2\xBF"
                                                        "Cambiar la salida de \xC2\xAB"
                                                        "Voz\xC2\xBB?");
    const auto changes = routeLatencyChanges(
        r.engine->state(), ch(1),
        [&]
        {
            RouteEntry e;
            e.kind = RouteEntry::Kind::Group;
            e.group = ch(5);
            return e;
        }(),
        channelLatencyFrom(*r.engine));
    REQUIRE(changes.size() == 1);
    CHECK(chain->choicePanel().message().toStdString() == routeLatencyWarningText(changes));
    CHECK(chain->choicePanel().message().toStdString().find("La salida 1-2 pasar\xC3\xA1 de 2,7 a 4,0 ms") == 0);

    REQUIRE(chain->chooseEntry("route-latency-keep")); // Cancelar
    CHECK_FALSE(chain->overlayOpen());
    CHECK_FALSE(chain->routeLatencyWarningOpen());
    CHECK(r.orders() == before);
    CHECK_FALSE(r.view(1).outBus.isValid());

    chain->column().routeCell().onClick();
    REQUIRE(chain->chooseEntry("group:5"));
    REQUIRE(chain->chooseEntry("route-latency-apply")); // Cambiar
    CHECK(r.orders() == before + 1);                    // UNA orden
    CHECK(r.view(1).outBus == ch(5));
    chain->refresh();
    CHECK(chain->column().data().route.toStdString() == "Va a: 5 Bater\xC3\xAD"
                                                        "a");

    // Volver a la salida física también cambia la latencia del grupo de salidas (4,0 -> 2,7): avisa.
    chain->column().routeCell().onClick();
    REQUIRE(chain->chooseEntry("route:1,2"));
    CHECK(chain->routeLatencyWarningOpen());
    CHECK(r.orders() == before + 1);
    REQUIRE(chain->chooseEntry("route-latency-apply"));
    CHECK(r.orders() == before + 2);
    CHECK(r.view(1).out == std::vector<int>{1, 2});
}

TEST_CASE_METHOD(JuceFixture,
                 "ws166b widget chain: Va a does not warn when the latency of the output group does not change",
                 "[ws166b][widget][chain][latency]")
{
    Rig r;
    auto* chain = r.chain(2); // Bombo (0 ms) hacia la Bateria: el grupo ya tardaba 2,7 ms por ella
    chain->column().routeCell().onClick();
    const int before = r.orders();
    REQUIRE(chain->chooseEntry("group:5"));
    CHECK_FALSE(chain->routeLatencyWarningOpen());
    CHECK(r.orders() == before + 1);
    CHECK(r.view(2).outBus == ch(5));
}

TEST_CASE_METHOD(JuceFixture, "ws166b widget rack: the Va a of the strip warns before changing the latency",
                 "[ws166b][widget][rack][latency]")
{
    Rig r;
    r.column(1)->routeRow().onClick();
    REQUIRE(r.rack->routeMenuOpen());
    const int before = r.orders();
    REQUIRE(r.rack->chooseRouteMenuEntry("group:5"));
    CHECK(r.orders() == before);
    REQUIRE(r.rack->channelMenuOpen());
    auto* panel = r.rack->channelMenuPanel();
    REQUIRE(panel != nullptr);
    CHECK(ids(panel->entries()) == std::vector<std::string>{"route-latency-keep", "route-latency-apply"});
    CHECK(panel->message().toStdString().find("La salida 1-2 pasar\xC3\xA1 de 2,7 a 4,0 ms") == 0);
    REQUIRE(r.rack->chooseChannelMenuEntry("route-latency-keep")); // Cancelar
    CHECK_FALSE(r.rack->channelMenuOpen());
    CHECK(r.orders() == before);
    CHECK_FALSE(r.view(1).outBus.isValid());
    r.column(1)->routeRow().onClick();
    REQUIRE(r.rack->chooseRouteMenuEntry("group:5"));
    REQUIRE(r.rack->chooseChannelMenuEntry("route-latency-apply")); // Cambiar
    CHECK(r.orders() == before + 1);
    CHECK(r.view(1).outBus == ch(5));
    CHECK(r.column(1)->routeRow().text().toStdString() == "\xE2\x86\x92 5 Bater\xC3\xAD"
                                                          "a");
    // Un canal que no cambia la latencia del grupo no avisa.
    r.column(2)->routeRow().onClick();
    REQUIRE(r.rack->chooseRouteMenuEntry("group:5"));
    CHECK_FALSE(r.rack->channelMenuOpen());
    CHECK(r.orders() == before + 2);
}

TEST_CASE_METHOD(JuceFixture, "ws166b widget channels: the Salida selector warns before changing the latency",
                 "[ws166b][widget][channels][latency]")
{
    Rig r;
    auto* v = r.channels(1);
    const int before = r.orders();
    const auto groupIndex = static_cast<int>(v->outputOptions().size()); // «→ 5 Baterí-a»: la primera tras las físicas
    REQUIRE(v->choosePatchOption(false, groupIndex));
    CHECK(r.orders() == before);
    REQUIRE(v->confirmOpen());
    CHECK(ids(v->confirmPanel().entries()) == std::vector<std::string>{"route-latency-keep", "route-latency-apply"});
    CHECK(v->confirmPanel().message().toStdString().find("La salida 1-2 pasar\xC3\xA1 de 2,7 a 4,0 ms") == 0);
    CHECK(v->confirmPanel().title().toStdString() == "\xC2\xBF"
                                                     "Cambiar la salida de \xC2\xAB"
                                                     "Voz\xC2\xBB?");
    v->confirmPanel().onChoose("route-latency-keep");
    CHECK_FALSE(v->confirmOpen());
    CHECK(r.orders() == before);
    REQUIRE(v->choosePatchOption(false, groupIndex));
    v->confirmPanel().onChoose("route-latency-apply");
    CHECK(r.orders() == before + 1);
    CHECK(r.view(1).outBus == ch(5));
    // Una salida física que cambia la latencia del grupo de salidas también avisa: «Sin salida» deja a los demás en
    // 2,7.
    v->selectChannel(ch(1));
    REQUIRE(v->choosePatchOption(false, 0)); // «Sin salida»
    // Voz salía por el grupo (4,0 ms) y se queda sin salida: Sal 1-2 baja de 4,0 a 2,7 ms.
    REQUIRE(v->confirmOpen());
    CHECK(v->confirmPanel().message().toStdString().find("La salida 1-2 pasar\xC3\xA1 de 4,0 a 2,7 ms") == 0);
    v->confirmPanel().onChoose("route-latency-keep");
    CHECK(r.view(1).outBus == ch(5)); // Cancelar: sigue por el grupo
}

// ---- b-CA1: quitar un grupo
// ----------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws166b widget rack: removing a group asks first, says who goes out through it and the channels keep "
                 "sounding through the physical outputs",
                 "[ws166b][widget][rack][remove]")
{
    Rig r;
    REQUIRE(r.engine->setChannelOutBus(ch(2), ch(5)) == CommandResult::Ok);
    REQUIRE(r.engine->setChannelOutBus(ch(3), ch(5)) == CommandResult::Ok);
    auto* group = r.column(5);
    REQUIRE(group != nullptr);
    r.rack->openChannelMenu(ch(5));
    REQUIRE(r.rack->channelMenuOpen());
    REQUIRE(r.rack->chooseChannelMenuEntry("remove-channel"));
    REQUIRE(r.rack->channelMenuOpen()); // pide confirmación: ya no se quita sin preguntar
    auto* panel = r.rack->channelMenuPanel();
    REQUIRE(panel != nullptr);
    CHECK(panel->message().toStdString() ==
          "Salen por \xC3\xA9l: 2 Bombo, 3 Caja; pasar\xC3\xA1n a Sal 1-2. 1 plugin se descargar\xC3\xA1.");
    CHECK(ids(panel->entries()) == std::vector<std::string>{"remove-keep", "remove-confirm"});
    const int before = r.orders();
    REQUIRE(r.rack->chooseChannelMenuEntry("remove-keep"));
    CHECK(r.orders() == before);
    CHECK(r.engine->state().channels.size() == 6);

    r.rack->openChannelMenu(ch(5));
    REQUIRE(r.rack->chooseChannelMenuEntry("remove-channel"));
    REQUIRE(r.rack->chooseChannelMenuEntry("remove-confirm"));
    CHECK(r.orders() == before + 1);
    REQUIRE(r.engine->state().channels.size() == 5);
    for (const auto id : {2u, 3u})
    {
        CHECK_FALSE(r.view(id).outBus.isValid());
        CHECK(r.view(id).out == std::vector<int>{1, 2});
        CHECK(r.column(id)->routeRow().text().toStdString() == "\xE2\x86\x92 Sal 1-2"); // ya no «→ ?»
    }
}

TEST_CASE_METHOD(JuceFixture, "ws166b widget chain and channels: the same warning when removing a group",
                 "[ws166b][widget][chain][channels][remove]")
{
    Rig r;
    REQUIRE(r.engine->setChannelOutBus(ch(2), ch(5)) == CommandResult::Ok);
    auto* chain = r.chain(5);
    chain->requestRemoveChannel();
    REQUIRE(chain->overlayOpen());
    CHECK(chain->choicePanel().message().toStdString() ==
          "Salen por \xC3\xA9l: 2 Bombo; pasar\xC3\xA1 a Sal 1-2. 1 plugin se descargar\xC3\xA1.");
    CHECK(ids(chain->overlayEntries()) == std::vector<std::string>{"remove-keep", "remove-confirm"});
    chain->choicePanel().onCancel();
    CHECK_FALSE(chain->overlayOpen());
    auto* v = r.channels(5);
    v->requestRemove();
    REQUIRE(v->confirmOpen());
    CHECK(v->confirmPanel().message().toStdString() ==
          "Salen por \xC3\xA9l: 2 Bombo; pasar\xC3\xA1 a Sal 1-2. 1 plugin se descargar\xC3\xA1.");
    CHECK(r.engine->state().channels.size() == 6);
    REQUIRE(v->confirmRemove(true));
    CHECK(r.engine->state().channels.size() == 5);
    CHECK(r.view(2).out == std::vector<int>{1, 2});
    CHECK_FALSE(r.view(2).outBus.isValid());
}

// ---- objetivos táctiles y ayuda
// --------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws166b widget: the new controls are touch targets and have help",
                 "[ws166b][widget][touch][help]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO("densidad " << static_cast<int>(density));
        Rig r(density);
        r.sendVozToReverb();
        auto* chain = r.chain(1);
        chain->refresh();
        auto* row = chain->column().rowFor(ch(4));
        REQUIRE(row != nullptr);
        CHECK(row->more.getHeight() >= expectedTarget(density));
        CHECK(row->more.getWidth() >= expectedTarget(density));
        CHECK(row->more.getBounds().getRight() <= row->open.getX()); // no se montan
        CHECK(row->mute.getBounds().getRight() <= row->more.getX());
        CHECK(help::idOf(row->more) == "chain.col-send-more");
        row->more.onClick();
        REQUIRE(chain->overlayOpen());
        chain->choicePanel().setBounds(chain->getLocalBounds());
        std::vector<juce::Component*> buttons;
        std::function<void(juce::Component&)> collect = [&](juce::Component& c)
        {
            for (auto* child : c.getChildren())
            {
                if (dynamic_cast<WsButton*>(child) != nullptr && child->isVisible())
                    buttons.push_back(child);
                collect(*child);
            }
        };
        collect(chain->choicePanel());
        REQUIRE(buttons.size() >= 4); // tres tomas y «Cancelar»
        for (auto* b : buttons)
            CHECK(b->getHeight() >= expectedTarget(density));
        chain->choicePanel().onCancel();
    }
    for (const char* id : {"chain.col-send-more", "chain.col-send-tap", "chain.tap-option"})
    {
        const auto* entry = help::find(id);
        REQUIRE(entry != nullptr);
        const std::string text(entry->text);
        CHECK(text.find("hover") == std::string::npos);
        CHECK(text.find("clic derecho") == std::string::npos);
    }
}

// ---- Correcciones tras QA de la parte b
// ---------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws166b qa widget: case d with plugins that have latency is still six taps and two orders and the new "
                 "group never warns about latency",
                 "[ws166b][widget][rack][latency][qa]")
{
    Rig r(Density::Normal, true);
    REQUIRE(r.engine->chainState(ch(2)).totalLatencyMs > 0.0f); // Bombo y Caja llevan latencia de verdad
    REQUIRE(r.engine->chainState(ch(3)).totalLatencyMs > 0.0f);
    const int ordersBefore = r.orders();
    int taps = 0;
    ++taps;
    r.column(2)->routeRow().onClick(); // Va a de Bombo
    REQUIRE(r.rack->routeMenuOpen());
    ++taps;
    REQUIRE(r.rack->chooseRouteMenuEntry("group:new")); // «+ Nuevo grupo…»: nunca avisa de latencia
    CHECK_FALSE(r.rack->channelMenuOpen());
    auto* entry = r.rack->templateEntryPanel();
    REQUIRE(entry != nullptr);
    ++taps;
    entry->setName("Bater\xC3\xAD"
                   "a 2");
    ++taps;
    REQUIRE(entry->submit());
    ++taps;
    r.column(3)->routeRow().onClick(); // Va a de Caja
    REQUIRE(r.rack->routeMenuOpen());
    ++taps;
    REQUIRE(r.rack->chooseRouteMenuEntry("group:7")); // el grupo nuevo, sin latencia propia
    CHECK_FALSE(r.rack->channelMenuOpen());           // sin aviso: el grupo de salidas no cambia de latencia
    CHECK(taps == 6);
    CHECK(r.orders() == ordersBefore + 2);
    CHECK(r.view(2).outBus == ch(7));
    CHECK(r.view(3).outBus == ch(7));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws166b qa widget: two sends from the same node share one mark and a long plugin name is cut with an "
                 "ellipsis inside the row",
                 "[ws166b][widget][chain][tap][qa]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO("densidad " << static_cast<int>(density));
        Rig r(density, true);
        r.sendVozToReverb();
        REQUIRE(r.engine->addSend(ch(1), SendTarget::toBus(ch(5)), false, -9.0f, false) == CommandResult::Ok);
        auto* chain = r.chain(1);
        chain->refresh();
        SendTap after;
        after.kind = SendTap::Kind::Plugin;
        after.plugin = pl(3);
        const auto sends = r.view(1).sends; // copia: cada orden rehace el estado
        for (const auto& s : sends)
            REQUIRE(r.engine->setSendTap(ch(1), s.id, after) == CommandResult::Ok);
        chain->refresh();
        // Una sola marca con los dos destinos.
        REQUIRE(chain->canvas().tapMarkers().size() == 1);
        const auto marker = chain->canvas().tapMarkers().front().text;
        CHECK(marker == "\xE2\x86\x92 Reverb \xC2\xB7 \xE2\x86\x92 Bater\xC3\xAD"
                        "a");
        const auto rect = chain->canvas().tapMarkerRectOf(chain->canvas().tapMarkers().front().node);
        REQUIRE_FALSE(rect.empty());
        // El texto es más ancho que el hueco: se pinta recortado con «…» (drawText con elipsis), nunca fuera del nodo.
        CHECK(rect.w > 0);
        CHECK(rect.right() <= chain->canvas().contentWidth() + 1);
        // La fila: «Toma: Después de «EQ paramétrico…»» no cabe y se recorta dentro de su línea.
        auto* row = chain->column().rowFor(ch(4));
        REQUIRE(row != nullptr);
        const auto text = juce::String::fromUTF8(("Toma: " + row->data().tapText).c_str());
        CHECK(row->data().tapText.find("EQ param") != std::string::npos);
        CHECK(juce::GlyphArrangement::getStringWidthInt(chain->theme().uiFont(density), text) >
              row->tapBounds().getWidth()); // se recorta con «…»
        CHECK(row->tapBounds().getRight() <= row->getWidth());
        CHECK(row->tapBounds().getBottom() <= row->fader.getY());
        // El menú sigue entero: las opciones llevan el nombre completo y caben en una fila de botón.
        row->more.onClick();
        REQUIRE(chain->overlayOpen());
        CHECK(chain->overlayEntries()[1].text.find("EQ param") != std::string::npos);
        chain->choicePanel().onCancel();
    }
}
