// WS-196: lógica pura con un patch que apunta a una entrada o salida que el dispositivo no tiene (la sesión del dueño:
// dispositivo de 2 entradas y 2 salidas, ch3 con in [3] y out [3]). Reproduce la causa del cierre de la beta.12: el
// menú de patch leía el nombre del canal físico 3 en una lista de 2 (`names[ports.front() - 1]`, ChannelsLogic.cpp) y
// el texto basura acababa en std::bad_alloc. Además: rótulos «no disponible» y el patch con el que nace un canal nuevo.
// Sin JUCE. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
ChannelView channelView(std::uint32_t id, std::vector<int> in, std::vector<int> out)
{
    ChannelView c;
    c.id = ChannelId{id};
    c.name = "Canal " + std::to_string(id);
    c.in = std::move(in);
    c.out = std::move(out);
    return c;
}

/// Nombres del dispositivo con capacidad de sobra y esa memoria sobrante «envenenada» (0x7F en cada byte), como la que
/// encontró la beta.12 en el montón tras la lista: una lectura fuera de rango ve un std::string de tamaño 0x7F7F...7F.
/// Determinista: el fallo no depende de lo que haya en el montón de este proceso.
std::vector<std::string> poisonedNames(std::initializer_list<const char*> names)
{
    std::vector<std::string> v;
    v.reserve(names.size() + 6);
    for (const char* n : names)
        v.emplace_back(n);
    auto* spare = reinterpret_cast<unsigned char*>(v.data() + v.size());
    std::memset(spare, 0x7F, (v.capacity() - v.size()) * sizeof(std::string));
    return v;
}

/// La sesión del dueño (autoguardado del 2026-11-14) sobre la Volt 2 (2 entradas, 2 salidas).
RackState ownerState()
{
    RackState st;
    st.io.inputNames = poisonedNames({"INPUT 1", "INPUT 2"});
    st.io.outputNames = poisonedNames({"MONITOR L", "MONITOR R"});
    st.channels = {channelView(1, {}, {1}), channelView(2, {}, {2}), channelView(3, {3}, {3})};
    return st;
}

RackState device(int inputs, int outputs)
{
    RackState st;
    for (int i = 1; i <= inputs; ++i)
        st.io.inputNames.push_back("In " + std::to_string(i));
    for (int i = 1; i <= outputs; ++i)
        st.io.outputNames.push_back("Out " + std::to_string(i));
    return st;
}
} // namespace

TEST_CASE("ws196 logic: patch options of a channel on input 3 of a 2 input device do not throw",
          "[ws196][logic][patch]")
{
    // Sin el arreglo: std::bad_alloc desde patchOptions (la misma excepción y el mismo punto que los tres volcados).
    const auto st = ownerState();
    REQUIRE(st.io.inputNames.size() == 2);
    const auto& ch3 = st.channels[2];
    std::vector<PatchOption> in;
    std::vector<PatchOption> out;
    REQUIRE_NOTHROW(in = patchOptions(st, ch3, true));
    REQUIRE_NOTHROW(out = patchOptions(st, ch3, false));
    // «Sin entrada», el patch vigente (no es ninguno de los que ofrece el dispositivo), Ent 1, Ent 2 y Ent 1-2
    REQUIRE(in.size() == 5);
    CHECK(in[1].label == "Ent 3");
    CHECK(in[1].current);
    CHECK(in[1].ports == std::vector<int>{3});
    REQUIRE(out.size() == 5);
    CHECK(out[1].label == "Sal 3");
    CHECK(out[1].current);
    // Los canales que sí existen siguen con su nombre del dispositivo
    CHECK(in[2].menuText == "Ent 1 \xC2\xB7 INPUT 1");
    CHECK(out[3].menuText == "Sal 2 \xC2\xB7 MONITOR R \xC2\xB7 en uso: Canal 2");
}

TEST_CASE("ws196 logic: the current option on a missing port says it is not available", "[ws196][logic][patch]")
{
    const auto st = ownerState();
    const auto in = patchOptions(st, st.channels[2], true);
    const auto out = patchOptions(st, st.channels[2], false);
    REQUIRE(in.size() == 5);
    CHECK(in[1].menuText == "Ent 3 \xC2\xB7 no disponible");
    CHECK(out[1].menuText == "Sal 3 \xC2\xB7 no disponible");
    // Un patch con una parte presente y otra ausente («Ent 1, 3» hecho con otra interfaz)
    auto mixed = st;
    mixed.channels[2].in = {1, 3};
    const auto opts = patchOptions(mixed, mixed.channels[2], true);
    REQUIRE(opts.size() == 5);
    CHECK(opts[1].label == "Ent 1, 3");
    CHECK(opts[1].menuText == "Ent 1, 3 \xC2\xB7 3 no disponible");
    // Elegir una opción que existe sustituye el patch entero (se puede re-patchear)
    const auto ops = opsToSetPatch(st, st.channels[2].id, true, in[2].ports);
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].ports == std::vector<int>{1});
}

TEST_CASE("ws196 logic: missing ports are known only when the device publishes its channels", "[ws196][logic][labels]")
{
    CHECK(devicePortCount(RackState{}, true) == -1); // sin dispositivo ni conexión: no se marca nada
    CHECK(devicePortCount(device(2, 2), true) == 2);
    CHECK(devicePortCount(device(0, 2), true) == 0); // sólo salida: ninguna entrada existe
    CHECK(missingPorts({3}, 2) == std::vector<int>{3});
    CHECK(missingPorts({1, 3, 3, 4}, 2) == std::vector<int>{3, 4});
    CHECK(missingPorts({3}, -1).empty());
    CHECK(unavailableText({3}, 2) == "no disponible");
    CHECK(unavailableText({3, 4}, 2) == "no disponible");
    CHECK(unavailableText({1, 3}, 2) == "3 no disponible");
    CHECK(unavailableText({1, 3, 4, 6}, 2) == "3-4, 6 no disponible");
    CHECK(unavailableText({1, 2}, 2).empty());
    CHECK(unavailableText({}, 2).empty());
    CHECK(unavailableText({3}, -1).empty());
}

TEST_CASE("ws196 logic: rows, selectors and strip captions label the missing input and output",
          "[ws196][logic][labels]")
{
    const auto st = ownerState();
    const auto& ch3 = st.channels[2];
    // Canales: la fila y los selectores cerrados de la ficha
    const auto rows = channelsRows(st);
    REQUIRE(rows.size() == 3);
    CHECK(rows[2].patchText == "Ent 3 (no disponible) \xC2\xB7 Sal 3 (no disponible)");
    CHECK(rows[2].accessible.find("no disponible") != std::string::npos);
    CHECK(rows[0].patchText == "sin entrada \xC2\xB7 Sal 1");
    CHECK(patchSelectText(ch3, true, 2) == "Ent 3 \xC2\xB7 no disponible");
    CHECK(patchSelectText(ch3, false, 2) == "Sal 3 \xC2\xB7 no disponible");
    CHECK(patchSelectText(ch3, true, -1) == "Ent 3"); // sin dispositivo conocido, como antes
    CHECK(patchSelectText(st.channels[0], true, 2) == "Sin entrada");
    // Rack (cabecera de la tira) y Directo
    CHECK(stripOriginCaption(ch3, 2, 2) == "Ent 3 \xC2\xB7 no disponible");
    CHECK(sourceCaption(ch3, 2) == "Ent 3 \xC2\xB7 no disponible");
    CHECK(stripOriginCaption(channelView(4, {1}, {3}), 2, 2) == "Ent 1 \xC2\xB7 Sal 3 no disponible");
    CHECK(stripOriginCaption(channelView(4, {1}, {1, 2}), 2, 2) == "Ent 1 \xC2\xB7 mono");
    CHECK(stripOriginCaption(channelView(4, {1, 2}, {1, 2}), 2, 2) == "Ent 1-2 \xC2\xB7 est\xC3\xA9reo");
    // Sin dispositivo conocido, los textos de siempre
    CHECK(stripOriginCaption(ch3) == "Ent 3 \xC2\xB7 mono");
    CHECK(sourceCaption(ch3) == "Ent 3");
    CHECK(patchSummaryText(ch3) == "Ent 3 \xC2\xB7 Sal 3");
    // Al volver un dispositivo con más canales, sin marcas
    CHECK(stripOriginCaption(ch3, 4, 4) == "Ent 3 \xC2\xB7 mono");
    CHECK(patchSummaryText(ch3, 4, 4) == "Ent 3 \xC2\xB7 Sal 3");
}

TEST_CASE("ws196 logic: the output section has no meter for an output the device does not have",
          "[ws196][logic][labels]")
{
    auto st = ownerState();
    CHECK(usedOutputs(st) == (std::vector<int>{1, 2})); // la salida 3 de ch3 no existe en la Volt 2
    st.io.outputNames.push_back("Out 3");
    CHECK(usedOutputs(st) == (std::vector<int>{1, 2, 3})); // vuelve un dispositivo con la salida 3
    RackState unknown;                                     // sin dispositivo conocido, como antes
    unknown.channels = st.channels;
    CHECK(usedOutputs(unknown) == (std::vector<int>{1, 2, 3}));
}

TEST_CASE("ws196 logic: a new channel takes the next free input that exists and the main output", "[ws196][logic][add]")
{
    // La sesión del dueño antes del tercer canal: ch1 y ch2 sin entrada, salidas 1 y 2 por separado.
    auto st = device(2, 2);
    st.channels = {channelView(1, {}, {1}), channelView(2, {}, {2})};
    auto p = newChannelPatch(st);
    CHECK(p.in == std::vector<int>{1});  // la entrada 1 está libre: nadie la usa
    CHECK(p.out == std::vector<int>{1}); // empate entre [1] y [2]: la del primero
    CHECK(p.notice.empty());

    // Sesión nueva: la primera entrada y el par principal 1-2; los siguientes siguen a los demás.
    st = device(2, 2);
    p = newChannelPatch(st);
    CHECK(p.in == std::vector<int>{1});
    CHECK(p.out == (std::vector<int>{1, 2}));
    st.channels.push_back(channelView(1, p.in, p.out));
    p = newChannelPatch(st);
    CHECK(p.in == std::vector<int>{2});
    CHECK(p.out == (std::vector<int>{1, 2}));
    st.channels.push_back(channelView(2, p.in, p.out));

    // Sin entradas libres: nace sin entrada y se avisa; nunca «Ent 3».
    p = newChannelPatch(st);
    CHECK(p.in.empty());
    CHECK(p.out == (std::vector<int>{1, 2}));
    CHECK(p.notice == "Canal creado sin entrada: el dispositivo no tiene m\xC3\xA1s");

    // Un canal que sale por una salida que el dispositivo no tiene no cuenta como «principal».
    st = device(2, 2);
    st.channels = {channelView(1, {1}, {3}), channelView(2, {2}, {3})};
    p = newChannelPatch(st);
    CHECK(p.in.empty());
    CHECK(p.out == (std::vector<int>{1, 2}));

    // La mayoría manda; los buses no cuentan.
    st = device(8, 8);
    st.channels = {channelView(1, {1}, {3, 4}), channelView(2, {2}, {1, 2}), channelView(3, {4}, {1, 2})};
    auto bus = channelView(4, {}, {5, 6});
    bus.bus = true;
    st.channels.push_back(bus);
    p = newChannelPatch(st);
    CHECK(p.in == std::vector<int>{3});
    CHECK(p.out == (std::vector<int>{1, 2}));

    // Dispositivo sólo de salida, de una sola salida y sin dispositivo
    p = newChannelPatch(device(0, 2));
    CHECK(p.in.empty());
    CHECK(p.notice == "Canal creado sin entrada: el dispositivo no tiene entradas");
    p = newChannelPatch(device(1, 1));
    CHECK(p.in == std::vector<int>{1});
    CHECK(p.out == std::vector<int>{1});
    p = newChannelPatch(RackState{});
    CHECK(p.in.empty());
    CHECK(p.out == (std::vector<int>{1, 2}));
    CHECK(p.notice == "Canal creado sin entrada: no hay dispositivo de audio abierto");

    // Un 32x32: la siguiente libre aunque haya huecos
    st = device(32, 32);
    st.channels = {channelView(1, {1}, {1, 2}), channelView(2, {2, 3}, {1, 2}), channelView(3, {5}, {1, 2})};
    CHECK(newChannelPatch(st).in == std::vector<int>{4});
}

TEST_CASE("ws196 logic: adding a channel reports the notice when it is born without input", "[ws196][logic][add]")
{
    auto st = device(1, 2);
    st.channels = {channelView(1, {1}, {1, 2})};
    const auto ops = opsToAdd(st, false);
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].notice == "Canal creado sin entrada: el dispositivo no tiene m\xC3\xA1s");
    CHECK(channelOpDoneText(ops[0]) == ops[0].notice);
    st.io.inputNames.push_back("In 2");
    const auto ok = opsToAdd(st, false);
    REQUIRE(ok.size() == 1);
    CHECK(ok[0].notice.empty());
    CHECK(channelOpDoneText(ok[0]) == "Canal a\xC3\xB1"
                                      "adido");
    CHECK(opsToAdd(st, true)[0].notice.empty()); // un bus no tiene entrada física
}

TEST_CASE("ws196 logic: the simulated engine adds channels with the same default patch", "[ws196][logic][add]")
{
    SessionModel s;
    s.id = "ws196";
    s.name = "WS-196";
    ChannelModel c1;
    c1.id = ChannelId{1};
    c1.name = "Canal 1";
    c1.out = {1};
    ChannelModel c2 = c1;
    c2.id = ChannelId{2};
    c2.name = "Canal 2";
    c2.out = {2};
    s.channels = {c1, c2};
    s.nextId.ch = 3;
    MockEngine engine(s, EditionLimits::unlimited());
    engine.simulateDevicePorts(2, 2); // la Volt 2
    REQUIRE(engine.addChannel("Canal 3") == CommandResult::Ok);
    REQUIRE(engine.addChannel("Canal 4") == CommandResult::Ok);
    REQUIRE(engine.addChannel("Canal 5") == CommandResult::Ok);
    const auto& st = engine.state();
    REQUIRE(st.channels.size() == 5);
    CHECK(st.channels[2].in == std::vector<int>{1}); // antes: in [3] / out [3]
    CHECK(st.channels[2].out == std::vector<int>{1});
    CHECK(st.channels[3].in == std::vector<int>{2});
    CHECK(st.channels[4].in.empty()); // ya no quedan entradas
    for (const auto& c : st.channels)
    {
        INFO(c.name);
        CHECK(missingPorts(c.in, 2).empty());
        CHECK(missingPorts(c.out, 2).empty());
    }
}

TEST_CASE("ws196 logic: the simulated engine keeps a patch to missing ports when the device shrinks", "[ws196][logic]")
{
    SessionModel s;
    s.id = "ws196";
    s.name = "WS-196";
    ChannelModel c3;
    c3.id = ChannelId{3};
    c3.name = "Canal 3";
    c3.in = {3};
    c3.out = {3};
    s.channels = {c3};
    s.nextId.ch = 4;
    MockEngine engine(s, EditionLimits::unlimited());
    engine.simulateDevicePorts(2, 2); // como el motor real: el patch no se recorta
    CHECK(engine.state().io.inputNames.size() == 2);
    CHECK(engine.state().channels[0].in == std::vector<int>{3});
    CHECK(engine.state().channels[0].out == std::vector<int>{3});
}
