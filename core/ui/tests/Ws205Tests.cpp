// WS-205: el pie de la tira del Rack dice por dónde sale el canal y a qué buses manda («→ Sal 1-2», «↗ Reverb −12 ·
// Delay −∞») y se cambia con «Va a». Lógica pura y motor simulado (MockEngine), sin JUCE: `stripRoute` (texto, recortes
// con «+N» y «…»), `routeEntries` / `applyRoute` (la lista de «Va a» y la orden que sale) y la altura del pie. Nombres
// de TEST_CASE sólo ASCII (ctest en Windows).

#include "ChainTestSupport.h"
#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ColumnLayout.h"
#include "backlinedsp/ui/rack/RackGrid.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
const std::string kMinus = "\xE2\x88\x92"; // −
const std::string kInf = "\xE2\x88\x9E";   // ∞
const std::string kDot = "\xC2\xB7";       // ·
const std::string kArrow = "\xE2\x86\x92"; // →
const std::string kNorth = "\xE2\x86\x97"; // ↗
const std::string kDots = "\xE2\x80\xA6";  // …

int codepoints(const std::string& s)
{
    int n = 0;
    for (const unsigned char c : s)
        n += (c & 0xC0) != 0x80 ? 1 : 0;
    return n;
}

ChannelView channel(std::uint32_t id, const char* name, std::vector<int> out)
{
    ChannelView c;
    c.id = ChannelId{id};
    c.name = name;
    c.out = std::move(out);
    return c;
}

SendLine busSend(std::uint32_t bus, float gainDb, bool mute = false)
{
    SendLine s;
    s.toBus = ChannelId{bus};
    s.gainDb = gainDb;
    s.mute = mute;
    return s;
}

/// Un dispositivo de `outputs` salidas y: 1 «Bajo DI» con envíos a 2 «Reverb» (−12 dB) y 3 «Delay» (cerrado).
RackState rackWith(int outputs)
{
    RackState st;
    for (int i = 1; i <= outputs; ++i)
    {
        st.io.inputNames.push_back("In " + std::to_string(i));
        st.io.outputNames.push_back("Out " + std::to_string(i));
    }
    st.channels = {channel(1, "Bajo DI", {1, 2}), channel(2, "Reverb", {1, 2}), channel(3, "Delay", {1, 2})};
    st.channels[0].sends = {busSend(2, -12.0f), busSend(3, kMinDb)};
    return st;
}
} // namespace

// ---- CA1: el texto de la ruta ---------------------------------------------------------------------------------------

TEST_CASE("ws205 route: the output reads Sal 1-2, Sal 1 3, Sin salida and Sal 3 no disponible on a 2 output device",
          "[ws205][logic][route]")
{
    auto st = rackWith(2);
    CHECK(stripRoute(st, ChannelId{1}, 40, 2).out == kArrow + " Sal 1-2");
    CHECK_FALSE(stripRoute(st, ChannelId{1}, 40, 2).outMissing);

    st.channels[1].out = {1, 3};
    // Sin saber qué dispositivo hay (-1) la salida salteada se lee tal cual y no se marca nada.
    CHECK(stripRoute(st, ChannelId{2}, 40, -1).out == kArrow + " Sal 1, 3");
    CHECK_FALSE(stripRoute(st, ChannelId{2}, 40, -1).outMissing);
    // Con un dispositivo de 2 salidas, la 3 no existe: se dice (WS-196) y el color no es la única señal.
    const auto partial = stripRoute(st, ChannelId{2}, 40, 2);
    CHECK(partial.out == kArrow + " Sal 1, 3 " + kDot + " 3 no disponible");
    CHECK(partial.outMissing);

    st.channels[1].out = {};
    CHECK(stripRoute(st, ChannelId{2}, 40, 2).out == "Sin salida");
    CHECK_FALSE(stripRoute(st, ChannelId{2}, 40, 2).outMissing);

    st.channels[1].out = {3};
    const auto missing = stripRoute(st, ChannelId{2}, 40, 2);
    CHECK(missing.out == kArrow + " Sal 3 " + kDot + " no disponible");
    CHECK(missing.outMissing);
    // El mismo canal en un dispositivo de 8 salidas ya no lleva el rótulo.
    CHECK(stripRoute(st, ChannelId{2}, 40, 8).out == kArrow + " Sal 3");

    // Un canal que no existe da una ruta vacía (nada que pintar).
    const auto none = stripRoute(st, ChannelId{99}, 40, 2);
    CHECK(none.out.empty());
    CHECK(none.sends.empty());
}

TEST_CASE("ws205 route: the sends read Reverb -12 and Delay -inf and fold into +N when they do not fit",
          "[ws205][logic][route]")
{
    const auto st = rackWith(2);
    const auto full = stripRoute(st, ChannelId{1}, 40, 2);
    CHECK(full.sends == kNorth + " Reverb " + kMinus + "12 " + kDot + " Delay " + kMinus + kInf);
    CHECK(full.sendCount == 2);
    CHECK(full.sendsHidden == 0);
    CHECK(busSendCount(st.channels[0]) == 2);

    // Un canal sin envíos a buses no tiene línea de envíos.
    CHECK(stripRoute(st, ChannelId{2}, 40, 2).sends.empty());
    CHECK(stripRoute(st, ChannelId{2}, 40, 2).sendCount == 0);

    // Al pasar de `maxChars` se resume: queda el primero y «+N» con los demás.
    const std::string fullText = full.sends;
    REQUIRE(codepoints(fullText) == 23);
    const auto folded = stripRoute(st, ChannelId{1}, 22, 2);
    CHECK(folded.sends == kNorth + " Reverb " + kMinus + "12 +1");
    CHECK(folded.sendsHidden == 1);
    CHECK(folded.sendCount == 2);
    // Justo en el límite todavía caben los dos.
    CHECK(stripRoute(st, ChannelId{1}, 23, 2).sends == fullText);

    // Con tres envíos y poco sitio, «+2».
    auto three = st;
    three.channels.push_back(channel(4, "Coro", {1, 2}));
    three.channels[0].sends.push_back(busSend(4, 3.0f));
    const auto narrow = stripRoute(three, ChannelId{1}, 18, 2);
    CHECK(narrow.sends == kNorth + " Reverb " + kMinus + "12 +2");
    CHECK(narrow.sendCount == 3);
    CHECK(narrow.sendsHidden == 2);
    // Un nivel positivo lleva su «+».
    CHECK(stripRoute(three, ChannelId{1}, 60, 2).sends.find("Coro +3") != std::string::npos);
}

TEST_CASE("ws205 route: a text that does not fit is shortened with an ellipsis, never longer than asked and never in a "
          "half word",
          "[ws205][logic][route]")
{
    auto st = rackWith(2);
    st.channels[1].out = {3};
    int checked = 0;
    // La salida: de 24 caracteres (entera) a 8; siempre cabe y, con «…», acaba en una palabra o número entero.
    for (int maxChars = 8; maxChars <= 24; ++maxChars)
    {
        const auto route = stripRoute(st, ChannelId{2}, maxChars, 2);
        INFO("maxChars=" << maxChars << " out=" << route.out);
        CHECK(codepoints(route.out) <= maxChars);
        const std::string whole = kArrow + " Sal 3 " + kDot + " no disponible";
        if (maxChars < codepoints(whole))
        {
            const std::string tail = route.out.substr(route.out.size() - kDots.size());
            CHECK(tail == kDots);
            // Lo que queda antes de «…» es un prefijo del texto que acaba en una palabra entera: el siguiente carácter
            // del texto original es un espacio, y no cuelga ni un espacio ni un « ·».
            const auto before = route.out.substr(0, route.out.size() - kDots.size());
            REQUIRE(before.size() > kDot.size());
            CHECK(before.back() != ' ');
            CHECK(before.substr(before.size() - kDot.size()) != kDot);
            CHECK(whole.compare(0, before.size(), before) == 0);
            CHECK(whole[before.size()] == ' ');
        }
        else
            CHECK(route.out == whole); // cabe entero: no se toca
        ++checked;
    }
    REQUIRE(checked == 17);
    CHECK(stripRoute(st, ChannelId{2}, 12, 2).out == kArrow + " Sal 3" + kDots);

    // Los envíos: con dos envíos, desde 12 caracteres hasta el texto entero, siempre caben.
    const auto sends = rackWith(2);
    int checkedSends = 0;
    for (int maxChars = 12; maxChars <= 30; ++maxChars)
    {
        const auto route = stripRoute(sends, ChannelId{1}, maxChars, 2);
        INFO("maxChars=" << maxChars << " sends=" << route.sends);
        CHECK(codepoints(route.sends) <= maxChars);
        CHECK(route.sends.rfind(kNorth + " ", 0) == 0);
        ++checkedSends;
    }
    REQUIRE(checkedSends == 19);
    // Ni el primero cabe entero: se acorta su nombre y se conserva el nivel y el «+N».
    CHECK(stripRoute(sends, ChannelId{1}, 12, 2).sends == kNorth + " Re" + kDots + " " + kMinus + "12 +1");
}

TEST_CASE("ws205 route: only the sends to buses count, a muted one says mute and an unknown bus has a placeholder",
          "[ws205][logic][route]")
{
    auto st = rackWith(2);
    // Una key (sidechain) no sale en el pie: se ve en el compresor (WS-204).
    SendLine key;
    key.toSidechain = PluginId{7};
    st.channels[0].sends.push_back(key);
    REQUIRE(st.channels[0].sends.size() == 3);
    CHECK(busSendCount(st.channels[0]) == 2);
    CHECK(stripRoute(st, ChannelId{1}, 60, 2).sendCount == 2);
    CHECK(stripRoute(st, ChannelId{1}, 60, 2).sends.find("?") == std::string::npos);

    st.channels[0].sends[0].mute = true;
    CHECK(stripRoute(st, ChannelId{1}, 60, 2).sends == kNorth + " Reverb mute " + kDot + " Delay " + kMinus + kInf);

    // Un envío cuyo bus no está en la lista (carrera con un delta) no rompe: «?».
    st.channels[0].sends.push_back(busSend(42, 0.0f));
    CHECK(stripRoute(st, ChannelId{1}, 60, 2).sends.find("? 0") != std::string::npos);
}

// ---- CA3: «Va a» ---------------------------------------------------------------------------------------------------

TEST_CASE("ws205 goes to: the list offers Sin salida, mono, pairs and marks the current one", "[ws205][logic][route]")
{
    const auto st = rackWith(2);
    const auto entries = routeEntries(st, ChannelId{1}, false);
    // «Sin salida», Sal 1, Sal 2 y el par 1-2
    REQUIRE(entries.size() == 4);
    CHECK(entries[0].id == "route:none");
    CHECK(entries[0].ports.empty());
    CHECK(entries[1].id == "route:1");
    CHECK(entries[2].id == "route:2");
    CHECK(entries[3].id == "route:1,2");
    CHECK(entries[3].ports == std::vector<int>{1, 2});
    int current = 0;
    for (const auto& e : entries)
    {
        current += e.current ? 1 : 0;
        CHECK_FALSE(e.dimmed);
        CHECK(e.reason.empty());
    }
    CHECK(current == 1);
    CHECK(entries[3].current);
    // El texto trae el nombre del dispositivo y quién más usa ese canal físico.
    CHECK(entries[2].text == "Sal 2 " + kDot + " Out 2 " + kDot + " en uso: Reverb, Delay");

    // Sin dispositivo no hay nada que ofrecer; un canal que no existe, tampoco.
    RackState noDevice;
    noDevice.channels = {channel(1, "A", {1})};
    CHECK(routeEntries(noDevice, ChannelId{1}, false).empty());
    CHECK(routeEntries(st, ChannelId{99}, false).empty());
    // Un canal inactivo (fuera del límite de la edición) tampoco ofrece «Va a».
    auto inactive = st;
    REQUIRE_FALSE(routeEntries(inactive, ChannelId{1}, false).empty());
    inactive.channels[0].active = false;
    CHECK(routeEntries(inactive, ChannelId{1}, false).empty());
}

TEST_CASE("ws205 goes to: the current option on a missing port is offered tagged and with SHOW everything is dimmed",
          "[ws205][logic][route]")
{
    auto st = rackWith(2);
    st.channels[2].out = {3}; // «Delay» sale por la 3 y el dispositivo sólo tiene 2
    const auto entries = routeEntries(st, ChannelId{3}, false);
    // El patch vigente (que el dispositivo no ofrece) va justo tras «Sin salida», marcado y rotulado.
    REQUIRE(entries.size() == 5);
    CHECK(entries[1].id == "route:3");
    CHECK(entries[1].current);
    CHECK(entries[1].text == "Sal 3 " + kDot + " no disponible");

    const auto locked = routeEntries(st, ChannelId{3}, true);
    REQUIRE(locked.size() == entries.size());
    for (const auto& e : locked)
    {
        CHECK(e.dimmed);
        CHECK(e.reason == routeShowReason());
    }
    CHECK(routeShowReason() == keyShowReason()); // el mismo motivo que la key: el routing no cambia durante el show
    CHECK(routeShowReason() == "Bloqueado por el modo SHOW: el routing no cambia durante el show");
}

TEST_CASE("ws205 goes to: choosing Sal 2 sends exactly one patch order and choosing the current one sends none",
          "[ws205][logic][route]")
{
    using namespace chain_test;
    auto session = makeSession();
    MockEngine engine(session, EditionLimits::unlimited());
    engine.simulateDevicePorts(2, 2);
    REQUIRE(engine.state().channels[1].out == std::vector<int>{2});
    // «Bajo» (ch2) sale por la 2: a «Sal 1-2» y vuelta a «Sal 2».
    REQUIRE(applyRoute(engine, ch(2), {1, 2}) == CommandResult::Ok);
    CHECK(engine.state().channels[1].out == std::vector<int>{1, 2});
    CHECK(stripRoute(engine.state(), ch(2), 40, 2).out == kArrow + " Sal 1-2");
    REQUIRE(applyRoute(engine, ch(2), {2}) == CommandResult::Ok);
    CHECK(engine.state().channels[1].out == std::vector<int>{2});
    CHECK(stripRoute(engine.state(), ch(2), 40, 2).out == kArrow + " Sal 2");
    // La opción vigente no manda nada.
    CHECK(applyRoute(engine, ch(2), {2}) == CommandResult::NoChange);
    // Sin salida.
    REQUIRE(applyRoute(engine, ch(2), {}) == CommandResult::Ok);
    CHECK(engine.state().channels[1].out.empty());
    CHECK(stripRoute(engine.state(), ch(2), 40, 2).out == "Sin salida");
    // Una salida que el dispositivo no tiene, el motor la rechaza (nada cambia).
    CHECK(applyRoute(engine, ch(2), {5}) == CommandResult::Invalid);
    CHECK(engine.state().channels[1].out.empty());
    CHECK(applyRoute(engine, ch(77), {1}) == CommandResult::NotFound);
    // Con SHOW el motor contesta bloqueado.
    REQUIRE(engine.setShowMode(true) == CommandResult::Ok);
    CHECK(applyRoute(engine, ch(2), {1}) == CommandResult::Locked);
    CHECK(engine.state().channels[1].out.empty());
}

// ---- el sitio del pie -----------------------------------------------------------------------------------------------

TEST_CASE("ws205 footer: its height is one row per line with a gap above each and the grid counts the route row",
          "[ws205][logic][layout]")
{
    for (const auto density : {Density::Compact, Density::Normal, Density::Touch})
    {
        const auto m = layoutFor(density, TextScale::Normal);
        INFO("densidad " << static_cast<int>(density));
        CHECK(stripFooterHeight(m, 0) == 0);
        CHECK(stripFooterHeight(m, 1) == m.cardCompact + m.cardGap);
        CHECK(stripFooterHeight(m, 2) == 2 * (m.cardCompact + m.cardGap));
        CHECK(stripFooterHeight(m, -1) == 0);
        // Una fila de tiras siempre deja sitio a una tarjeta compacta (o «Añadir») y a la ruta.
        CHECK(minRowHeight(m) == stripChrome(m) + m.faderMin + m.cardCompact + stripFooterHeight(m, 1));
    }
    // Objetivos táctiles: las celdas del pie miden `cardCompact` = `ctl`.
    CHECK(layoutFor(Density::Normal, TextScale::Normal).cardCompact >= 44);
    CHECK(layoutFor(Density::Touch, TextScale::Normal).cardCompact >= 56);
}

// ---- el pie de una sola fila: reparto de la anchura entre la ruta y los envíos
// ---------------------------------------

namespace
{
/// Medida de pruebas: 7 px por carácter (los multibyte cuentan como uno), el relleno de cada celda es 9 px a cada lado.
int fakeWidth(const std::string& s)
{
    return codepoints(s) * 7;
}
constexpr int kPad = 9;
constexpr int kGap = 4;
constexpr int kMin = 44;

FooterLayout footer(const RackState& st, std::uint32_t channelId, int outputs, int width, int minZone = kMin)
{
    const auto it = std::find_if(st.channels.begin(), st.channels.end(),
                                 [channelId](const ChannelView& c) { return c.id == ChannelId{channelId}; });
    REQUIRE(it != st.channels.end());
    return footerLayout(st, *it, outputs, width, minZone, kGap, kPad, fakeWidth);
}
} // namespace

TEST_CASE("ws205 footer split: only the route takes the whole row and with sends the route keeps what its text asks",
          "[ws205][logic][layout]")
{
    CHECK(splitFooterWidth(219, 4, 81, 44, false).routeW == 219);
    CHECK(splitFooterWidth(219, 4, 81, 44, false).sendsW == 0);
    const auto both = splitFooterWidth(219, 4, 81, 44, true);
    CHECK(both.routeW == 81);
    CHECK(both.sendsW == 134);
    // Una ruta que pide más de lo que deja a los envíos su mínimo se recorta; los envíos nunca bajan de `minZone`.
    const auto greedy = splitFooterWidth(100, 4, 200, 44, true);
    CHECK(greedy.routeW == 52);
    CHECK(greedy.sendsW == 44);
    // Una ruta cortísima sigue siendo una zona táctil entera.
    CHECK(splitFooterWidth(219, 4, 20, 44, true).routeW == 44);
    CHECK(splitFooterWidth(219, 4, 20, 44, true).sendsW == 171);
}

TEST_CASE("ws205 footer layout: only the route, the route and one send, and the route and three sends",
          "[ws205][logic][layout]")
{
    auto st = rackWith(2);
    // Sólo ruta (Reverb no manda a nadie): ocupa toda la fila.
    const auto only = footer(st, 2, 2, 219);
    CHECK(only.out == kArrow + " Sal 1-2");
    CHECK(only.sends.empty());
    CHECK(only.routeW == 219);
    CHECK(only.sendsW == 0);

    // Ruta + un envío: la ruta con lo que pide (9 caracteres = 81 px) y los envíos con el resto.
    st.channels[0].sends = {busSend(2, -12.0f)};
    const auto one = footer(st, 1, 2, 219);
    CHECK(one.out == kArrow + " Sal 1-2");
    CHECK(one.sends == kNorth + " Reverb " + kMinus + "12");
    CHECK(one.routeW == 81);
    CHECK(one.sendsW == 134);
    CHECK(one.routeW + kGap + one.sendsW == 219);

    // Ruta + tres envíos: los envíos se resumen con «+N» sin acortar ningún nombre.
    st.channels.push_back(channel(4, "Coro", {1, 2}));
    st.channels[0].sends = {busSend(2, -12.0f), busSend(3, kMinDb), busSend(4, 3.0f)};
    const auto three = footer(st, 1, 2, 219);
    CHECK(three.sends == kNorth + " Reverb " + kMinus + "12 +2");
    CHECK(three.sendsFull ==
          kNorth + " Reverb " + kMinus + "12 " + kDot + " Delay " + kMinus + kInf + " " + kDot + " Coro +3");
    CHECK(three.sends.find(kDots) == std::string::npos);
}

TEST_CASE("ws205 footer layout: a missing output with sends shortens to n/d before it drops the sends to a count",
          "[ws205][logic][layout]")
{
    auto st = rackWith(2);
    st.channels[0].out = {3};
    st.channels[0].sends = {busSend(2, -12.0f), busSend(3, kMinDb)};
    // Entera, la ruta («→ Sal 3 · no disponible») deja 36 px: ni «↗ 2» cabe. Con «n/d» sí, y se mantiene el rojo.
    const auto both = footer(st, 1, 2, 219);
    CHECK(both.out == kArrow + " Sal 3 " + kDot + " n/d");
    CHECK(both.outMissing);
    CHECK(both.outFull == kArrow + " Sal 3 " + kDot + " no disponible"); // la ayuda sigue diciendo el texto entero
    CHECK(both.sends == kNorth + " 2");
    // Con un solo envío cabe su nombre.
    st.channels[0].sends = {busSend(2, -12.0f)};
    CHECK(footer(st, 1, 2, 219).sends == kNorth + " Reverb " + kMinus + "12");
    // Con sitio de sobra, la ruta se queda entera.
    const auto wide = footer(st, 1, 2, 400);
    CHECK(wide.out == kArrow + " Sal 3 " + kDot + " no disponible");
    CHECK(wide.sends == kNorth + " Reverb " + kMinus + "12");
    // Sin envíos y sin sitio, se corta en una palabra entera con «…»; nunca a media palabra.
    st.channels[0].sends.clear();
    const auto cut = footer(st, 1, 2, 100);
    REQUIRE(cut.out.size() > kDots.size());
    CHECK(cut.out.substr(cut.out.size() - kDots.size()) == kDots);
    CHECK(cut.out.find("no dis") == std::string::npos);
    CHECK(cut.out == kArrow + " Sal 3" + kDots);
    CHECK(fakeWidth(cut.out) + 2 * kPad <= 100);
}

TEST_CASE(
    "ws205 footer layout: on the strip widths of 12 channels at 1366 and Touch 1280 the zones fit and never overlap",
    "[ws205][logic][layout]")
{
    auto st = rackWith(2);
    st.channels.push_back(channel(4, "Coros L", {1, 2}));
    st.channels[0].sends = {busSend(2, -12.0f), busSend(3, kMinDb), busSend(4, 3.0f)};
    int checked = 0;
    // Anchos interiores de la tira: Normal 1366x768 con 12 canales (260, 328 y 290 px de tira) y Táctil 1280x800 (220).
    for (const auto& [inner, minZone] : {std::pair<int, int>{248, 44}, {316, 44}, {278, 44}, {204, 56}, {184, 56}})
    {
        for (const int outputs : {2, 8})
        {
            INFO("interior " << inner << " salidas " << outputs);
            st.channels[0].out = outputs == 2 ? std::vector<int>{3} : std::vector<int>{1, 2};
            const auto l = footer(st, 1, outputs, inner, minZone);
            CHECK(l.routeW >= minZone);
            CHECK(l.sendsW >= minZone);
            CHECK(l.routeW + kGap + l.sendsW == inner);
            CHECK(fakeWidth(l.out) + 2 * kPad <= l.routeW);
            CHECK(fakeWidth(l.sends) + 2 * kPad <= l.sendsW);
            CHECK(l.sends.rfind(kNorth + " ", 0) == 0);
            CHECK(l.sends.find(kDots) == std::string::npos);
            CHECK(l.outMissing == (outputs == 2));
            ++checked;
        }
    }
    REQUIRE(checked == 10);
}
