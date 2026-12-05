// WS-226: tres ajustes de interfaz tras la beta.19.
//   1. Nodos de la Cadena: el selector de ENTRADA / SALIDA / «RECIBE DE» queda dentro del nodo con margen; el módulo
//   alto
//      reparte «...» y el ojo a partes iguales (geometría pura, sin JUCE).
//   2. Números de dB en los faders estrechos: rótulos junto al carril, bajo el tirador; el 0 nunca se omite.
//   3. Canal sin plugins en la pantalla de plugin: estado vacío, «+ Añadir plugin» y atenuados (MockEngine).
// Widgets JUCE sin ventana (imagen de software): nada en el escritorio, ninguna entrada simulada, ningún dispositivo.
// Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "ChainTestSupport.h"
#include "backlinedsp/ui/BigFader.h"
#include "backlinedsp/ui/ChannelColumn.h"
#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/StageGainLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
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

constexpr Density kDensities[] = {Density::Normal, Density::Touch};
using K = ChainNodeKind;

const ChainNodeView* firstOfKind(const ChainState& st, K kind)
{
    for (const auto& n : st.nodes)
        if (n.kind == kind)
            return &n;
    return nullptr;
}

/// Margen (en px) entre una celda y los cuatro lados del nodo, descontada la banda del tipo por arriba.
struct Margins
{
    int left, top, right, bottom;
};
Margins marginsOf(const IRect& cell, const IRect& node, int headBand)
{
    return {cell.x - node.x, cell.y - (node.y + headBand), node.right() - cell.right(), node.bottom() - cell.bottom()};
}

// ---- Parte 1
// ---------------------------------------------------------------------------------------------------------
TEST_CASE("ws226 chain: the selectors of the input and the end of channel sit inside the node with a margin >= pad",
          "[ws226][logic][chain]")
{
    auto session = makeSession();
    session.channels[1].routing = {link(epIn(), epPlugin(3)), link(epIn(), epPlugin(4)), link(epPlugin(3), epPre()),
                                   link(epPlugin(4), epPre())}; // dos ramas hasta el fin de canal
    MockEngine engine(session, EditionLimits::unlimited());
    for (const std::uint32_t channel : {1u, 2u})
    {
        const auto st = consoleCanvas(engine.chainState(ch(channel)));
        for (const auto density : kDensities)
            for (const double zoom : {0.5, 0.75, 1.0, 1.25, 1.5})
                for (const bool tall : {false, true})
                    for (const bool gain : {false, true})
                    {
                        const auto g = computeChainGeometry(st, density, zoom, tall, gain);
                        const int ctl = controlHeight(density);
                        const int pad = nodePad(ctl);
                        const int head = ctl * 2 / 3 + 1;
                        INFO("canal " << channel << " densidad " << static_cast<int>(density) << " zoom " << zoom
                                      << " alto " << tall << " ganancia " << gain);
                        const auto* in = g.find(firstOfKind(st, K::Input)->id);
                        const auto* pre = g.find(firstOfKind(st, K::Pre)->id);
                        REQUIRE((in != nullptr && pre != nullptr));
                        if (zoom < 1.0)
                        {
                            CHECK(in->patchCell.empty()); // la vista general no lleva celdas
                            CHECK(pre->routeCell.empty());
                            continue;
                        }
                        // Entrada: selector + (línea de ganancia)
                        REQUIRE_FALSE(in->patchCell.empty());
                        const auto mi = marginsOf(in->patchCell, in->rect, head);
                        CHECK(mi.left >= pad);
                        CHECK(mi.right >= pad);
                        CHECK(mi.top >= pad);
                        CHECK(in->patchCell.h >= ctl); // objetivo táctil
                        CHECK(mi.bottom >= pad);
                        CHECK(std::abs(mi.top - mi.bottom) <= 1); // margen igual arriba y abajo, con y sin ganancia
                        if (gain)
                        {
                            // la línea de ganancia va a la derecha de la banda del tipo, dentro del nodo
                            REQUIRE_FALSE(in->gainCell.empty());
                            CHECK(in->gainCell.x >= in->rect.x);
                            CHECK(in->gainCell.right() <= in->rect.right());
                            CHECK(in->gainCell.y == in->rect.y);
                            CHECK(in->gainCell.bottom() <= in->rect.y + head);
                        }
                        else
                            CHECK(in->gainCell.empty());
                        // El nodo no crece: 2 x ctl a 100 %
                        CHECK(in->rect.h == static_cast<int>(std::lround(2.0 * ctl * zoom)));
                        // Fin de canal: selector (con ramas, sube lo justo para dejar sitio a la línea de estado)
                        REQUIRE_FALSE(pre->routeCell.empty());
                        const auto mp = marginsOf(pre->routeCell, pre->rect, head);
                        CHECK(mp.left >= pad);
                        CHECK(mp.right >= pad);
                        CHECK(mp.top >= pad); // sin excepción para las ramas (V2: la línea sube a la cabecera)
                        CHECK(pre->routeCell.h >= ctl);
                        CHECK(pre->rect.bottom() - pre->routeCell.bottom() >= pad);
                        // WS-228: la cabecera lleva la celda de la latencia del canal, con o sin ramas
                        REQUIRE_FALSE(pre->captionCell.empty());
                        CHECK(pre->captionCell.y == pre->rect.y);
                        CHECK(pre->captionCell.bottom() <= pre->rect.y + head);
                        CHECK(pre->captionCell.x >= pre->rect.x + pre->rect.w / 2);
                        CHECK(pre->captionCell.right() <= pre->rect.right() - ctl / 2);
                        // Todos los nodos de la fila siguen centrados en la misma línea (los cables salen del centro)
                        for (const auto& a : g.boxes)
                            for (const auto& b : g.boxes)
                                if (st.findNode(a.id)->row == st.findNode(b.id)->row)
                                    CHECK(std::abs((a.rect.y + a.rect.h / 2) - (b.rect.y + b.rect.h / 2)) <= 1);
                        CHECK(in->outPoint.y == in->rect.y + in->rect.h / 2);
                    }
    }
}

TEST_CASE("ws226 chain: the bus input text (RECIBE DE) stays inside its node with a margin >= pad and the input gain "
          "line never touches the ENTRADA label",
          "[ws226][logic][chain]")
{
    MockEngine engine(makeSession(), EditionLimits::unlimited());
    const auto bus = consoleCanvas(engine.chainState(ch(3)));
    const auto voz = consoleCanvas(engine.chainState(ch(1)));
    for (const auto density : kDensities)
        for (const double zoom : {1.0, 1.25, 1.5})
        {
            const int ctl = controlHeight(density);
            const int pad = nodePad(ctl);
            INFO("densidad " << static_cast<int>(density) << " zoom " << zoom);
            // «RECIBE DE»: el texto del nodo de un bus (título y meta) queda dentro, a `pad` del borde
            const auto gb = computeChainGeometry(bus, density, zoom, false, true);
            const auto* in = gb.find(firstOfKind(bus, K::Input)->id);
            REQUIRE(in != nullptr);
            const auto parts = nodeParts(*in, false);
            for (const auto& r : {parts.title, parts.meta})
            {
                CHECK(r.x - in->rect.x >= pad);
                CHECK(in->rect.right() - r.right() >= pad);
                CHECK(r.y >= in->rect.y + (ctl * 2 / 3 + 1));
                CHECK(in->rect.bottom() - r.bottom() >= pad);
            }
            // La ganancia (hasta «-24,0 dB») en la cabecera no pisa el rótulo «ENTRADA» ni sale del nodo
            const auto gv = computeChainGeometry(voz, density, zoom, false, true);
            const auto* vin = gv.find(firstOfKind(voz, K::Input)->id);
            REQUIRE(vin != nullptr);
            REQUIRE_FALSE(vin->gainCell.empty());
            const auto vparts = nodeParts(*vin, false);
            const auto& fonts = FontRegistry::instance();
            const int kindW = juce::GlyphArrangement::getStringWidthInt(fonts.font(TypeRole::Label, density),
                                                                        console::headerText("ENTRADA"));
            const int gainW =
                juce::GlyphArrangement::getStringWidthInt(fonts.consoleFont(ConsoleRole::Stat, density),
                                                          juce::String::fromUTF8(formatStageGainUnit(-24.0f).c_str()));
            CHECK(vparts.kind.x + kindW <= vin->gainCell.right() - gainW);
            CHECK(gainW <= vin->gainCell.w);
            CHECK(vin->gainCell.right() <= vin->rect.right());
        }
}

TEST_CASE(
    "ws226 chain: the module with thumbnails gives the whole height to ON and splits the right column in equal halves",
    "[ws226][logic][chain]")
{
    MockEngine engine(makeSession(), EditionLimits::unlimited());
    auto st = consoleCanvas(engine.chainState(ch(2)));
    for (const bool withKey : {false, true})
    {
        if (withKey)
            for (auto& n : st.nodes)
                if (n.kind == K::Plugin)
                {
                    n.sidechainable = true;
                    n.keyKnown = true;
                }
        for (const auto density : kDensities)
            for (const double zoom : {1.0, 1.25, 1.5})
                for (const bool tall : {false, true})
                {
                    const auto g = computeChainGeometry(st, density, zoom, tall);
                    const int ctl = controlHeight(density);
                    INFO("key " << withKey << " densidad " << static_cast<int>(density) << " zoom " << zoom << " alto "
                                << tall);
                    for (const auto& b : g.boxes)
                    {
                        if (b.kind != K::Plugin)
                            continue;
                        const auto byp = nodeBypassRect(b, false);
                        const auto eye = nodeEyeRect(b, false);
                        const auto menu = b.menuButton;
                        CHECK(byp.y == b.rect.y); // «ON» ocupa todo el alto de su columna
                        CHECK(byp.h == b.rect.h);
                        CHECK(std::abs(menu.h - eye.h) <= 1); // «...» y el ojo, a partes iguales
                        CHECK(menu.h + eye.h == b.rect.h);
                        CHECK(menu.h >= ctl);
                        CHECK(eye.h >= ctl);
                        CHECK(menu.w >= ctl);
                        CHECK(eye.y == menu.bottom());
                        CHECK(eye.bottom() == b.rect.bottom());
                        // los puertos siguen en el centro del lado del nodo (sin KEY) o en su cuarto superior
                        CHECK(b.outPoint.y == b.rect.y + b.rect.h / 2);
                        if (withKey && !b.keyCell.empty())
                        {
                            CHECK(b.keyCell.right() <= menu.x); // la celda KEY no pisa la columna de la derecha
                            CHECK(b.keyCell.bottom() <= b.rect.bottom());
                        }
                    }
                }
    }
}

// ---- Parte 2
// ---------------------------------------------------------------------------------------------------------
juce::Image snapshotOf(juce::Component& c)
{
    return c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
}

int inkIn(const juce::Image& image, juce::Rectangle<int> r)
{
    int n = 0;
    r = r.getIntersection(image.getBounds());
    for (int y = r.getY(); y < r.getBottom(); ++y)
        for (int x = r.getX(); x < r.getRight(); ++x)
            n += image.getPixelAt(x, y).getAlpha() > 0 ? 1 : 0;
    return n;
}

/// Comprueba que cada rótulo marcado de la escala deja tinta a la derecha del carril, que el 0 siempre lleva rótulo y
/// que dos rótulos no se solapan.
void checkScale(BigFader& f, Density d, bool inputRange)
{
    const auto marks = f.scaleMarks();
    const auto image = snapshotOf(f);
    const auto track = f.trackBounds();
    const int lineH =
        static_cast<int>(std::ceil(FontRegistry::instance().consoleFont(ConsoleRole::Stat, d).getHeight() * 1.25f));
    int zeroLabels = 0;
    std::vector<int> rows;
    for (const auto& mark : marks)
    {
        if (mark.db == 0.0f)
        {
            CHECK(mark.label); // el 0 dB nunca se omite
            ++zeroLabels;
        }
        if (!mark.label)
            continue;
        rows.push_back(mark.y);
        const bool minusInf = !inputRange && mark.db <= kMinDb;
        if (minusInf)
            continue; // el −∞ lleva su símbolo bajo el carril (WS-180 c) y no un rótulo junto a él
        const int x0 = f.scaleFits() ? f.scaleTickX() + BigFader::kTickLength + BigFader::kTickGap
                                     : static_cast<int>(std::ceil(track.getRight())) + BigFader::kTickLength + 1;
        // la tinta del rótulo (el tirador lo puede tapar: se mira con el tirador arriba del todo)
        CHECK(inkIn(image, {x0, mark.y - lineH / 2, std::max(1, f.getWidth() - x0), lineH}) > 4);
    }
    CHECK(zeroLabels == 1);
    std::sort(rows.begin(), rows.end());
    for (std::size_t i = 1; i < rows.size(); ++i)
        CHECK(rows[i] - rows[i - 1] >= lineH); // dos rótulos no se pisan
}

TEST_CASE_METHOD(JuceFixture, "ws226 fader: dB numbers beside the rail at every width, both ranges and both densities",
                 "[ws226][fader][widget]")
{
    for (const auto d : kDensities)
        for (const int width : {44, 150})
            for (const bool inputRange : {false, true})
                for (const int extra : {0})
                {
                    BigFader f;
                    f.setStyle(ThemeMode::Dark, d, TextScale::Normal);
                    if (inputRange)
                    {
                        f.setRange(-24.0f, 12.0f); // WS-229 (b): el recorrido de la ganancia de entrada
                        f.setValueShown(false);
                    }
                    f.setSize(width, f.preferredHeight() + extra);
                    f.setValueDb(inputRange ? 12.0f : kMaxDb); // el tirador arriba: no tapa el 0
                    INFO("densidad " << static_cast<int>(d) << " ancho " << width << " entrada " << inputRange
                                     << " extra " << extra);
                    CHECK(f.getWidth() == width); // ninguna medida cambia por la escala
                    CHECK(f.thumbBounds(0.0f).getWidth() >=
                          std::min(static_cast<float>(width - 2), static_cast<float>(f.metrics().ctl)));
                    checkScale(f, d, inputRange);
                }
}

TEST_CASE_METHOD(JuceFixture, "ws226 fader: the zero tick is longer and its number uses the main colour",
                 "[ws226][fader][widget]")
{
    for (const auto d : kDensities)
        for (const int width : {56, 150})
        {
            BigFader f;
            f.setStyle(ThemeMode::Dark, d, TextScale::Normal);
            f.setSize(width, f.preferredHeight() + 100);
            f.setValueDb(kMinDb); // el tirador abajo: no tapa ni el 0 ni el -6
            const auto image = snapshotOf(f);
            const auto brightest = [&](float db)
            {
                int row = -1;
                for (const auto& mark : f.scaleMarks())
                    if (mark.db == db)
                        row = mark.y;
                REQUIRE(row >= 0);
                float best = 0.0f;
                for (int y = row - 6; y <= row + 6; ++y)
                    for (int x = f.getWidth() / 2 + 8; x < f.getWidth(); ++x)
                        best = std::max(best, image.getPixelAt(x, y).getBrightness());
                return best;
            };
            INFO("ancho " << width);
            CHECK(brightest(0.0f) > brightest(-6.0f)); // el texto del 0 dB, en el color principal (más claro)
        }
}

// ---- Parte 3
// ---------------------------------------------------------------------------------------------------------
/// 1 «Voz» [pl1, pl2], 2 «Bajo» [pl3], 3 «Bus FX» (bus) [pl4], 4 «Vacio» sin plugins.
SessionModel emptySession()
{
    SessionModel s;
    s.name = "Prueba";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}};
    auto bajo = makeChannel(2, "Bajo", 2, 2);
    bajo.chain = {PluginId{3}};
    auto bus = makeChannel(3, "Bus FX", 0, 1);
    bus.kind = ChannelKind::Bus;
    bus.chain = {PluginId{4}};
    auto vacio = makeChannel(4, "Coro", 3, 3);
    s.channels = {voz, bajo, bus, vacio};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Comp bajo"),
                 makePlugin(4, "Reverb")};
    s.nextId.ch = 5;
    s.nextId.pl = 5;
    return s;
}

struct Rig
{
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768) : density(d)
    {
        engine = std::make_unique<MockEngine>(emptySession(), EditionLimits::unlimited());
        engine->setStageGainsPublished(true);
        engine->setInputListenPublished(true);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: la marca de visibilidad que mira el temporizador de «Escuchar entrada»
    }
    PluginScreen& openEmpty(std::uint32_t channel = 4)
    {
        rack->showPluginScreen(true, PluginId{}, ch(channel));
        REQUIRE(rack->pluginScreenVisible());
        return *rack->pluginScreen();
    }
    /// Cuántas órdenes `true` y `false` de «Escuchar entrada» recibió el motor simulado.
    int orders(bool on) const
    {
        int n = 0;
        for (const auto& o : engine->inputListenOrders())
            n += o.second == on ? 1 : 0;
        return n;
    }
    Density density;
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

TEST_CASE_METHOD(JuceFixture, "ws226 empty: entering a channel without plugins shows the empty state with its columns",
                 "[ws226][widget][empty]")
{
    for (const auto d : kDensities)
    {
        Rig r(d, 1366, d == Density::Touch ? 900 : 768);
        auto& s = r.openEmpty();
        const auto lm = layoutFor(d, currentTextScale());
        INFO("densidad " << static_cast<int>(d));
        REQUIRE(s.emptyMode());
        CHECK_FALSE(s.plugin().isValid());
        CHECK(s.emptyChannel() == ch(4));
        CHECK(s.state().channelName == "Coro");
        CHECK(s.channelColumn().isVisible());
        CHECK(s.channelColumn().channel() == ch(4)); // los faders y el mute son los del canal
        CHECK(s.chainColumn().cardCount() == 0);     // «CADENA · 0»
        CHECK(s.chainColumn().addButton().isVisible());
        CHECK(s.chainColumn().addButton().getHeight() >= lm.ctl);
        CHECK(s.tabsBar().model().tabs.empty());
        CHECK(s.tabsBar().model().activeTitle == "Sin plugins");
        REQUIRE(s.addFirstButton().isVisible());
        CHECK(s.addFirstButton().getHeight() >= lm.ctl);
        CHECK(s.bodyBounds().contains(s.addFirstButton().getBounds()));
        CHECK(s.statusText().isEmpty()); // ya no hay aviso «Ese canal no tiene plugins»
        // botones sin sentido sin plugin: atenuados
        CHECK_FALSE(s.paramsButton().isEnabled());
        CHECK_FALSE(s.floatButton().isEnabled());
        CHECK_FALSE(s.listenButton().isEnabled());
        CHECK_FALSE(s.bypassToggle().isEnabled());
        CHECK_FALSE(s.previousButton().isEnabled());
        CHECK_FALSE(s.nextButton().isEnabled());
        CHECK_FALSE(s.abButton(AbSlot::A).isEnabled());
        CHECK_FALSE(s.abButton(AbSlot::B).isEnabled());
        CHECK_FALSE(s.abButton(AbSlot::A).isToggled()); // «A» no se ve seleccionado sin plugin
        // el botón principal del centro, en ámbar
        CHECK(s.addFirstButton().isSelected());
        CHECK(s.addFirstButton().isEnabled());
        CHECK(help::textFor(&s.addFirstButton()).isNotEmpty());
        CHECK(help::textFor(&s.addFirstButton()).length() <= 320);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws226 empty: the channel row opens a channel without plugins and one with plugins again",
                 "[ws226][widget][empty]")
{
    Rig r;
    r.rack->showPluginScreen(true, pl(1));
    auto& s = *r.rack->pluginScreen();
    REQUIRE(s.plugin() == pl(1));
    REQUIRE(s.switchToChannel(ch(4))); // antes avisaba y no entraba
    CHECK(s.emptyMode());
    CHECK(s.statusText().isEmpty());
    CHECK(s.channelColumn().channel() == ch(4));
    REQUIRE(s.switchToChannel(ch(2)));
    CHECK_FALSE(s.emptyMode());
    CHECK(s.plugin() == pl(3));
    CHECK(s.channelColumn().channel() == ch(2));
}

TEST_CASE_METHOD(JuceFixture, "ws226 empty: tapping the name of an empty channel in the Rack opens this screen",
                 "[ws226][widget][empty]")
{
    Rig r;
    auto* column = r.rack->column(3);
    REQUIRE(column != nullptr);
    REQUIRE(column->onOpenPanel);
    column->onOpenPanel(ch(4));
    REQUIRE(r.rack->pluginScreenVisible());
    CHECK(r.rack->pluginScreen()->emptyMode());
    CHECK_FALSE(r.rack->pluginsVisible()); // no abre la biblioteca directamente
}

TEST_CASE_METHOD(JuceFixture, "ws226 empty: add from the centre, add from the column, cancel and pick",
                 "[ws226][widget][empty]")
{
    for (const bool fromColumn : {false, true})
    {
        Rig r;
        auto& s = r.openEmpty();
        REQUIRE(s.emptyMode());
        if (fromColumn)
            s.chainColumn().addButton().onClick();
        else
            s.addFirstButton().onClick();
        REQUIRE(r.rack->pluginsVisible()); // el mismo camino: la biblioteca con destino el canal vacío
        REQUIRE(r.rack->pluginsView() != nullptr);
        REQUIRE(r.rack->pluginsView()->pickTarget().has_value());
        CHECK(r.rack->pluginsView()->pickTarget()->channel == ch(4));
        // Cancelar vuelve al estado vacío del mismo canal
        r.rack->pluginsView()->onClose();
        REQUIRE(r.rack->pluginScreenVisible());
        CHECK_FALSE(r.rack->pluginsVisible());
        CHECK(r.rack->pluginScreen()->emptyMode());
        CHECK(r.rack->pluginScreen()->emptyChannel() == ch(4));
        // Volver a abrirla y elegir: el plugin se carga en el canal y se abre su carátula
        if (fromColumn)
            r.rack->pluginScreen()->chainColumn().addButton().onClick();
        else
            r.rack->pluginScreen()->addFirstButton().onClick();
        REQUIRE(r.rack->pluginsVisible());
        REQUIRE(r.engine->addPlugin(ch(4), "Nuevo") == CommandResult::Ok);
        r.rack->pluginsView()->onPicked();
        REQUIRE(r.rack->pluginScreenVisible());
        auto& after = *r.rack->pluginScreen();
        CHECK_FALSE(after.emptyMode());
        REQUIRE(after.plugin().isValid());
        CHECK(after.state().channel == ch(4));
        CHECK(after.state().label == "Nuevo");
    }
}

TEST_CASE_METHOD(JuceFixture, "ws226 empty: with SHOW the add button is dimmed and opens nothing",
                 "[ws226][widget][empty]")
{
    Rig r;
    auto& s = r.openEmpty();
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    s.refresh();
    CHECK(s.addFirstButton().getAlpha() < 1.0f);
    s.addFirstButton().onClick();
    CHECK_FALSE(r.rack->pluginsVisible()); // misma política que añadir en el Rack: sólo el motivo
    CHECK(s.statusText().toStdString() == describeResult(CommandResult::Locked)); // y lo dice
    CHECK(r.engine->state().channels[3].slots.empty());
}

TEST_CASE_METHOD(JuceFixture, "ws226 empty: removing the last plugin from its screen leaves the empty state",
                 "[ws226][widget][empty]")
{
    Rig r;
    r.rack->showPluginScreen(true, pl(3)); // el único de «Bajo»
    auto& s = *r.rack->pluginScreen();
    REQUIRE(s.plugin() == pl(3));
    REQUIRE(r.engine->removePlugin(pl(3)) == CommandResult::Ok);
    s.refresh();
    REQUIRE(r.rack->pluginScreenVisible()); // no se cierra
    CHECK(s.emptyMode());
    CHECK(s.emptyChannel() == ch(2));
    CHECK(s.channelColumn().channel() == ch(2));
}

/// Un toque como lo entrega JUCE (mouseDown y mouseUp) en el centro de `c`.
void tap(juce::Component& c)
{
    const auto p = c.getLocalBounds().getCentre().toFloat();
    const auto now = juce::Time::getCurrentTime();
    const auto event = [&]
    {
        return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys(), 0.0f, 0.0f,
                                0.0f, 0.0f, 0.0f, &c, &c, now, p, now, 1, false);
    };
    c.mouseDown(event());
    c.mouseUp(event());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws226 empty: the buttons that do not apply without a plugin do nothing and announce nothing",
                 "[ws226][widget][empty]")
{
    for (const auto d : kDensities)
    {
        Rig r(d, 1366, d == Density::Touch ? 900 : 768);
        auto& s = r.openEmpty();
        int results = 0;
        s.onResult = [&](CommandResult, const juce::String&) { ++results; };
        const auto signature = [&]
        {
            std::string sig;
            for (const auto& ch : r.engine->state().channels)
            {
                sig += std::to_string(ch.slots.size()) + ":" + std::to_string(ch.gainDb) + ":" + (ch.mute ? "m" : "-") +
                       ";";
                for (const auto& sl : ch.slots)
                    sig += sl.bypass ? "b" : "-";
            }
            return sig;
        };
        const auto before = signature();
        const auto key = juce::KeyPress(juce::KeyPress::returnKey);
        const auto space = juce::KeyPress(juce::KeyPress::spaceKey);
        for (juce::Component* c : std::initializer_list<juce::Component*>{
                 &s.listenButton(), &s.paramsButton(), &s.floatButton(), &s.bypassToggle(), &s.previousButton(),
                 &s.nextButton(), &s.abButton(AbSlot::A), &s.abButton(AbSlot::B), &s.copyAbButton()})
        {
            INFO("densidad " << static_cast<int>(d) << " componente " << c->getTitle());
            CHECK_FALSE(c->isEnabled());
            tap(*c);
            c->keyPressed(key);
            c->keyPressed(space);
        }
        CHECK_FALSE(s.listenButton().held()); // ninguna retención
        CHECK_FALSE(s.listening());
        CHECK_FALSE(s.listenPress());
        s.listenRelease();
        CHECK_FALSE(s.goPrevious());
        CHECK_FALSE(s.goNext());
        CHECK(results == 0);             // ninguna orden a la fuente
        CHECK(s.statusText().isEmpty()); // nada anunciado
        CHECK(s.emptyMode());
        CHECK(signature() == before); // el motor, intacto
    }
}

TEST_CASE_METHOD(JuceFixture, "ws226 empty: Listen to input works in the empty state: press, renew and release",
                 "[ws226][widget][empty]")
{
    Rig r;
    auto& s = r.openEmpty();
    REQUIRE(s.inputStripShown());
    auto& b = s.inputStrip().listenButton();
    REQUIRE(b.isEnabled());
    REQUIRE(b.isVisible());
    CHECK(s.inputStrip().channel() == ch(4));
    b.press();
    CHECK(r.orders(true) == 1);
    CHECK(r.engine->inputListenHeld(ch(4)));
    juce::MessageManager::getInstance()->runDispatchLoopUntil(1200); // el temporizador de la pantalla renueva
    CHECK(r.orders(true) >= 1 + 2);
    CHECK(r.orders(false) == 0);
    b.release();
    CHECK(r.orders(false) == 1);
    CHECK_FALSE(r.engine->inputListenHeld(ch(4)));
    // sin plugin no hay nada que escuchar «sin plugin»: ninguna retención
    CHECK_FALSE(s.listenPress());
    CHECK_FALSE(s.listenButton().held());
}

// ---- Parte 2 en la tira del Rack con bancos (WS-225): 175, 195 y 267 px
// ------------------------------------------------
SessionModel bankSession()
{
    SessionModel s;
    s.name = "Prueba";
    s.audio.sampleRate = 48000.0;
    for (int i = 1; i <= 13; ++i)
        s.channels.push_back(makeChannel(static_cast<std::uint32_t>(i), ("Canal " + std::to_string(i)).c_str(), i, 1));
    s.nextId.ch = 14;
    s.nextId.pl = 1;
    return s;
}

TEST_CASE_METHOD(JuceFixture, "ws226 fader: the dB numbers fit in the bank strips of 175, 195 and 267 px",
                 "[ws226][fader][widget][bank]")
{
    struct Case
    {
        Density density;
        int width, height, strip;
    };
    for (const auto& c : {Case{Density::Normal, 1366, 768, 175}, Case{Density::Touch, 1366, 900, 195},
                          Case{Density::Normal, 1920, 1080, 267}})
    {
        MockEngine engine(bankSession(), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = c.density;
        options.animate = false;
        RackView rack(engine, options);
        rack.setSize(c.width, c.height);
        const auto lineH = static_cast<int>(
            std::ceil(FontRegistry::instance().consoleFont(ConsoleRole::Stat, c.density).getHeight() * 1.25f));
        int checked = 0;
        for (int i = 0; i < rack.columnCount(); ++i)
        {
            auto* col = rack.column(i);
            if (col == nullptr || !col->isVisible() || col->getWidth() != c.strip)
                continue;
            auto& f = col->fader();
            INFO("tira " << c.strip << " px, densidad " << static_cast<int>(c.density) << ", fader " << f.getWidth()
                         << " px, con sitio " << f.scaleFits());
            ++checked;
            f.setValueDb(kMinDb); // el tirador abajo: no tapa los rótulos de arriba
            const auto image = snapshotOf(f);
            const auto track = f.trackBounds();
            const auto marks = f.scaleMarks();
            const int x0 = f.scaleFits() ? f.scaleTickX() + BigFader::kTickLength + BigFader::kTickGap
                                         : static_cast<int>(std::ceil(track.getRight())) + BigFader::kTickLength + 1;
            std::vector<int> rows;
            bool zero = false;
            for (const auto& m : marks)
            {
                zero = zero || (m.db == 0.0f && m.label);
                if (!m.label)
                    continue;
                rows.push_back(m.y);
                CHECK(m.y - lineH / 2 >= f.valueLineHeight()); // no pisa la cifra de arriba
                const bool minusInf = m.db <= kMinDb;
                if (!minusInf)
                    CHECK(inkIn(image, {x0, m.y - lineH / 2, std::max(1, f.getWidth() - x0), lineH}) > 4);
            }
            CHECK(zero);
            std::sort(rows.begin(), rows.end());
            for (std::size_t k = 1; k < rows.size(); ++k)
                CHECK(rows[k] - rows[k - 1] >= lineH);
            // el rótulo más ancho cabe en el fader: no llega al medidor, que es otro componente
            CHECK(x0 + f.scaleLabelWidth() <= f.getWidth());
            CHECK_FALSE(f.getBounds().intersects(col->outMeter().getBounds()));
            CHECK_FALSE(f.getBounds().intersects(col->inMeter().getBounds()));
        }
        CHECK(checked >= 5);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws226 fader: the dB numbers at the three real sizes of the plugin screen columns, both densities",
                 "[ws226][fader][widget]")
{
    for (const auto d : kDensities)
        for (int size = 0; size < kPanelFaderSizes; ++size)
        {
            Rig r(d, 1366, d == Density::Touch ? 900 : 768);
            auto& s = r.openEmpty(); // las dos columnas existen también sin plugin
            s.setFaderSize(size);
            INFO("densidad " << static_cast<int>(d) << " tamano " << size);
            REQUIRE(s.inputStripShown());
            const auto lm = layoutFor(d, currentTextScale());
            const auto sides = panelSideWidths(lm.ctl, lm.gap, true, lm.meterWidth, s.faderExtra(),
                                               panelEdgeGap(d == Density::Touch, lm.gap));
            CHECK(s.inputStripBounds().getWidth() == sides.strip); // la medida de la columna no cambia
            auto& in = s.inputStrip().fader();
            auto& out = s.channelColumn().fader();
            in.setValueDb(12.0f);
            out.setValueDb(kMaxDb);
            checkScale(in, d, true);
            checkScale(out, d, false);
        }
}
} // namespace
