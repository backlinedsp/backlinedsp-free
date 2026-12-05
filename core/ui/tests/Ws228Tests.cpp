// WS-228: la latencia del canal en la cabecera del nodo de salida de la Cadena (en vez de «N ramas»). Lógica pura
// (misma cifra que el rótulo de la esquina, vacía sin dato), geometría (cabe en la celda a 100 / 125 / 150 %, no pisa
// el rótulo «SALIDA») y widgets sin ventana con MockEngine (nombre accesible, se actualiza al añadir y quitar plugins y
// al cambiar el bypass). Nombres de TEST_CASE sólo ASCII; etiqueta [ws228].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

constexpr Density kDensities[] = {Density::Normal, Density::Touch};

SessionModel branchSession()
{
    auto s = makeSession();
    s.channels[1].routing = {link(epIn(), epPlugin(3)), link(epIn(), epPlugin(4)), link(epPlugin(3), epPre()),
                             link(epPlugin(4), epPre())};
    return s;
}

/// La cifra del rótulo de la esquina: lo que sigue a «Latencia del canal: » sin el sufijo «(estimada)» / «(motor)».
std::string chipFigure(const ChainState& st)
{
    auto text = routeLatencyText(st, NodeId{});
    const std::string prefix = "Latencia del canal: ";
    REQUIRE(text.rfind(prefix, 0) == 0);
    text = text.substr(prefix.size());
    if (const auto at = text.find(" ("); at != std::string::npos)
        text = text.substr(0, at);
    if (const auto at = text.find(", PDC"); at != std::string::npos)
        text = text.substr(0, at);
    return text;
}

TEST_CASE(
    "ws228 logic: the header figure is the one of the corner chip in a linear channel, with branches and in a bus",
    "[ws228][logic][chain]")
{
    MockEngine engine(branchSession(), EditionLimits::unlimited());
    for (const std::uint32_t channel : {1u, 2u, 3u})
    {
        const auto st = consoleCanvas(engine.chainState(ch(channel)));
        INFO("canal " << channel);
        const auto caption = outputLatencyCaption(st);
        REQUIRE_FALSE(caption.empty());
        CHECK(caption == chipFigure(st)); // misma fuente y mismo formato que la esquina, también con latencia cero
        CHECK(caption.find(" ms") != std::string::npos);
    }
    // con ramas, el PDC del chip no cambia la cifra de la cabecera
    const auto st = engine.chainState(ch(2));
    auto fromEngine = st;
    fromEngine.latencyFromEngine = true;
    fromEngine.compensationMs = 1.4f;
    CHECK(outputLatencyCaption(fromEngine) == chipFigure(fromEngine));
}

TEST_CASE("ws228 logic: zero latency says 0,0 ms like the corner and no data from the engine leaves the cell empty",
          "[ws228][logic][chain]")
{
    MockEngine engine(makeSession(), EditionLimits::unlimited());
    auto st = engine.chainState(ch(1));
    st.totalLatencyMs = 0.0f;
    st.pathLatencyKnown = true;
    CHECK(outputLatencyCaption(st) == "0,0 ms");
    CHECK(outputLatencyCaption(st) == chipFigure(st));
    st.pathLatencyKnown = false; // el motor no publica la ruta y no informa de nada
    CHECK(outputLatencyCaption(st).empty());
    CHECK(routeLatencyText(st, NodeId{}) == "Latencia del canal: sin dato del motor");
    st.totalLatencyMs = 2.7f; // sin latencia por ruta pero con total del motor: se enseña ese total
    CHECK(outputLatencyCaption(st) == "2,7 ms");
}

TEST_CASE(
    "ws228 geometry: the caption cell exists only in the end of channel, never changes the node and clears the label",
    "[ws228][logic][chain]")
{
    MockEngine engine(branchSession(), EditionLimits::unlimited());
    for (const std::uint32_t channel : {1u, 2u, 3u})
    {
        const auto st = consoleCanvas(engine.chainState(ch(channel)));
        for (const auto density : kDensities)
            for (const double zoom : {0.5, 1.0, 1.25, 1.5})
            {
                const int ctl = controlHeight(density);
                INFO("canal " << channel << " densidad " << static_cast<int>(density) << " zoom " << zoom);
                const auto g = computeChainGeometry(st, density, zoom, false, false);
                for (const auto& b : g.boxes)
                {
                    if (b.kind != ChainNodeKind::Pre)
                    {
                        CHECK(b.captionCell.empty());
                        continue;
                    }
                    if (zoom < 1.0)
                    {
                        CHECK(b.captionCell.empty()); // la vista general no lleva cabecera con celdas
                        continue;
                    }
                    REQUIRE_FALSE(b.captionCell.empty());
                    // el nodo y la fila no cambian; el selector conserva el margen
                    CHECK(b.rect.h == static_cast<int>(std::lround(2.0 * ctl * zoom)));
                    CHECK(b.rect.w == static_cast<int>(std::lround(5.0 * ctl * zoom)));
                    CHECK(b.routeCell.y - (b.rect.y + ctl * 2 / 3 + 1) >= nodePad(ctl));
                    CHECK(b.rect.bottom() - b.routeCell.bottom() >= nodePad(ctl));
                    // dentro de la cabecera y a la derecha del rótulo «SALIDA»
                    CHECK(b.captionCell.y == b.rect.y);
                    CHECK(b.captionCell.bottom() <= b.rect.y + ctl * 2 / 3 + 1);
                    CHECK(b.captionCell.right() <= b.rect.right() - ctl / 2);
                    const auto parts = nodeParts(b, false);
                    const auto& fonts = FontRegistry::instance();
                    const int labelW = juce::GlyphArrangement::getStringWidthInt(fonts.font(TypeRole::Label, density),
                                                                                 console::headerText("SALIDA"));
                    CHECK(parts.kind.x + labelW <= b.captionCell.x);
                    // cabe, sin cortar, hasta «1234,5 ms»
                    for (const char* text : {"0,0 ms", "2,7 ms", "123,4 ms", "1234,5 ms"})
                    {
                        const int w = juce::GlyphArrangement::getStringWidthInt(
                            fonts.consoleFont(ConsoleRole::Stat, density), juce::String(text));
                        INFO(text << ": " << w << " px en una celda de " << b.captionCell.w << " px");
                        CHECK(w <= b.captionCell.w);
                    }
                }
            }
    }
}

// ---- widgets ------------------------------------------------------------------------------------------------------
struct Rig
{
    explicit Rig(SessionModel session, Density d = Density::Normal)
    {
        engine = std::make_unique<MockEngine>(std::move(session), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(1920, 1080);
        rack->setVisible(true);
    }
    ChainView& chain(std::uint32_t channel)
    {
        rack->showMode(Mode::Chain);
        auto* c = rack->chainView();
        REQUIRE(c != nullptr);
        c->setChannel(ch(channel));
        return *c;
    }
    std::string figure(std::uint32_t channel)
    {
        return outputLatencyCaption(consoleCanvas(engine->chainState(ch(channel))));
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

TEST_CASE_METHOD(JuceFixture, "ws228 widget: the accessible name and the help of the output selector carry the latency",
                 "[ws228][widget][chain]")
{
    for (const auto d : kDensities)
        for (const std::uint32_t channel : {1u, 2u, 3u})
        {
            Rig r(branchSession(), d);
            auto& chain = r.chain(channel);
            auto* cell = chain.canvas().routeCellFor(preNode(channel));
            INFO("densidad " << static_cast<int>(d) << " canal " << channel);
            REQUIRE(cell != nullptr);
            const auto figure = r.figure(channel);
            REQUIRE_FALSE(figure.empty());
            const auto st = consoleCanvas(r.engine->chainState(ch(channel)));
            const auto qualifier = outputLatencyQualifier(st);
            REQUIRE_FALSE(qualifier.empty());
            CHECK(cell->getTitle().contains("latencia del canal " + juce::String::fromUTF8(figure.c_str()) + " " +
                                            juce::String::fromUTF8(qualifier.c_str()))); // «2,7 ms (estimada)»
            // el rótulo de la esquina compone esa misma cifra con ese mismo calificativo
            CHECK(routeLatencyText(st, NodeId{}).find(figure + " " + qualifier) != std::string::npos);
            CHECK(cell->getTitle().contains("Salida del canal"));
            CHECK(help::idOf(*cell) == "chain.node-route");
            const auto helpText = help::textFor(cell);
            CHECK(helpText.length() <= 320);
            CHECK(helpText.contains("latencia del canal"));
        }
}

TEST_CASE_METHOD(JuceFixture, "ws228 widget: the figure follows adding and removing a plugin and the bypass",
                 "[ws228][widget][chain]")
{
    Rig r(makeSession());
    auto& chain = r.chain(2);
    const auto title = [&]
    {
        auto* cell = chain.canvas().routeCellFor(preNode(2));
        REQUIRE(cell != nullptr);
        return cell->getTitle();
    };
    const auto expected = [&] { return "latencia del canal " + juce::String::fromUTF8(r.figure(2).c_str()); };
    CHECK(title().contains(expected()));
    const auto before = r.figure(2);
    REQUIRE(r.engine->addPlugin(ch(2), "Extra") == CommandResult::Ok);
    chain.setChannel(ch(2));
    CHECK(title().contains(expected()));
    REQUIRE(r.engine->removePlugin(pl(3)) == CommandResult::Ok);
    chain.setChannel(ch(2));
    CHECK(title().contains(expected()));
    // el bypass: si cambia la cifra, la cabecera la sigue; si no cambia, sigue siendo la misma que la esquina
    const auto slots = r.engine->state().channels[1].slots;
    REQUIRE_FALSE(slots.empty());
    REQUIRE(r.engine->setBypass(slots.front().id, true) == CommandResult::Ok);
    chain.setChannel(ch(2));
    CHECK(title().contains(expected()));
    (void)before;
}
} // namespace
