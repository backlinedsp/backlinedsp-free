// WS-163 (b): la columna «Salida y envíos» de la Cadena. Lógica pura y motor simulado (MockEngine), sin JUCE: las filas
// de envío (`channelSendRows`: un bus por fila, en el orden del Rack, sin el propio canal, a −∞ si no hay envío, bucles
// y SHOW bloqueados con su motivo), las keys que manda el canal, el reparto del ancho entre lienzo, columna y panel a
// 1366 y 1920 px en Normal y Táctil, el nivel tecleable, los textos de la columna y la hoja «Tipos de nodo». Nombres de
// TEST_CASE sólo ASCII; etiqueta [ws163b].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ChainNodeHelp.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

using namespace chain_test;

namespace
{
/// ChainTestSupport (1 Voz, 2 Bajo, 3 Bus FX, 4 Guitarra) más dos buses: 5 «Delay» y 6 «Reverb». El orden del Rack es
/// el de la sesión.
SessionModel sessionWithBuses()
{
    auto s = makeSession();
    auto delay = makeChannel(5, "Delay", 0, 1);
    delay.kind = ChannelKind::Bus;
    auto reverb = makeChannel(6, "Reverb", 0, 1);
    reverb.kind = ChannelKind::Bus;
    s.channels.push_back(delay);
    s.channels.push_back(reverb);
    s.nextId.ch = 7;
    return s;
}

std::unique_ptr<MockEngine> busesEngine()
{
    return std::make_unique<MockEngine>(sessionWithBuses(), EditionLimits::unlimited());
}

const SendRow* rowOf(const std::vector<SendRow>& rows, std::uint32_t bus)
{
    for (const auto& r : rows)
        if (r.bus == ch(bus))
            return &r;
    return nullptr;
}

std::string utf8(const char* s)
{
    return s;
}

std::string readSource(const char* relative)
{
    std::ifstream in(std::filesystem::path(BACKLINEDSP_UI_SOURCES_DIR) / relative, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}
} // namespace

TEST_CASE("ws163b rows: one row per bus in Rack order, never the own channel, named with the Rack position",
          "[ws163b][logic]")
{
    auto engine = busesEngine();
    const auto rows = channelSendRows(engine->state(), ch(1), false);
    REQUIRE(rows.size() == 3); // 3 Bus FX, 5 Delay, 6 Reverb (ni canales normales ni el propio)
    CHECK(rows[0].bus == ch(3));
    CHECK(rows[1].bus == ch(5));
    CHECK(rows[2].bus == ch(6));
    CHECK(rows[0].busName == "3 Bus FX");
    CHECK(rows[1].busName == "5 Delay");
    CHECK(rows[2].busName == "6 Reverb");
    CHECK(rows[0].position == 3);
    CHECK(rows[2].position == 6);
    // Un bus no se ofrece a sí mismo: desde «3 Bus FX» sólo quedan Delay y Reverb.
    const auto fromBus = channelSendRows(engine->state(), ch(3), false);
    REQUIRE(fromBus.size() == 2);
    CHECK(fromBus[0].bus == ch(5));
    CHECK(fromBus[1].bus == ch(6));
    // Un canal que no existe no da filas.
    CHECK(channelSendRows(engine->state(), ch(99), false).empty());
    // Sin buses no hay filas.
    auto plain = makeSession();
    plain.channels.erase(plain.channels.begin() + 2); // fuera «Bus FX»
    MockEngine noBuses(plain, EditionLimits::unlimited());
    CHECK(channelSendRows(noBuses.state(), ch(1), false).empty());
}

TEST_CASE("ws163b rows: a row without a send is at -inf and does not exist; with a send it carries level, mute and tap",
          "[ws163b][logic]")
{
    auto engine = busesEngine();
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(5)), true, -9.0f, false) == CommandResult::Ok);
    const auto rows = channelSendRows(engine->state(), ch(1), false);
    REQUIRE(rows.size() == 3);
    for (const auto bus : {3u, 6u})
    {
        const auto* r = rowOf(rows, bus);
        REQUIRE(r != nullptr);
        CHECK_FALSE(r->exists());
        CHECK(r->gainDb == kMinDb);
        CHECK_FALSE(r->mute);
        CHECK_FALSE(r->pre);
        CHECK_FALSE(r->locked);
        CHECK(r->lockedReason.empty());
    }
    const auto* delay = rowOf(rows, 5);
    REQUIRE(delay != nullptr);
    CHECK(delay->exists());
    CHECK(delay->gainDb == -9.0f);
    CHECK(delay->pre);
    CHECK_FALSE(delay->mute);
    // Silenciado: el mute se lee de la fila.
    REQUIRE(engine->setSendLevel(ch(1), delay->send, -9.0f, true) == CommandResult::Ok);
    const auto muted = channelSendRows(engine->state(), ch(1), false);
    CHECK(rowOf(muted, 5)->mute);
    CHECK(rowOf(muted, 5)->gainDb == -9.0f);
}

TEST_CASE("ws163b rows: a bus that would close a loop is blocked with the reason; an existing send is never hidden",
          "[ws163b][logic]")
{
    auto engine = busesEngine();
    // «3 Bus FX» ya envía a «5 Delay»: desde «5 Delay» la fila de «3 Bus FX» cerraría un bucle.
    REQUIRE(engine->addSend(ch(3), SendTarget::toBus(ch(5)), false, -6.0f, false) == CommandResult::Ok);
    const auto fromDelay = channelSendRows(engine->state(), ch(5), false);
    const auto* loop = rowOf(fromDelay, 3);
    REQUIRE(loop != nullptr);
    CHECK_FALSE(loop->exists());
    CHECK(loop->locked);
    CHECK(loop->lockedReason.find("bucle") != std::string::npos);
    CHECK(loop->lockedReason.find("Bus FX") != std::string::npos);
    // La otra fila (6 Reverb) sigue libre.
    const auto* free = rowOf(fromDelay, 6);
    REQUIRE(free != nullptr);
    CHECK_FALSE(free->locked);
    // Y el envío que ya existe (3 -> 5) sigue enseñándose con su nivel, sin bloqueo.
    const auto fromBus = channelSendRows(engine->state(), ch(3), false);
    const auto* existing = rowOf(fromBus, 5);
    REQUIRE(existing != nullptr);
    CHECK(existing->exists());
    CHECK_FALSE(existing->locked);
    CHECK(existing->gainDb == -6.0f);
}

TEST_CASE("ws163b rows: with SHOW the rows without a send are blocked and the existing ones stay alive",
          "[ws163b][logic][show]")
{
    auto engine = busesEngine();
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(5)), false, -9.0f, false) == CommandResult::Ok);
    const auto live = channelSendRows(engine->state(), ch(1), true);
    REQUIRE(live.size() == 3);
    for (const auto bus : {3u, 6u})
    {
        const auto* r = rowOf(live, bus);
        REQUIRE(r != nullptr);
        CHECK(r->locked);
        CHECK(r->lockedReason == sendMissingShowReason());
    }
    CHECK(sendMissingShowReason() == utf8("Este envío aún no existe: créalo fuera del SHOW"));
    const auto* existing = rowOf(live, 5);
    REQUIRE(existing != nullptr);
    CHECK_FALSE(existing->locked); // fader y M vivos: mezcla, no routing
    CHECK(existing->exists());
    // Sin SHOW nada está bloqueado.
    for (const auto& r : channelSendRows(engine->state(), ch(1), false))
        CHECK_FALSE(r.locked);
}

TEST_CASE("ws163b keys: the sends of a channel to a plugin key read KEY -> plugin and the channel of the plugin",
          "[ws163b][logic]")
{
    auto engine = busesEngine();
    CHECK(channelKeyRows(engine->state(), ch(2)).empty());
    REQUIRE(engine->addSend(ch(2), SendTarget::toSidechain(pl(1)), true, 0.0f, false) == CommandResult::Ok);
    REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(3)), false, -12.0f, false) == CommandResult::Ok);
    const auto keys = channelKeyRows(engine->state(), ch(2));
    REQUIRE(keys.size() == 1); // el envío al bus no es una key
    CHECK(keys[0].plugin == pl(1));
    CHECK(keys[0].text == utf8("KEY → EQ voz · 1 Voz"));
    CHECK(keys[0].send.value != 0);
    // Una key no es una fila de la columna: las filas son los buses.
    const auto rows = channelSendRows(engine->state(), ch(2), false);
    CHECK(rowOf(rows, 3)->exists());
    CHECK(rows.size() == 3);
    // Quitar la key la quita de la lista.
    REQUIRE(engine->removeSend(ch(2), keys[0].send) == CommandResult::Ok);
    CHECK(channelKeyRows(engine->state(), ch(2)).empty());
    CHECK(channelKeyRows(engine->state(), ch(99)).empty());
}

TEST_CASE("ws163b split: 1366 and 1920 px, Normal and Touch, with and without the selection panel",
          "[ws163b][logic][layout]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const int side = density == Density::Touch ? 360 : 300;
        const int gap = metricsFor(density).gap;
        CHECK(chainSideWidth(density) == side);
        for (const int total : {1366, 1920})
        {
            INFO(static_cast<int>(density) << " " << total);
            // Sin panel: lienzo y columna; la suma es exacta y el lienzo nunca baja de dos columnas de nodo.
            const auto closed = splitChainWidth(total, density, false);
            CHECK(closed.column == side + gap);
            CHECK(closed.panel == 0);
            CHECK_FALSE(closed.coversColumn);
            CHECK(closed.columnVisible());
            CHECK(closed.canvas + closed.column == total);
            CHECK(closed.canvas >= minCanvasWidth(density));
            // Con panel: si el lienzo conserva dos columnas de nodo, los tres conviven...
            const auto open = splitChainWidth(total, density, true);
            CHECK(open.column == side + gap);
            CHECK(open.panel == side + gap);
            if (!open.coversColumn)
            {
                CHECK(open.canvas + open.column + open.panel == total);
                CHECK(open.canvas >= minCanvasWidth(density));
            }
            else
            {
                // ... y si no, el panel ocupa el sitio de la columna: el lienzo conserva `total - columna`.
                CHECK(open.canvas == total - open.column);
                CHECK(open.canvas >= minCanvasWidth(density));
                CHECK_FALSE(open.columnVisible());
                // Y no se tapa sin necesidad: con la columna al lado el lienzo no llegaría a dos columnas.
                CHECK(total - open.column - open.panel < minCanvasWidth(density));
            }
        }
    }
    // Los casos concretos que importan (el hallazgo de QA a 1366 px): Normal cabe con los tres, Táctil no; a 1920 caben
    // siempre.
    CHECK_FALSE(splitChainWidth(1366, Density::Normal, true).coversColumn);
    CHECK(splitChainWidth(1366, Density::Touch, true).coversColumn);
    CHECK_FALSE(splitChainWidth(1920, Density::Normal, true).coversColumn);
    CHECK_FALSE(splitChainWidth(1920, Density::Touch, true).coversColumn);
    // El panel cerrado nunca tapa nada, por pequeño que sea el ancho.
    CHECK_FALSE(splitChainWidth(900, Density::Touch, false).coversColumn);
    // Un ancho diminuto no da medidas negativas.
    const auto tiny = splitChainWidth(100, Density::Normal, true);
    CHECK(tiny.canvas == 0);
}

TEST_CASE("ws163b split: the minimum canvas is two plugin columns at 100 percent", "[ws163b][logic][layout]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const int ctl = controlHeight(density);
        ChainState st;
        st.valid = true;
        st.channel = ch(1);
        st.columnCount = 2;
        st.rowCount = 1;
        for (int c = 0; c < 2; ++c)
        {
            ChainNodeView n;
            n.id = plNode(static_cast<std::uint32_t>(c + 1));
            n.kind = ChainNodeKind::Plugin;
            n.column = c;
            n.row = 0;
            st.nodes.push_back(n);
        }
        CHECK(computeChainGeometry(st, density, 1.0).width == minCanvasWidth(density));
        CHECK(minCanvasWidth(density) == 2 * ctl + 2 * 6 * ctl + ctl * 3 / 2);
    }
}

TEST_CASE(
    "ws163b level: the typed value accepts dB with comma or point, the minus sign, dB and -inf and rejects the rest",
    "[ws163b][logic]")
{
    struct Case
    {
        const char* text;
        float expected;
    };
    const Case ok[] = {{"-12", -12.0f},
                       {"-12,5", -12.5f},
                       {"-12.5", -12.5f},
                       {"0", 0.0f},
                       {"+3", 3.0f},
                       {"6", 6.0f},
                       {"-60", kMinDb},
                       {" -3 dB ", -3.0f},
                       {"-3DB", -3.0f},
                       {"\xE2\x88\x92"
                        "12",
                        -12.0f},
                       {"\xE2\x88\x92"
                        "6,5 dB",
                        -6.5f},
                       {"-inf", kMinDb},
                       {"\xE2\x88\x92\xE2\x88\x9E", kMinDb},
                       {"-INF dB", kMinDb}};
    for (const auto& c : ok)
    {
        INFO(c.text);
        const auto v = parseLevelText(c.text);
        REQUIRE(v.has_value());
        CHECK(std::abs(*v - c.expected) < 0.001f);
    }
    for (const char* bad :
         {"", " ", "abc", "-", "+", "--3", "1,2,3", "12 db db", "7", "-61", "inf", "+inf", "NaN", "1e1", "3.0.1", "dB"})
    {
        INFO(bad);
        CHECK_FALSE(parseLevelText(bad).has_value());
    }
    CHECK(levelEntryHelpText() == utf8("Escribe un nivel entre −60 y +6 dB (o −∞)"));
}

TEST_CASE("ws163b texts: route, PA latency and the notices of a row without a send", "[ws163b][logic]")
{
    ChainState st;
    st.valid = true;
    st.channel = ch(1);
    ChainNodeView end;
    end.id = preNode(1);
    end.kind = ChainNodeKind::Pre;
    end.badge = "Sal 1-2";
    st.nodes = {end};
    CHECK(routeCellText(st) == utf8("Va a: Sal 1-2"));
    st.nodes[0].badge.clear();
    CHECK(routeCellText(st) == utf8("Va a: —"));
    st.nodes.clear();
    CHECK(routeCellText(st) == utf8("Va a: —"));

    st.latencyFromEngine = true;
    st.totalLatencyMs = 2.7f;
    CHECK(paLatencyText(st) == utf8("Hasta la PA 2,7 ms (motor)"));
    st.latencyFromEngine = false;
    CHECK(paLatencyText(st) == utf8("Hasta la PA 2,7 ms (estimada)"));
    st.pathLatencyKnown = false;
    st.totalLatencyMs = 0.0f;
    CHECK(paLatencyText(st) == utf8("Hasta la PA: sin dato del motor"));
    CHECK(sendNeedsFaderNotice() == utf8("Sube el fader para crear el envío"));
}

TEST_CASE("ws163b menu: no node offers a new send any more (send-pre and send-post are gone)", "[ws163b][logic]")
{
    for (const auto kind : {ChainNodeKind::Input, ChainNodeKind::External, ChainNodeKind::Plugin, ChainNodeKind::Sum,
                            ChainNodeKind::Send, ChainNodeKind::Pre, ChainNodeKind::Trim, ChainNodeKind::Output})
        for (const bool show : {false, true})
        {
            ChainNodeView n;
            n.kind = kind;
            for (const auto& e : nodeMenuEntries(n, show))
            {
                INFO(e.id);
                CHECK(e.id != "send-pre");
                CHECK(e.id != "send-post");
            }
        }
    CHECK_FALSE(hasNodeMenu(ChainNodeKind::Pre));
    CHECK_FALSE(hasNodeMenu(ChainNodeKind::Trim));
}

TEST_CASE("ws163b help sheet: Fader, Salida and Envio are listed after the nodes and say they live in the column",
          "[ws163b][logic][help]")
{
    const auto& all = allNodeHelp();
    const auto indexOf = [&](HelpTopic t)
    {
        for (std::size_t i = 0; i < all.size(); ++i)
            if (all[i].topic == t)
                return static_cast<int>(i);
        return -1;
    };
    // Los nodos de verdad primero; lo que vive en la columna, al final.
    const int lastNode = std::max({indexOf(HelpTopic::Input), indexOf(HelpTopic::Plugin), indexOf(HelpTopic::Sum),
                                   indexOf(HelpTopic::Sidechain), indexOf(HelpTopic::Pre), indexOf(HelpTopic::Bus),
                                   indexOf(HelpTopic::External)});
    for (const auto t : {HelpTopic::Trim, HelpTopic::Output, HelpTopic::Send})
    {
        const int at = indexOf(t);
        REQUIRE(at >= 0);
        CHECK(at > lastNode);
        const auto& h = allNodeHelp()[static_cast<std::size_t>(at)];
        INFO(h.title);
        CHECK(h.title.find("columna") != std::string::npos);
        CHECK(h.shortText.find("columna") != std::string::npos);
        CHECK(utf8Length(h.shortText) <= kHelpShortMaxChars);
        // Ya no se dicen «nodo» del lienzo ni se dibuja la cadena Pre -> Fader -> Salida.
        CHECK(h.diagram.find("[Pre]") == std::string::npos);
        CHECK(h.diagram.find("[Salida]") == std::string::npos);
    }
    CHECK(helpFor(HelpTopic::Pre).longText.find("columna") != std::string::npos);
    CHECK(emptyChainText().find("columna") != std::string::npos);
}

TEST_CASE("ws163b source: the Envio button, the panel of plus and minus 1 dB and the send picker are gone",
          "[ws163b][logic]")
{
    // b-CA5: lo que se quitó no queda en el código (ni como miembro, ni como acción de `runAction`, ni como texto).
    const auto view = readSource("src/ChainView.cpp");
    const auto header = readSource("include/backlinedsp/ui/ChainView.h");
    const auto rack = readSource("src/RackView.cpp");
    const auto rackHeader = readSource("include/backlinedsp/ui/RackView.h");
    const auto logic = readSource("src/rack/ChainLogic.cpp");
    REQUIRE_FALSE(view.empty());
    REQUIRE_FALSE(header.empty());
    REQUIRE_FALSE(rack.empty());
    REQUIRE_FALSE(logic.empty());
    for (const char* gone :
         {"addSend_", "addSendButton", "openSendPicker", "addEndOfChannelPanel", "chain.add-send", "chain.side-send"})
    {
        INFO(gone);
        CHECK(view.find(gone) == std::string::npos);
        CHECK(header.find(gone) == std::string::npos);
    }
    CHECK(view.find("\"send-pre\"") == std::string::npos);
    CHECK(view.find("\"send-post\"") == std::string::npos);
    CHECK(logic.find("\"send-pre\"") == std::string::npos);
    CHECK(logic.find("\"send-post\"") == std::string::npos);
    CHECK(rack.find("sendpicker") == std::string::npos);
    CHECK(rackHeader.find("sendpicker") == std::string::npos);
    CHECK(view.find("Pasar a pre-fader") == std::string::npos);
    CHECK(view.find("Mute activado") == std::string::npos);
    // La columna sí existe y la vista la usa.
    CHECK(view.find("column_") != std::string::npos);
    CHECK(header.find("ChainOutputColumn column_") != std::string::npos);
}
