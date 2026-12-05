// WS-200: base común de claridad de la Cadena. Palabras de mesa (Fader, «3 Bombo», «KEY <- 3 Bombo»), sin jerga y con
// la entrada y la salida a la vista. Lógica pura, sin JUCE. Nombres de TEST_CASE sólo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ChainNodeHelp.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cctype>
#include <string>

using namespace chain_test;

namespace
{
std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool hasBannedWord(const std::string& text)
{
    const std::string t = lower(text);
    for (const char* word : {"trim", "ganancia de entrada", "grafo", "nodos propios", "no es una cadena", "armad"})
        if (t.find(word) != std::string::npos)
            return true;
    return false;
}

ChainState enriched(MockEngine& engine, ChannelId channel, int inputs = -1, int outputs = -1)
{
    auto st = engine.chainState(channel);
    const ChannelView* view = nullptr;
    for (const auto& c : engine.state().channels)
        if (c.id == channel)
            view = &c;
    REQUIRE(view != nullptr);
    enrichChainNodes(st, {}, view, inputs, outputs);
    return st;
}
} // namespace

TEST_CASE("ws200 ports: Entrada y Salida llevan su puerto en lectura", "[ws200][chain][logic]")
{
    auto e = makeEngine(); // ch1 Voz in 1 out 1; ch3 Bus FX (bus) out 1
    const auto st = enriched(*e, ch(1));
    const auto* in = st.findNode(inNode(1));
    const auto* out = st.findNode(outNode(1));
    REQUIRE((in != nullptr && out != nullptr));
    CHECK(in->badge == "Ent 1");
    CHECK(out->badge == "Sal 1");
    CHECK(nodeMetaText(st, *in) == "ENTRADA \xC2\xB7 Ent 1");
    CHECK(nodeMetaText(st, *out) == "SALIDA \xC2\xB7 Sal 1");

    const auto bus = enriched(*e, ch(3));
    CHECK(bus.findNode(inNode(3))->badge == "Env\xC3\xADos"); // un bus recibe envíos, no una entrada física
    CHECK(bus.findNode(outNode(3))->badge == "Sal 1");
}

TEST_CASE("ws200 ports: sin el puerto en el dispositivo dicen no disponible", "[ws200][chain][logic]")
{
    auto e = makeEngine();
    const auto st = enriched(*e, ch(4), 2, 2); // ch4 Guitarra: in 3, out 3; el dispositivo sólo tiene 2 + 2
    CHECK(st.findNode(inNode(4))->badge == "Ent 3 \xC2\xB7 no disponible");
    CHECK(st.findNode(outNode(4))->badge == "Sal 3 \xC2\xB7 no disponible");
    const auto ok = enriched(*e, ch(1), 2, 2);
    CHECK(ok.findNode(inNode(1))->badge == "Ent 1");
    CHECK(ok.findNode(outNode(1))->badge == "Sal 1");
}

TEST_CASE("ws200 words: el fader se llama Fader y SC solo sale con una key conectada", "[ws200][chain][logic]")
{
    auto e = makeEngine();
    const auto st = e->chainState(ch(2));
    const auto* trim = st.findNode(trimNode(2));
    REQUIRE(trim != nullptr);
    CHECK(trim->label == "Fader");
    CHECK(kindText(ChainNodeKind::Trim) == "FADER");
    // Un plugin que admite key pero no la tiene conectada no lleva chip.
    const auto* comp = st.findNode(plNode(3));
    REQUIRE(comp != nullptr);
    CHECK(comp->badge.empty());
    CHECK(nodeStatus(st, *comp).text.empty());
    // Con una key conectada dice de dónde viene, con la posición y el nombre del Rack.
    REQUIRE(e->addSend(ch(1), SendTarget::toSidechain(PluginId{3}), true) == CommandResult::Ok);
    const auto keyed = e->chainState(ch(2));
    const auto* withKey = keyed.findNode(plNode(3));
    REQUIRE(withKey != nullptr);
    CHECK(withKey->badge == "KEY \xE2\x86\x90 1 Voz");
    CHECK(nodeStatus(keyed, *withKey).text == "KEY \xE2\x86\x90 1 Voz");
}

TEST_CASE("ws200 words: ningun texto de la ayuda de la Cadena usa la jerga vieja", "[ws200][chain][logic]")
{
    for (const auto& h : allNodeHelp())
    {
        INFO(h.title);
        CHECK_FALSE(hasBannedWord(h.title));
        CHECK_FALSE(hasBannedWord(h.shortText));
        CHECK_FALSE(hasBannedWord(h.longText));
        CHECK_FALSE(hasBannedWord(h.diagram));
    }
    for (const auto shape :
         {ChannelShape::HostNodes, ChannelShape::SidechainRouting, ChannelShape::Parallel, ChannelShape::NotAChain})
        CHECK_FALSE(hasBannedWord(shapeReasonText(shape)));
    auto e = makeEngine();
    const auto st = e->chainState(ch(1));
    CHECK_FALSE(hasBannedWord(armedText(st, plNode(1))));
    CHECK_FALSE(hasBannedWord(armedBarText(st, plNode(1))));
}

TEST_CASE("ws200 ports: un canal que sale por dos salidas contiguas dice el rango Sal 1-2", "[ws200][chain][logic]")
{
    // WS-203 (arrastre de la QA de WS-200): faltaba el rango en el bloque Salida.
    auto e = makeEngine(); // ch1 Voz: in 1, out 1
    REQUIRE(e->setPatchOutput(ch(1), 2, true) == CommandResult::Ok);
    const auto st = enriched(*e, ch(1), 2, 2);
    const auto* out = st.findNode(outNode(1));
    REQUIRE(out != nullptr);
    CHECK(out->badge == "Sal 1-2");
    CHECK(nodeMetaText(st, *out) == "SALIDA \xC2\xB7 Sal 1-2");
    // Y sin la segunda salida en el dispositivo, el rango no se inventa: la 2 queda como no disponible.
    const auto narrow = enriched(*e, ch(1), 2, 1);
    CHECK(narrow.findNode(outNode(1))->badge.find("no disponible") != std::string::npos);
}
