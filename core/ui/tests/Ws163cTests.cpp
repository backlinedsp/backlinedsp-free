// WS-163 (c): lógica pura de «+ Bus de efecto» y «Recibe de» (sin JUCE): `busReceives` (el rótulo «RECIBE DE · N
// canales» y su resumen), `busReceiveRows` (las mismas filas que la columna, una por canal), `effectBusRequest` (el bus
// nuevo con su plugin y el envío cerrado), la proyección del lienzo de un bus sin los envíos que le llegan y la razón
// por la que la Entrada de un bus no lleva ⊕. Nombres de TEST_CASE sólo ASCII; etiqueta [ws163c].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

using namespace chain_test;

namespace
{
constexpr const char* kMinus = "\xE2\x88\x92"; // «−»

std::string minus(const char* digits)
{
    return std::string(kMinus) + digits;
}

/// ch1 Voz, ch2 Bajo, ch3 Bus FX (bus), ch4 Guitarra, más el bus ch5 «Delay».
std::unique_ptr<MockEngine> engineWithDelay()
{
    auto e = makeEngine();
    REQUIRE(e->addBus("Delay", 2) == CommandResult::Ok);
    return e;
}

PluginDescription describe(const char* name, const char* category)
{
    PluginDescription d;
    d.ref.format = PluginFormatId::Vst3;
    d.ref.uid = std::string("uid-") + name;
    d.ref.name = name;
    d.category = category;
    return d;
}

const ChainNodeView* firstOf(const ChainState& state, ChainNodeKind kind)
{
    for (const auto& n : state.nodes)
        if (n.kind == kind)
            return &n;
    return nullptr;
}

int countOf(const ChainState& state, ChainNodeKind kind)
{
    return static_cast<int>(std::count_if(state.nodes.begin(), state.nodes.end(),
                                          [kind](const ChainNodeView& n) { return n.kind == kind; }));
}
} // namespace

TEST_CASE("ws163c logic: busReceives counts the channels that already send, with its title and summary", "[ws163c]")
{
    auto e = makeEngine();
    // Nadie le manda al bus: ningún canal y una invitación a enviarle uno.
    auto none = busReceives(e->state(), ch(3));
    CHECK(none.channels == 0);
    CHECK(none.title == "RECIBE DE \xC2\xB7 ning\xC3\xBAn canal");
    CHECK(none.summary == "Toca para enviarle un canal");

    // Uno: singular y su nivel sin ceros sobrantes.
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(ch(3)), false, -12.0f, false) == CommandResult::Ok);
    auto one = busReceives(e->state(), ch(3));
    CHECK(one.channels == 1);
    CHECK(one.title == "RECIBE DE \xC2\xB7 1 canal");
    CHECK(one.summary == "1 Voz " + minus("12"));

    // Tres: los dos primeros por orden de canal y «+1» por el resto.
    REQUIRE(e->addSend(ch(2), SendTarget::toBus(ch(3)), false, -15.5f, false) == CommandResult::Ok);
    REQUIRE(e->addSend(ch(4), SendTarget::toBus(ch(3)), false, -3.0f, false) == CommandResult::Ok);
    auto three = busReceives(e->state(), ch(3));
    CHECK(three.channels == 3);
    CHECK(three.title == "RECIBE DE \xC2\xB7 3 canales");
    CHECK(three.summary == "1 Voz " + minus("12") + " \xC2\xB7 2 Bajo " + minus("15,5") + " \xC2\xB7 +1");

    // Un envío cerrado (−∞) cuenta como canal que manda y se lee «−∞».
    auto closed = engineWithDelay();
    REQUIRE(closed->addSend(ch(1), SendTarget::toBus(ch(5)), false, kNewSendClosedDb, false) == CommandResult::Ok);
    const auto text = busReceives(closed->state(), ch(5));
    CHECK(text.channels == 1);
    CHECK(text.summary == "1 Voz " + std::string(kMinus) + "\xE2\x88\x9E");

    // Un canal que no es un bus, o que no existe, no recibe nada.
    CHECK(busReceives(e->state(), ch(1)) == BusReceives{});
    CHECK(busReceives(e->state(), ch(99)) == BusReceives{});
}

TEST_CASE("ws163c logic: busReceiveRows is one row per channel, the same row the column of that channel shows",
          "[ws163c]")
{
    auto e = engineWithDelay();
    REQUIRE(e->addSend(ch(2), SendTarget::toBus(ch(3)), false, -9.0f, false) == CommandResult::Ok);
    REQUIRE(e->addSend(ch(2), SendTarget::toBus(ch(5)), true, -20.0f, false) == CommandResult::Ok);
    const auto rows = busReceiveRows(e->state(), ch(3), false);
    // Todos los canales menos el propio bus, en orden de canal: 1 Voz, 2 Bajo, 4 Guitarra y 5 Delay.
    REQUIRE(rows.size() == 4);
    CHECK(rows[0].from == ch(1));
    CHECK(rows[1].from == ch(2));
    CHECK(rows[2].from == ch(4));
    CHECK(rows[3].from == ch(5));
    for (const auto& row : rows)
        CHECK(row.bus == ch(3));
    CHECK(rows[0].fromName == "1 Voz");
    CHECK(rows[1].fromName == "2 Bajo");

    // Sin envío: −∞ y no existe; con envío: su nivel. Es la fila que daría `channelSendRows` de ese canal.
    CHECK_FALSE(rows[0].exists());
    CHECK(rows[0].gainDb == kMinDb);
    REQUIRE(rows[1].exists());
    CHECK(rows[1].gainDb == -9.0f);
    for (const auto& row : rows)
    {
        const auto column = channelSendRows(e->state(), row.from, false);
        const auto same =
            std::find_if(column.begin(), column.end(), [&row](const SendRow& r) { return r.bus == row.bus; });
        REQUIRE(same != column.end());
        CHECK(*same == row);
    }

    // «Delay» (5) es un bus que no manda ni recibe nada: puede mandar a «Bus FX» y su fila no está bloqueada.
    CHECK(rows[3].locked == false);
    // Un bus que no existe, o que no lo es, no tiene panel.
    CHECK(busReceiveRows(e->state(), ch(1), false).empty());
    CHECK(busReceiveRows(e->state(), ch(99), false).empty());
}

TEST_CASE("ws163c logic: busReceiveRows locks the rows that would close a loop and, with SHOW, the ones without a send",
          "[ws163c]")
{
    auto e = engineWithDelay();
    // Bus FX (3) ya manda al Delay (5): el Delay no puede mandar al Bus FX (cerraría un bucle).
    REQUIRE(e->addSend(ch(3), SendTarget::toBus(ch(5)), false, -6.0f, false) == CommandResult::Ok);
    const auto rows = busReceiveRows(e->state(), ch(3), false);
    const auto delay = std::find_if(rows.begin(), rows.end(), [](const SendRow& r) { return r.from == ch(5); });
    REQUIRE(delay != rows.end());
    CHECK(delay->locked);
    CHECK_FALSE(delay->lockedReason.empty());
    CHECK_FALSE(delay->exists());

    // Con SHOW: las filas sin envío quedan bloqueadas con el motivo; las que ya existen siguen vivas.
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(ch(3)), false, -12.0f, false) == CommandResult::Ok);
    const auto show = busReceiveRows(e->state(), ch(3), true);
    const auto voz = std::find_if(show.begin(), show.end(), [](const SendRow& r) { return r.from == ch(1); });
    const auto bajo = std::find_if(show.begin(), show.end(), [](const SendRow& r) { return r.from == ch(2); });
    REQUIRE(voz != show.end());
    REQUIRE(bajo != show.end());
    CHECK(voz->exists());
    CHECK_FALSE(voz->locked);
    CHECK_FALSE(bajo->exists());
    CHECK(bajo->locked);
    CHECK(bajo->lockedReason == sendMissingShowReason());
}

TEST_CASE("ws163c logic: effectBusRequest names the bus by family and opens the send closed, post-fader and stereo",
          "[ws163c]")
{
    auto e = engineWithDelay();
    const auto reverb = describe("Reverb Sala", "Fx|Reverb");
    const auto request = effectBusRequest(e->state(), ch(1), reverb);
    CHECK(request.name == "Reverb");
    CHECK(request.width == 2);
    CHECK(request.from == ch(1));
    CHECK_FALSE(request.pre);
    CHECK_FALSE(request.mute);
    CHECK_FALSE(request.createSend); // sin envio (ADR-0013 decision 2)
    CHECK(request.gainDb == kNewSendClosedDb);
    REQUIRE(request.plugin.has_value());
    CHECK(request.plugin->uid == "uid-Reverb Sala");

    // Otro plugin que no es reverb: el bus se llama como el plugin.
    const auto eq = describe("EQ Plato", "Fx|EQ");
    CHECK(effectBusRequest(e->state(), ch(2), eq).name == "EQ Plato");

    // Si ya hay un canal con ese nombre, se numera.
    REQUIRE(e->addBus("Reverb", 2) == CommandResult::Ok);
    CHECK(effectBusRequest(e->state(), ch(1), reverb).name == "Reverb 2");
}

TEST_CASE("ws163c logic: the request creates bus and plugin in one order with no send and the new row is at -inf",
          "[ws163c]")
{
    auto e = makeEngine();
    int orders = 0;
    e->setListener([&orders](const RackChange&) { ++orders; });
    const auto before = e->state().channels.size();
    const auto request = effectBusRequest(e->state(), ch(1), describe("Reverb Sala", "Fx|Reverb"));
    CHECK_FALSE(request.createSend); // ADR-0013 decision 2: el envio nace al soltar el fader de la fila
    REQUIRE(e->addBusWithPlugin(request) == CommandResult::Ok);
    CHECK(orders == 1); // una sola orden: no hay estados intermedios
    REQUIRE(e->state().channels.size() == before + 1);
    const auto& bus = e->state().channels.back();
    CHECK(bus.bus);
    CHECK(bus.name == "Reverb");
    CHECK(bus.slots.size() == 1);
    CHECK(bus.out == e->state().channels[0].out); // sale por la salida de este canal
    CHECK(e->state().channels[0].sends.empty());  // y ningun canal tiene un envio a el, ni cerrado

    // La fila del bus nuevo en la columna del canal: como cualquier fila sin envio, a −∞ y sin crear.
    const auto rows = channelSendRows(e->state(), ch(1), false);
    const auto row = std::find_if(rows.begin(), rows.end(), [&bus](const SendRow& r) { return r.bus == bus.id; });
    REQUIRE(row != rows.end());
    CHECK_FALSE(row->exists());
    CHECK(row->gainDb == kMinDb);
    CHECK_FALSE(row->locked);

    // Al soltar su fader se crea el envio (la parte b): ahora la fila existe con ese nivel.
    // WS-240: el id se copia antes: addSend cambia el estado y `bus` (referencia a channels.back()) queda colgando
    // (en Windows se leia la memoria liberada sin que fallara; en macOS no).
    const auto busId = bus.id;
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(busId), false, -12.0f, false) == CommandResult::Ok);
    const auto after = channelSendRows(e->state(), ch(1), false);
    const auto made = std::find_if(after.begin(), after.end(), [busId](const SendRow& r) { return r.bus == busId; });
    REQUIRE(made != after.end());
    CHECK(made->exists());
    CHECK(made->gainDb == -12.0f);
    e->setListener({});

    // Con `createSend` el bus nace ademas con su envio (el camino de WS-162, que sigue valiendo para quien lo pida).
    auto with = makeEngine();
    auto request2 = effectBusRequest(with->state(), ch(1), describe("Reverb Sala", "Fx|Reverb"));
    request2.createSend = true;
    REQUIRE(with->addBusWithPlugin(request2) == CommandResult::Ok);
    CHECK(with->state().channels[0].sends.size() == 1);
}

TEST_CASE("ws163c logic: the canvas of a bus has no block for the sends that arrive and says RECIBE DE in its Input",
          "[ws163c]")
{
    auto e = makeEngine();
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(ch(3)), false, -12.0f, false) == CommandResult::Ok);
    REQUIRE(e->addSend(ch(2), SendTarget::toBus(ch(3)), true, -15.0f, false) == CommandResult::Ok);
    const auto full = e->chainState(ch(3));
    REQUIRE(full.valid);
    REQUIRE(full.isBus);
    // El estado completo (informe y latencia) conserva los dos envíos que llegan como bloques «Otro canal».
    REQUIRE(countOf(full, ChainNodeKind::External) == 2);

    auto canvas = consoleCanvas(full);
    CHECK(countOf(canvas, ChainNodeKind::External) == 0); // ya no son bloques del lienzo
    const auto* input = firstOf(canvas, ChainNodeKind::Input);
    REQUIRE(input != nullptr);
    // Ningún cable llega ya a la Entrada: los envíos entrantes dejan de ser cables del lienzo.
    CHECK(std::none_of(canvas.edges.begin(), canvas.edges.end(),
                       [input](const ChainEdgeView& e2) { return e2.to == input->id; }));
    // La Entrada pasa a ser la primera columna (la de los envíos quedó vacía).
    CHECK(input->column == 0);
    const auto* plugin = firstOf(canvas, ChainNodeKind::Plugin);
    REQUIRE(plugin != nullptr);
    CHECK(plugin->column == 1);

    applyBusReceives(canvas, busReceives(e->state(), ch(3)));
    CHECK(firstOf(canvas, ChainNodeKind::Input)->label == "RECIBE DE \xC2\xB7 2 canales");
    CHECK(firstOf(canvas, ChainNodeKind::Input)->badge == "1 Voz " + minus("12") + " \xC2\xB7 2 Bajo " + minus("15"));

    // Por qué la Entrada de un bus no lleva ⊕: ya no recibe cables (los envíos son una lista) y `hasJoin` no la cuenta.
    CHECK_FALSE(hasJoin(*firstOf(canvas, ChainNodeKind::Input)));

    // Un canal normal no cambia: `applyBusReceives` no toca su Entrada.
    auto voz = consoleCanvas(e->chainState(ch(1)));
    const auto label = firstOf(voz, ChainNodeKind::Input)->label;
    applyBusReceives(voz, busReceives(e->state(), ch(1)));
    CHECK(firstOf(voz, ChainNodeKind::Input)->label == label);
}

TEST_CASE("ws163c logic: the keys of another channel stay as blocks and only the arriving sends are removed",
          "[ws163c]")
{
    auto e = makeEngine();
    // Una entrada de otro canal que alimenta una key por routing (ChannelInput) sigue siendo un bloque del lienzo.
    REQUIRE(e->addSend(ch(1), SendTarget::toBus(ch(3)), false, -12.0f, false) == CommandResult::Ok);
    auto full = e->chainState(ch(3));
    ChainNodeView other;
    other.id = inNode(4);
    other.kind = ChainNodeKind::External;
    other.owner = ch(4);
    other.label = "Entrada de Guitarra";
    full.nodes.push_back(other);
    const auto canvas = consoleCanvas(full);
    CHECK(countOf(canvas, ChainNodeKind::External) == 1);
    CHECK(canvas.findNode(inNode(4)) != nullptr);
}

TEST_CASE("ws163c logic: the texts of the effect bus button say what they do", "[ws163c]")
{
    CHECK(effectBusButtonText() == "+ Bus de efecto");
    CHECK(effectBusShowReason().find("SHOW") != std::string::npos);
    CHECK(effectBusCreatedText("Reverb").find("Reverb") != std::string::npos);
    CHECK(effectBusCreatedText("Reverb").find("sube") != std::string::npos);
}
