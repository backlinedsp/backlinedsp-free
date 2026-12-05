// WS-214: la ganancia de entrada de la cadena como fader vertical en el borde izquierdo de la pantalla de plugin y
// fuera la ganancia de salida de la interfaz, sobre el Rack completo con MockEngine (widgets JUCE sin ventana: nada en
// el escritorio, ninguna entrada simulada, ningún dispositivo). Pantalla de plugin: la franja de entrada (fader, valor
// tecleado, «0 dB», medidor), los anchos del hueco del editor con y sin las claves del motor y plegada, una orden por
// gesto, SHOW, los medidores de etapa pedidos sólo mientras la franja está a la vista, y que no queda ningún mando ni
// texto de «ganancia de salida». Cadena: el fin de canal como selector de salida (SHOW lo atenúa), la Entrada sin celda
// y con su línea de lectura y la fila «Ganancia de entrada» de la columna derecha (canal y bus). WS-215 retiró la
// ganancia de salida del motor y, con ella, el aviso de la columna con «Poner a 0 dB»: su test pasa a comprobar que no
// queda nada (el aviso de carga se prueba en Ws214RealTests.cpp). Nombres de TEST_CASE sólo ASCII; etiqueta [ws214].

#include "ChainTestSupport.h"
#include "SliderTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"
#include "backlinedsp/ui/rack/StageGainLogic.h"

#include <catch2/catch_approx.hpp>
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

struct ScaleGuard
{
    ScaleGuard() : saved(currentTextScale())
    {
    }
    ~ScaleGuard()
    {
        setCurrentTextScale(saved);
    }
    TextScale saved;
};

const juce::String kMinus = juce::String::fromUTF8("\xE2\x88\x92");

/// 1 «Voz» [pl1, pl2], 2 «Bajo» [pl3], 3 «Bus FX» (bus) [pl4], 4 «Vacio» sin plugins.
SessionModel session()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}};
    auto bajo = makeChannel(2, "Bajo", 2, 2);
    bajo.chain = {PluginId{3}};
    auto bus = makeChannel(3, "Bus FX", 0, 1);
    bus.kind = ChannelKind::Bus;
    bus.chain = {PluginId{4}};
    auto vacio = makeChannel(4, "Vacio", 3, 3);
    s.channels = {voz, bajo, bus, vacio};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Comp bajo"),
                 makePlugin(4, "Reverb")};
    s.nextId.ch = 5;
    s.nextId.pl = 5;
    return s;
}

struct Rig
{
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768, bool published = true) : density(d)
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(published); // por defecto el motor simulado no las publica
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
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}}); // sólo el motor simulado
        rack->floatingEditors().setDisplayOverride(0);
        rack->setSize(width, height);
    }
    PluginScreen& open(std::uint32_t plugin)
    {
        rack->showPluginScreen(true, pl(plugin));
        REQUIRE(rack->pluginScreenVisible());
        return *rack->pluginScreen();
    }
    ChainView& chain(std::uint32_t channel = 1)
    {
        rack->showMode(Mode::Chain);
        auto* c = rack->chainView();
        REQUIRE(c != nullptr);
        c->setChannel(ch(channel));
        return *c;
    }
    const ChannelView& view(std::uint32_t channel) const
    {
        for (const auto& c : engine->state().channels)
            if (c.id == ch(channel))
                return c;
        FAIL("canal inexistente");
        return engine->state().channels.front();
    }
    Density density;
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

bool disjoint(const juce::Rectangle<int>& a, const juce::Rectangle<int>& b)
{
    return !a.intersects(b);
}

std::string helpText(const char* id)
{
    const auto* entry = help::find(id);
    REQUIRE(entry != nullptr);
    return std::string(entry->text);
}

/// Todos los componentes bajo `root` (también los ocultos).
void collect(juce::Component& root, std::vector<juce::Component*>& out)
{
    for (auto* child : root.getChildren())
    {
        out.push_back(child);
        collect(*child, out);
    }
}

bool mentionsOutputGain(const juce::String& text)
{
    return text.containsIgnoreCase("gan. salida") || text.containsIgnoreCase("ganancia de salida");
}
} // namespace

// ---- CA1, CA3: la franja y los anchos
// ------------------------------------------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws214 widget: the strip sits at the left edge, touch sized, and the right column loses its input meter",
    "[ws214][widget][audit]")
{
    ScaleGuard guard;
    for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
        for (const auto d : {Density::Normal, Density::Touch})
            for (const int width : {1024, 1366, 1920})
            {
                setCurrentTextScale(scale);
                const int height = width == 1920 ? 1080 : (d == Density::Touch ? 900 : 768);
                Rig on(d, width, height);
                auto& s = on.open(1);
                const auto lm = layoutFor(d, scale);
                INFO("texto " << static_cast<int>(scale) << " densidad " << static_cast<int>(d) << " ancho " << width);
                const auto sides =
                    panelSideWidths(lm.ctl, lm.gap, true, lm.meterWidth, 0, panelEdgeGap(d == Density::Touch, lm.gap));

                REQUIRE(s.inputStripShown());
                CHECK(s.inputStripBounds().getWidth() == sides.strip);
                CHECK(s.channelColumnBounds().getWidth() == sides.right);
                CHECK(s.chainColumnBounds().getWidth() == sides.expanded);
                CHECK(s.inputStripBounds().getX() < s.chainColumnBounds().getX());
                CHECK(s.inputStripBounds().getRight() + sides.edge == s.chainColumnBounds().getX());
                CHECK(s.inputStripBounds().getHeight() == s.channelColumnBounds().getHeight());
                CHECK(s.inputStripBounds().getY() == s.channelColumnBounds().getY());
                CHECK(s.chainColumnBounds().getRight() + sides.gap == s.bodyBounds().getX());
                CHECK(s.bodyBounds().getRight() + sides.edge == s.channelColumnBounds().getX());

                auto& strip = s.inputStrip();
                REQUIRE(strip.isVisible());
                const auto local = strip.getLocalBounds();
                for (auto* c :
                     std::initializer_list<juce::Component*>{&strip.fader(), &strip.meter(), &strip.captionButton()})
                {
                    CHECK(local.contains(c->getBounds()));
                    CHECK(c->isVisible());
                }
                CHECK(strip.fader().getWidth() >= lm.ctl);
                CHECK(strip.fader().getHeight() >= lm.faderMin);
                CHECK(strip.captionButton().getHeight() >= lm.ctl);
                CHECK(strip.plan().label.h > 0);
                CHECK(strip.captionButton().caption() == "0,0 dB"); // la cifra va en su botón
                CHECK(strip.plan().fits);
                CHECK(disjoint(strip.fader().getBounds(), strip.meter().getBounds()));
                CHECK(disjoint(strip.fader().getBounds(), strip.captionButton().getBounds()));
                CHECK(strip.fader().minDb() == -24.0f);
                CHECK(strip.fader().maxDb() == 12.0f); // WS-229 (b): antes +24
                CHECK(strip.fader().valueText() == "+0,0 dB");

                // La columna derecha: sin el medidor de entrada y con un fader de un objetivo táctil de ancho
                auto& c = s.channelColumn();
                CHECK_FALSE(c.inputMeterShown());
                CHECK_FALSE(c.inMeter().isVisible());
                CHECK(c.fader().getWidth() >= lm.ctl);
                CHECK(c.fader().getHeight() == strip.fader().getHeight()); // los dos faders se alinean
                CHECK(c.fader().getY() + c.getY() == strip.fader().getY() + strip.getY());
                CHECK(c.plan().fits);
                // los dos faders acaban a la misma altura (bajo el de entrada no hay nada: decisión del proyecto)
                CHECK(c.fader().getBottom() + c.getY() == strip.fader().getBottom() + strip.getY());
                CHECK(c.plan().label.h == strip.plan().label.h); // «ENTRADA» y «SALIDA» a la misma altura
            }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws214 widget: the editor hole at 1366 with the strip, without it, and with both columns folded",
                 "[ws214][widget]")
{
    ScaleGuard guard;
    setCurrentTextScale(TextScale::Normal);
    // Normal 1366: 1010 sin franja (motor sin claves) y 962 con ella; Táctil: 894 y 830 (antes de WS-219 c: 906 y 854).
    // Plegadas: 1222 / 1182.
    {
        Rig off(Density::Normal, 1366, 768, false);
        auto& s = off.open(1);
        CHECK_FALSE(s.inputStripShown());
        CHECK(s.channelColumn().inputMeterShown());
        CHECK(s.bodyBounds().getWidth() == 1010);
        CHECK(s.channelColumnBounds().getWidth() == 96);
    }
    {
        Rig on(Density::Normal, 1366, 768);
        auto& s = on.open(1);
        CHECK(s.bodyBounds().getWidth() == 962);
        s.setSideCollapsed(true);
        CHECK_FALSE(s.inputStripShown()); // la franja se pliega con la cadena
        CHECK_FALSE(s.inputStrip().isVisible());
        CHECK(s.bodyBounds().getWidth() == 1342 - 52 - 68 - 16);
        s.setChannelCollapsed(true);
        CHECK(s.bodyBounds().getWidth() == 1222);
        s.setSideCollapsed(false);
        s.setChannelCollapsed(false);
        CHECK(s.inputStripShown());
        CHECK(s.bodyBounds().getWidth() == 962);
    }
    {
        Rig off(Density::Touch, 1366, 900, false);
        auto& s = off.open(1);
        CHECK(s.bodyBounds().getWidth() ==
              894); // WS-219 (c): 906 - 12 (el borde de la columna del canal, 24 px en Táctil)
    }
    {
        Rig on(Density::Touch, 1366, 900);
        auto& s = on.open(1);
        CHECK(s.bodyBounds().getWidth() == 830); // WS-219 (c): 854 - 24 (dos bordes de 24 px en Táctil)
        s.setSideCollapsed(true);
        s.setChannelCollapsed(true);
        CHECK(s.bodyBounds().getWidth() == 1182);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws214 widget: the strip appears and goes away with the keys of the engine, without a stale panel",
                 "[ws214][widget]")
{
    Rig r;
    auto& s = r.open(1);
    REQUIRE(s.inputStripShown());
    REQUIRE(r.engine->setInputGainDb(ch(1), 5.0f) == CommandResult::Ok);
    CHECK(s.inputStrip().fader().valueText() == "+5,0 dB");
    r.engine->setStageGainsPublished(false); // otro motor, otra sesión: ninguna cifra falsa en pantalla
    CHECK_FALSE(s.inputStripShown());
    CHECK_FALSE(s.inputStrip().isVisible());
    CHECK(s.channelColumn().inputMeterShown());
    CHECK(s.bodyBounds().getWidth() == 1010);
    s.updateMeters();
    CHECK_FALSE(r.engine->stageMetersWanted());
    CHECK(applyStageGain(*r.engine, ch(1), StageGain::Input, 6.0f) == CommandResult::Unsupported);
    CHECK(r.view(1).inputGainDb == 5.0f);
    r.engine->setStageGainsPublished(true);
    CHECK(s.inputStripShown());
}

// ---- CA1: gestos y órdenes
// -------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws214 widget: dragging sends one order per tenth, releasing none, and the value follows",
                 "[ws214][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& strip = s.inputStrip();
    auto& f = strip.fader();
    CHECK(r.engine->stageGainOrders() == 0);
    // Un arrastre: el fader avisa por cada valor distinto; sólo las décimas distintas son una orden
    f.setValueDb(3.0f, true);
    CHECK(r.engine->stageGainOrders() == 1);
    CHECK(r.view(1).inputGainDb == 3.0f);
    f.setValueDb(3.04f, true); // la misma décima: ninguna orden más
    CHECK(r.engine->stageGainOrders() == 1);
    f.setValueDb(-8.0f, true);
    CHECK(r.engine->stageGainOrders() == 2);
    CHECK(r.view(1).inputGainDb == -8.0f);
    f.onGesture(false); // soltar donde está no repite la orden
    CHECK(r.engine->stageGainOrders() == 2);
    CHECK(f.valueText() == kMinus + "8,0 dB");
    // Más allá de los extremos satura
    f.setValueDb(99.0f, true);
    CHECK(r.view(1).inputGainDb == 12.0f);
    CHECK(f.valueText() == "+12,0 dB");
    f.setValueDb(-99.0f, true);
    CHECK(r.view(1).inputGainDb == -24.0f);
    // Un tramo largo: nunca más órdenes que valores distintos
    const int before = r.engine->stageGainOrders();
    int distinct = 0;
    float last = f.valueDb();
    for (int i = -60; i <= 60; ++i)
    {
        f.setValueDb(static_cast<float>(i) * 0.04f, true);
        if (std::abs(f.valueDb() - last) > 0.0f)
        {
            ++distinct;
            last = f.valueDb();
        }
    }
    CHECK(r.engine->stageGainOrders() - before <= distinct + 1);
    // El fader del canal no se toca
    CHECK(r.view(1).gainDb == 0.0f);
}

TEST_CASE_METHOD(JuceFixture, "ws214 widget: the carril maps to minus 24 and plus 12 and 0 dB is where it should",
                 "[ws214][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& f = s.inputStrip().fader();
    CHECK(f.dbForY(f.trackBounds().getY()) == Catch::Approx(12.0f));
    CHECK(f.dbForY(f.trackBounds().getBottom()) == Catch::Approx(-24.0f));
    CHECK(f.dbForY(f.yForDb(0.0f)) == Catch::Approx(0.0f).margin(0.01));
    // WS-229 (b): el 0 dB queda a dos tercios del recorrido (de abajo arriba), no en el centro.
    CHECK(f.yForDb(0.0f) ==
          Catch::Approx(f.trackBounds().getBottom() - f.trackBounds().getHeight() * 2.0f / 3.0f).margin(0.01));
    CHECK(f.yForDb(6.0f) < f.yForDb(0.0f));
    // La marca de 0 dB existe en la escala
    const auto marks = f.scaleMarks();
    CHECK(std::any_of(marks.begin(), marks.end(), [](const FaderMark& m) { return m.db == 0.0f; }));
    // Los rótulos de WS-229 (b), de arriba abajo: +12, +6, 0, −6, −12, −18, −24 (sin marcas repetidas).
    const std::vector<float> expected{12.0f, 6.0f, 0.0f, -6.0f, -12.0f, -18.0f, -24.0f};
    REQUIRE(marks.size() == expected.size());
    for (std::size_t i = 0; i < marks.size(); ++i)
        CHECK(marks[i].db == expected[i]);
    CHECK(std::any_of(marks.begin(), marks.end(), [](const FaderMark& m) { return m.db == 0.0f && m.label; }));
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws214 widget: tapping the value types it, one order, bad text changes nothing, 0 dB resets with one order",
    "[ws214][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& strip = s.inputStrip();
    REQUIRE_FALSE(strip.editing());
    // C1: el fader de la franja no tiene banda de cifra ni zona de tecleo (la cifra va en su botón)
    CHECK_FALSE(strip.fader().isValueTapZone(2.0f));
    strip.captionButton().onClick();
    REQUIRE(strip.editing());
    CHECK(strip.field().getText() == "0,0");
    strip.field().setText("+6", false);
    CHECK(strip.commitText());
    CHECK_FALSE(strip.editing());
    CHECK(r.engine->stageGainOrders() == 1); // una orden
    CHECK(r.view(1).inputGainDb == 6.0f);
    CHECK(strip.fader().valueDb() == 6.0f);

    strip.captionButton().onClick();
    REQUIRE(strip.editing());
    strip.field().setText(kMinus + "2,5", false);
    CHECK(strip.commitText());
    CHECK(r.engine->stageGainOrders() == 2);
    CHECK(r.view(1).inputGainDb == -2.5f);

    // Un valor que ya vale eso no es una orden
    strip.captionButton().onClick();
    strip.field().setText("-2,5", false);
    CHECK(strip.commitText());
    CHECK(r.engine->stageGainOrders() == 2);

    // Fuera de rango o ilegible: el campo sigue abierto, avisa y no sale ninguna orden; Esc lo cierra
    for (const char* bad : {"30", "-25", "abc", "", "-inf"})
    {
        strip.captionButton().onClick();
        strip.field().setText(bad, false);
        CHECK_FALSE(strip.commitText());
        CHECK(strip.entryError());
        CHECK(strip.editing());
        CHECK(strip.field().getTitle().contains("24"));
        CHECK(r.engine->stageGainOrders() == 2);
        CHECK(r.view(1).inputGainDb == -2.5f);
        strip.cancelEdit();
        CHECK_FALSE(strip.editing());
        CHECK_FALSE(strip.entryError());
    }

    // Teclear 0: una orden; ya en 0, ninguna (el doble toque en el carril lo cubre su test aparte)
    strip.captionButton().onClick();
    strip.field().setText("0", false);
    CHECK(strip.commitText());
    CHECK(r.engine->stageGainOrders() == 3);
    CHECK(r.view(1).inputGainDb == 0.0f);
    CHECK(strip.fader().valueDb() == 0.0f);
    strip.captionButton().onClick();
    strip.field().setText("0", false);
    CHECK(strip.commitText());
    CHECK(r.engine->stageGainOrders() == 3);
    // Lo cambia «otro» (la Cadena, otro cliente): la franja lo sigue
    REQUIRE(r.engine->setInputGainDb(ch(1), 9.0f) == CommandResult::Ok);
    CHECK(strip.fader().valueDb() == 9.0f);
    CHECK(strip.fader().valueText() == "+9,0 dB");
}

TEST_CASE_METHOD(JuceFixture, "ws214 widget: with SHOW the strip stays alive and nothing is dimmed",
                 "[ws214][widget][show]")
{
    Rig r;
    auto& s = r.open(3); // «Comp bajo», del canal 2
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    s.refresh();
    auto& strip = s.inputStrip();
    REQUIRE(s.inputStripShown());
    for (auto* c : std::initializer_list<juce::Component*>{&strip.fader(), &strip.captionButton()})
    {
        CHECK(c->isEnabled());
        CHECK(c->getAlpha() == 1.0f);
    }
    strip.captionButton().onClick();
    strip.field().setText("+3", false);
    CHECK(strip.commitText());
    CHECK(r.view(2).inputGainDb == 3.0f);
    CHECK(r.engine->stageGainOrders() == 1);
    strip.captionButton().onClick();
    strip.field().setText("0", false);
    CHECK(strip.commitText());
    CHECK(r.view(2).inputGainDb == 0.0f);
    CHECK(r.view(2).sends.empty()); // ni un envío ni un cambio de routing: sólo la ganancia
}

TEST_CASE_METHOD(JuceFixture, "ws214 widget: changing to a plugin of another channel moves the strip to that channel",
                 "[ws214][widget]")
{
    Rig r;
    auto& s = r.open(1);
    REQUIRE(r.engine->setInputGainDb(ch(2), 4.0f) == CommandResult::Ok);
    CHECK(s.inputStrip().channel() == ch(1));
    CHECK(s.inputStrip().fader().valueDb() == 0.0f);
    s.showPlugin(pl(3));
    CHECK(s.inputStrip().channel() == ch(2));
    CHECK(s.inputStrip().fader().valueDb() == 4.0f);
    // Un campo a medias del canal anterior no pasa al nuevo
    s.inputStrip().captionButton().onClick();
    REQUIRE(s.inputStrip().editing());
    s.showPlugin(pl(1));
    CHECK_FALSE(s.inputStrip().editing());
    CHECK(s.inputStrip().fader().valueDb() == 0.0f);
}

// ---- CA2: ninguna ganancia de salida en la pantalla de plugin
// -----------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws214 widget: there is no output gain control or text anywhere on the plugin screen",
                 "[ws214][widget]")
{
    Rig r;
    auto& s = r.open(1); // WS-215: la ganancia de salida ya no existe ni en el motor simulado
    s.refresh();
    s.updateMeters();
    std::vector<juce::Component*> all;
    collect(s, all);
    for (auto* c : all)
    {
        INFO(c->getTitle().toStdString());
        CHECK_FALSE(mentionsOutputGain(c->getTitle()));
        CHECK_FALSE(mentionsOutputGain(c->getDescription()));
        if (auto* handler = c->getAccessibilityHandler())
            CHECK_FALSE(mentionsOutputGain(handler->getTitle()));
    }
    for (const char* id :
         {"panel.channel-gain-out", "panel.channel-gain-in", "gain.panel", "chain.node-gain-out", "chain.node-gain-in"})
        CHECK(help::find(id) == nullptr);
    // La columna derecha: medidor de salida, fader y «M» (ninguna celda)
    auto& c = s.channelColumn();
    CHECK(c.outMeter().isVisible());
    CHECK(c.fader().isVisible());
    CHECK(c.muteToggle().isVisible());
    CHECK(c.foldButton().isVisible());
    CHECK(c.getChildren().size() == 5);
    // El texto de ayuda del plegado no habla de ganancias
    CHECK(helpText("panel.channel-fold").find("ganancia") == std::string::npos);
    CHECK(helpText("panel.channel-fold-auto").find("ganancia") == std::string::npos);
}

// ---- CA7: medidores de etapa bajo demanda
// ------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws214 widget: the stage meters are requested only while the strip is on view and are released",
                 "[ws214][widget][meters]")
{
    Rig r;
    CHECK_FALSE(r.engine->stageMetersWanted());
    CHECK(r.engine->stageMeterSubscriptions() == 0);
    auto& s = r.open(1);
    s.updateMeters();
    CHECK(r.engine->stageMetersWanted());
    CHECK(s.stageMetersWanted());
    CHECK(r.engine->stageMeterSubscriptions() == 1);
    s.updateMeters(); // idempotente
    s.updateMeters();
    CHECK(r.engine->stageMeterSubscriptions() == 1);

    // Plegar la columna derecha no quita la franja: sigue pidiéndolos
    s.setChannelCollapsed(true);
    s.updateMeters();
    CHECK(r.engine->stageMetersWanted());
    CHECK(r.engine->stageMeterSubscriptions() == 1);
    s.setChannelCollapsed(false);
    // Plegar la cadena pliega la franja con ella: se sueltan
    s.setSideCollapsed(true);
    s.updateMeters();
    CHECK_FALSE(r.engine->stageMetersWanted());
    CHECK(r.engine->stageMeterReleases() == 1);
    s.setSideCollapsed(false);
    s.updateMeters();
    CHECK(r.engine->stageMetersWanted());
    CHECK(r.engine->stageMeterSubscriptions() == 2);

    // Cerrar la pantalla: baja (sin esperar al temporizador)
    r.rack->showPluginScreen(false);
    CHECK_FALSE(r.engine->stageMetersWanted());
    CHECK(r.engine->stageMeterReleases() == 2);
    auto& again = r.open(3);
    again.updateMeters();
    CHECK(r.engine->stageMetersWanted());
    CHECK(r.engine->stageMeterSubscriptions() == 3);

    // Quitar la vista entera con la pantalla abierta: nunca queda encendido
    r.rack.reset();
    CHECK_FALSE(r.engine->stageMetersWanted());
    CHECK(r.engine->stageMeterReleases() == 3);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws214 widget: a motor without the gains never asks for the stage meters or shows a strip",
                 "[ws214][widget][meters]")
{
    Rig r(Density::Normal, 1366, 768, false);
    auto& s = r.open(1);
    s.updateMeters();
    CHECK_FALSE(r.engine->stageMetersWanted());
    CHECK(r.engine->stageMeterSubscriptions() == 0);
    CHECK_FALSE(s.inputStripShown());
    CHECK_FALSE(s.inputStrip().isVisible());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws214 widget: the strip meter reads after the gain, a bus has one and no data draws nothing",
                 "[ws214][widget][meters]")
{
    Rig r;
    auto& s = r.open(1);
    r.engine->update(0.5);
    s.updateMeters();
    r.engine->update(0.5);
    s.updateMeters();
    auto& m = s.inputStrip().meter();
    const float physical = m.levels().peakDb;
    CHECK(s.inputStrip().feedCount() >= 1);

    REQUIRE(r.engine->setInputGainDb(ch(1), 6.0f) == CommandResult::Ok);
    r.engine->update(0.5);
    s.updateMeters();
    CHECK(m.levels().peakDb == Catch::Approx(physical + 6.0f).margin(0.5)); // tras la ganancia
    CHECK(r.engine->meters(ch(1)).inAfterGain);

    // Un bus tiene su franja con su medidor
    r.rack->showPluginScreen(false);
    auto& bus = r.open(4);
    REQUIRE(bus.channelColumn().isBus());
    REQUIRE(bus.inputStripShown());
    bus.updateMeters();
    r.engine->update(0.6);
    bus.updateMeters();
    CHECK(bus.inputStrip().meter().getAlpha() == 1.0f);
    CHECK(bus.inputStrip().feedCount() >= 1);

    // Sin dato: el medidor queda en silencio (nunca un nivel inventado)
    ChannelMeters none;
    none.inAfterGain = false;
    none.in.peakDb = -3.0f;
    bus.inputStrip().setMeters(none);
    CHECK(bus.inputStrip().meter().levels().peakDb <= kMinDb + 0.1f);

    r.rack->showPluginScreen(false);
    r.engine->update(0.7);
    CHECK_FALSE(r.engine->meters(ch(1)).inAfterGain);
}

// ---- CA4: la Cadena, nodos
// --------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws214 chain: the end of channel is only a route selector and opens the same Va a list, dim with SHOW",
                 "[ws214][chain][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const std::uint32_t channel : {1u, 3u})
        {
            Rig r(d);
            auto& chain = r.chain(channel);
            const int ctl = metricsFor(d).controlHeight;
            INFO("densidad " << static_cast<int>(d) << " canal " << channel);
            auto* cell = chain.canvas().routeCellFor(preNode(channel));
            REQUIRE(cell != nullptr);
            CHECK(cell->getHeight() >= ctl);
            CHECK(cell->getWidth() >= 4 * ctl - 1);
            CHECK(juce::String("Va a: ") + cell->port() ==
                  chain.column().data().route); // la misma salida que la celda «Va a»
            CHECK(cell->port().isNotEmpty());
            CHECK_FALSE(cell->port().startsWith("Va a")); // sin el prefijo: «Sal 1 ▾»
            CHECK_FALSE(cell->locked());
            CHECK(help::idOf(*cell) == "chain.node-route");
            // Ninguna celda ni texto de ganancia en el fin de canal
            CHECK(chain.geometry().find(preNode(channel))->gainCell.empty());
            // Tocarlo abre la lista «Va a»
            REQUIRE_FALSE(chain.overlayOpen());
            cell->onClick();
            CHECK(chain.overlayOpen());
            CHECK(chain.selectedNode() == NodeId{});
            // El mismo toque por el impacto del lienzo
            chain.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
            CHECK_FALSE(chain.overlayOpen());
            const auto* box = chain.geometry().find(preNode(channel));
            chain.tapCanvas(box->routeCell.x + box->routeCell.w / 2, box->routeCell.y + box->routeCell.h / 2);
            CHECK(chain.overlayOpen());
        }
    // SHOW: el selector se ve atenuado y se toca igual (la lista dice por qué no se puede cambiar)
    Rig r;
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    auto& chain = r.chain(1);
    chain.refresh();
    auto* cell = chain.canvas().routeCellFor(preNode(1));
    REQUIRE(cell != nullptr);
    CHECK(cell->locked());
    cell->onClick();
    CHECK(chain.overlayOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws214 chain: with a connection armed the route selector acts like the body of the node",
                 "[ws214][chain][widget]")
{
    Rig r;
    auto& chain = r.chain(1);
    auto* cell = chain.canvas().routeCellFor(preNode(1));
    REQUIRE(cell != nullptr);
    chain.tapOutPort(plNode(2)); // arma una conexión desde el último plugin
    REQUIRE(chain.connecting());
    cell->onClick(); // el selector no abre «Va a»: conecta (o cancela) como el cuerpo del nodo
    CHECK_FALSE(chain.overlayOpen());
    CHECK_FALSE(chain.connecting());
    // Sin conexión armada sí abre la lista
    cell = chain.canvas().routeCellFor(preNode(1));
    REQUIRE(cell != nullptr);
    cell->onClick();
    CHECK(chain.overlayOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws214 chain: the widths of the nodes are the same with and without the engine gains",
                 "[ws214][chain][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const int zoom : {0, 1, 2})
            for (const std::uint32_t channel : {1u, 3u})
            {
                Rig off(d, 1366, 768, false);
                Rig on(d, 1366, 768, true);
                REQUIRE(on.engine->setInputGainDb(ch(channel), 6.0f) == CommandResult::Ok);
                auto& a = off.chain(channel);
                auto& b = on.chain(channel);
                a.setZoomLevel(zoom);
                b.setZoomLevel(zoom);
                INFO("densidad " << static_cast<int>(d) << " zoom " << zoom << " canal " << channel);
                const auto& ga = a.geometry();
                const auto& gb = b.geometry();
                CHECK(ga.width == gb.width);
                CHECK(ga.height == gb.height);
                REQUIRE(ga.boxes.size() == gb.boxes.size());
                for (std::size_t i = 0; i < ga.boxes.size(); ++i)
                {
                    CHECK(ga.boxes[i].rect == gb.boxes[i].rect);
                    // con la línea bajo el selector, éste cede su alto (sin bajar de un objetivo táctil)
                    CHECK(ga.boxes[i].patchCell.x == gb.boxes[i].patchCell.x);
                    CHECK(ga.boxes[i].patchCell.y == gb.boxes[i].patchCell.y);
                    CHECK(ga.boxes[i].patchCell.w == gb.boxes[i].patchCell.w);
                    CHECK(ga.boxes[i].patchCell.h >= gb.boxes[i].patchCell.h);
                }
            }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws214 chain: the Input has no gain cell, only a read-only line when the gain is not 0 dB",
                 "[ws214][chain][widget]")
{
    for (const std::uint32_t channel : {1u, 3u})
    {
        Rig r;
        auto& chain = r.chain(channel);
        INFO("canal " << channel);
        CHECK_FALSE(chain.canvas().inputGainLineShown()); // a 0 dB no hay nada
        CHECK(chain.geometry().find(inNode(channel))->gainCell.empty());
        REQUIRE(r.engine->setInputGainDb(ch(channel), 6.0f) == CommandResult::Ok);
        chain.refresh();
        CHECK(chain.canvas().inputGainLineShown());
        const auto* box = chain.geometry().find(inNode(channel));
        REQUIRE(box != nullptr);
        REQUIRE_FALSE(box->gainCell.empty());
        // La línea no es un hijo con objetivo táctil propio: es un trozo del lienzo; tocarla lleva el foco a la fila
        const int before = chain.column().gainFocusRequests();
        chain.tapCanvas(box->gainCell.x + box->gainCell.w / 2, box->gainCell.y + box->gainCell.h / 2);
        CHECK(chain.column().gainFocusRequests() == before + 1);
        CHECK(chain.selectedNode() == NodeId{}); // no selecciona ni abre «Recibe de»
        CHECK_FALSE(chain.receives().isOpen());
        // La vuelta a 0 dB la quita
        REQUIRE(r.engine->setInputGainDb(ch(channel), 0.0f) == CommandResult::Ok);
        chain.refresh();
        CHECK_FALSE(chain.canvas().inputGainLineShown());
        CHECK(chain.geometry().find(inNode(channel))->gainCell.empty());
    }
    // Un motor sin las claves: nada
    Rig r(Density::Normal, 1366, 768, false);
    auto& chain = r.chain(1);
    CHECK_FALSE(chain.canvas().inputGainLineShown());
    CHECK_FALSE(chain.column().gainRowShown());
}

// ---- CA5, CA6: la fila de la columna y el aviso
// ------------------------------------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws214 chain: the Gain row above the fader row sets the input gain with one order per tenth, also with SHOW",
    "[ws214][chain][widget]")
{
    for (const std::uint32_t channel : {1u, 3u}) // un canal y un bus
        for (const bool show : {false, true})
        {
            Rig r;
            if (show)
                REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
            auto& chain = r.chain(channel);
            auto& col = chain.column();
            INFO("canal " << channel << (show ? " con SHOW" : ""));
            REQUIRE(col.gainRowShown());
            // Encima de la fila «Fader», con los mismos componentes
            CHECK(col.gainSlider().getBottom() <= col.faderSlider().getY());
            CHECK(col.gainSlider().getHeight() == col.faderSlider().getHeight());
            CHECK(col.gainSlider().getHeight() >= metricsFor(r.density).controlHeight);
            CHECK(col.gainValueButton().getHeight() >= metricsFor(r.density).controlHeight);
            CHECK(col.gainSlider().minDb() == -24.0f);
            CHECK(col.gainSlider().maxDb() == 12.0f);
            CHECK(col.gainSlider().isEnabled());
            CHECK(col.gainSlider().getAlpha() == 1.0f);
            CHECK(col.gainValueButton().getTitle().isNotEmpty());
            CHECK(help::idOf(col.gainSlider()) == "chain.col-gain");
            CHECK(help::idOf(col.gainValueButton()) == "chain.col-gain-value");

            auto& sl = col.gainSlider();
            // WS-277 (b): sólo el mando agarra. Antes un toque en el carril saltaba a 3 dB y mandaba al instante; ahora
            // se agarra el mando donde está (ninguna orden) y se arrastra hasta 3 dB.
            const int ordersBefore = r.engine->stageGainOrders();
            pressThumb(sl);
            CHECK(r.engine->stageGainOrders() == ordersBefore);
            sl.dragAt(sl.xForDb(3.0f));
            CHECK(r.engine->stageGainOrders() == 1);
            CHECK(r.view(channel).inputGainDb == Catch::Approx(3.0f).margin(0.05));
            sl.dragAt(sl.xForDb(3.0f)); // el mismo punto: ninguna orden más
            CHECK(r.engine->stageGainOrders() == 1);
            sl.dragAt(sl.xForDb(-8.0f));
            CHECK(r.engine->stageGainOrders() == 2);
            sl.releaseAt(sl.xForDb(-8.0f)); // soltar donde está no repite
            CHECK(r.engine->stageGainOrders() == 2);
            CHECK(r.view(channel).inputGainDb == Catch::Approx(-8.0f).margin(0.05));
            CHECK(col.gainValueButton().text() == kMinus + "8,0 dB");
            CHECK(r.view(channel).gainDb == 0.0f); // el fader del canal no se toca

            // Teclear: el mismo panel de texto que el fader
            col.gainValueButton().onClick();
            REQUIRE(chain.levelEntry().isOpen());
            chain.levelEntry().setName("zzz");
            CHECK_FALSE(chain.levelEntry().submit());
            CHECK(chain.levelEntry().error().isNotEmpty());
            CHECK(r.engine->stageGainOrders() == 2);
            chain.levelEntry().setName("+6,5");
            CHECK(chain.levelEntry().submit());
            CHECK(r.engine->stageGainOrders() == 3);
            CHECK(r.view(channel).inputGainDb == 6.5f);
            CHECK(col.gainValueButton().text() == "+6,5 dB");
            CHECK(r.view(channel).sends.empty());
        }
}

TEST_CASE_METHOD(JuceFixture, "ws215 chain: the column has no output gain warning button or help",
                 "[ws214][ws215][chain][widget]")
{
    // WS-215 sustituye a «ws214 chain: an inherited output gain shows a warning with Set to 0 dB...»: la ganancia de
    // salida de la cadena ya no existe en el motor, así que la columna no tiene aviso, ni «Poner a 0 dB», ni ayuda de
    // ese botón, con y sin SHOW, en canales y buses. El aviso de una sesión de la beta.17 llega al cargarla
    // («ws215 real: ...» en Ws214RealTests.cpp).
    for (const bool show : {false, true})
        for (const std::uint32_t channel : {1u, 3u})
        {
            Rig r;
            if (show)
                REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
            REQUIRE(r.engine->setInputGainDb(ch(channel), -3.0f) == CommandResult::Ok);
            auto& chain = r.chain(channel);
            chain.refresh();
            INFO((show ? "con SHOW" : "sin SHOW") << ", canal " << channel);
            REQUIRE(chain.column().gainRowShown()); // la de entrada sigue
            std::vector<juce::Component*> all;
            collect(chain.column(), all);
            for (auto* c : all)
            {
                INFO(c->getTitle().toStdString());
                CHECK_FALSE(c->getTitle().containsIgnoreCase("salida de la cadena"));
                CHECK_FALSE(c->getTitle().containsIgnoreCase("Poner a 0"));
                CHECK(help::idOf(*c) != "chain.col-gain-out-zero");
                if (auto* button = dynamic_cast<IconButton*>(c))
                    CHECK_FALSE(button->text().containsIgnoreCase("Poner a 0"));
            }
        }
    CHECK(help::find("chain.col-gain-out-zero") == nullptr);
}

TEST_CASE_METHOD(JuceFixture, "ws214 chain: the old gain cells and panel are gone from the Chain",
                 "[ws214][chain][widget]")
{
    Rig r;
    REQUIRE(r.engine->setInputGainDb(ch(1), 6.0f) == CommandResult::Ok);
    auto& chain = r.chain(1);
    std::vector<juce::Component*> all;
    collect(chain, all);
    for (auto* c : all)
    {
        INFO(c->getTitle().toStdString());
        CHECK_FALSE(c->getTitle().containsIgnoreCase("gan. entrada"));
        CHECK_FALSE(c->getTitle().containsIgnoreCase("gan. salida"));
        // WS-215: tampoco el aviso de la columna (ver «ws215 chain: ...»)
    }
    CHECK(help::find("chain.node-gain-in") == nullptr);
    CHECK(help::find("chain.node-gain-out") == nullptr);
}

// ---- CA8: ayudas
// ------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws214 help: every new control has its help text of at most 320 characters",
                 "[ws214][help]")
{
    for (const char* id :
         {"panel.input-strip", "panel.input-strip-value", "panel.input-strip-fader", "panel.input-strip-meter",
          "chain.node-gain-line", "chain.node-route", "chain.col-gain", "chain.col-gain-value"})
    {
        INFO(id);
        const auto text = helpText(id);
        CHECK_FALSE(text.empty());
        CHECK(juce::String::fromUTF8(text.c_str()).length() <= 320);
        CHECK(text.find("hover") == std::string::npos);
        CHECK(text.find("clic derecho") == std::string::npos);
    }
    Rig r;
    auto& s = r.open(1);
    auto& strip = s.inputStrip();
    CHECK(help::idOf(strip) == "panel.input-strip");
    CHECK(help::idOf(strip.fader()) == "panel.input-strip-fader");
    CHECK(help::idOf(strip.meter()) == "panel.input-strip-meter");
    CHECK(help::idOf(strip.captionButton()) == "panel.input-strip-value");
    // Nombres accesibles con el canal y la cifra
    CHECK(strip.fader().getTitle().contains("Ganancia de entrada"));
    CHECK(strip.fader().getTitle().contains("Voz"));
    CHECK(strip.captionButton().getTitle().contains("Voz"));
    CHECK(strip.field().getTitle() == "Ganancia de entrada (dB)");
}

namespace
{
juce::MouseEvent mouseAt(juce::Component& c, float y, int clicks, bool dragged = false)
{
    const auto source = juce::Desktop::getInstance().getMainMouseSource();
    const juce::Point<float> p(static_cast<float>(c.getWidth()) * 0.5f, y);
    return juce::MouseEvent(source, p, juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c,
                            juce::Time::getCurrentTime(), p, juce::Time::getCurrentTime(), clicks, dragged);
}
} // namespace

// WS-277 (a): reescrito. Antes las pulsaciones caían en el carril y la primera «saltaba» al punto y mandaba al
// instante; ahora sólo el mando agarra: todas las pulsaciones van SOBRE EL MANDO y la primera no manda nada (el valor
// de partida se pone antes con el motor). Lo que fijaba sigue fijado: la segunda pulsación vale 0 dB al soltar (una
// orden, sin la de la primera pulsación) o, si se arrastra, pasa a ser un arrastre normal sin 0 dB; un triple toque no
// deja nada tragado. El comportamiento en el carril se prueba en Ws277WidgetTests.cpp.
TEST_CASE_METHOD(JuceFixture,
                 "ws214 widget: the second press of a double tap sends 0 dB on release, or becomes a normal drag",
                 "[ws214][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& f = s.inputStrip().fader();
    REQUIRE(r.engine->setInputGainDb(ch(1), 12.0f) == CommandResult::Ok);
    int base = r.engine->stageGainOrders();
    const float yHigh = f.yForDb(12.0f);
    // (a) El orden real de JUCE: down1, up1, down2 (numberOfClicks = 2), up2, mouseDoubleClick -> [0]
    f.mouseDown(mouseAt(f, yHigh, 1));
    CHECK(r.engine->stageGainOrders() == base); // WS-277: la primera agarra el mando y no manda nada
    CHECK(r.view(1).inputGainDb == Catch::Approx(12.0f).margin(0.15));
    f.mouseUp(mouseAt(f, yHigh, 1));
    f.mouseDown(mouseAt(f, yHigh, 2));
    CHECK(r.engine->stageGainOrders() == base); // la segunda no manda nada al pulsar
    f.mouseUp(mouseAt(f, yHigh, 2));
    CHECK(r.engine->stageGainOrders() == base + 1); // suelta sin arrastrar: 0 dB, una orden
    CHECK(r.view(1).inputGainDb == 0.0f);
    f.mouseDoubleClick(mouseAt(f, yHigh, 2));
    CHECK(r.engine->stageGainOrders() == base + 1);
    CHECK(f.valueDb() == 0.0f);

    // (b) down1, up1, down2, arrastre largo, up2 -> [valores del arrastre], sin 0 dB
    REQUIRE(r.engine->setInputGainDb(ch(1), 8.0f) == CommandResult::Ok);
    base = r.engine->stageGainOrders();
    const float yA = f.yForDb(8.0f);
    f.mouseDown(mouseAt(f, yA, 1));
    f.mouseUp(mouseAt(f, yA, 1));
    CHECK(r.engine->stageGainOrders() == base);
    f.mouseDown(mouseAt(f, yA, 2));
    f.mouseDrag(mouseAt(f, yA + 1.0f, 2, true)); // dentro del umbral: sigue sin decidir
    CHECK(r.engine->stageGainOrders() == base);
    f.mouseDrag(mouseAt(f, f.yForDb(-3.0f), 2, true)); // pasa el umbral: arrastre normal
    CHECK(r.view(1).inputGainDb == Catch::Approx(-3.0f).margin(0.2));
    f.mouseDrag(mouseAt(f, f.yForDb(-9.0f), 2, true));
    CHECK(r.view(1).inputGainDb == Catch::Approx(-9.0f).margin(0.2));
    const int afterDrag = r.engine->stageGainOrders();
    CHECK(afterDrag >= base + 2);
    f.mouseUp(mouseAt(f, f.yForDb(-9.0f), 2, true));
    f.mouseDoubleClick(mouseAt(f, yA, 2));
    CHECK(r.engine->stageGainOrders() == afterDrag); // ni 0 dB ni nada más
    CHECK(r.view(1).inputGainDb == Catch::Approx(-9.0f).margin(0.2));

    // (c) un triple toque no deja nada tragado: el siguiente gesto normal manda
    const float yT = f.yForDb(f.valueDb()); // el mando, donde está ahora
    f.mouseDown(mouseAt(f, yT, 1));
    f.mouseUp(mouseAt(f, yT, 1));
    f.mouseDown(mouseAt(f, yT, 2));
    f.mouseUp(mouseAt(f, yT, 2));
    f.mouseDoubleClick(mouseAt(f, yT, 2));
    CHECK(r.view(1).inputGainDb == 0.0f);
    const float yZero = f.yForDb(0.0f); // el mando está ahora en 0 dB
    f.mouseDown(mouseAt(f, yZero, 3));  // el tercero: igual que el segundo (0 dB al soltar)
    f.mouseUp(mouseAt(f, yZero, 3));
    const int afterTriple = r.engine->stageGainOrders();
    f.mouseDown(mouseAt(f, yZero, 1));
    CHECK(r.engine->stageGainOrders() == afterTriple); // WS-277: pulsar el mando no manda nada
    f.mouseDrag(mouseAt(f, f.yForDb(6.0f), 1, true));
    CHECK(r.engine->stageGainOrders() == afterTriple + 1);
    CHECK(r.view(1).inputGainDb == Catch::Approx(6.0f).margin(0.15));
    f.mouseDrag(mouseAt(f, f.yForDb(2.0f), 1, true));
    CHECK(r.view(1).inputGainDb == Catch::Approx(2.0f).margin(0.15));
    f.mouseUp(mouseAt(f, f.yForDb(2.0f), 1, true));
}

TEST_CASE_METHOD(JuceFixture, "ws214 widget: the faders without the hook keep their double tap (channel fader)",
                 "[ws214][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& f = s.channelColumn().fader();
    CHECK_FALSE(static_cast<bool>(f.onSecondPress)); // el fader del canal y el de la tira del Rack no cambian
    REQUIRE(r.engine->setTrimDb(ch(1), -6.0f) == CommandResult::Ok);
    f.mouseDoubleClick(mouseAt(f, f.yForDb(-6.0f), 2));
    CHECK(r.view(1).gainDb == 0.0f); // doble clic = 0 dB, como siempre
}

// ---- WS-229 (b): la ganancia de entrada llega a +12 dB
// ------------------------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws229b widget: the input fader sends minus 24 and plus 12 at its ends and its marks are 12 6 0 -6 -12 -18 -24",
    "[ws229][widget]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        Rig r(density);
        auto& s = r.open(1);
        auto& f = s.inputStrip().fader();
        INFO("densidad " << static_cast<int>(density));
        CHECK(f.minDb() == -24.0f);
        CHECK(f.maxDb() == 12.0f);
        // Los extremos del carril mandan -24 y +12 (nunca +24)
        f.setValueDb(f.dbForY(f.trackBounds().getY()), true);
        CHECK(r.view(1).inputGainDb == 12.0f);
        f.setValueDb(f.dbForY(static_cast<float>(f.trackBounds().getBottom())), true);
        CHECK(r.view(1).inputGainDb == -24.0f);
        f.setValueDb(24.0f, true); // lo que antes era el extremo: satura
        CHECK(r.view(1).inputGainDb == 12.0f);
        CHECK(f.valueText() == "+12,0 dB");
        // El 0 a dos tercios del recorrido, de abajo arriba
        const auto track = f.trackBounds();
        CHECK(f.yForDb(0.0f) == Catch::Approx(track.getBottom() - track.getHeight() * 2.0f / 3.0f).margin(0.01));
        // Rótulos de arriba abajo
        const auto marks = f.scaleMarks();
        const std::vector<float> expected{12.0f, 6.0f, 0.0f, -6.0f, -12.0f, -18.0f, -24.0f};
        REQUIRE(marks.size() == expected.size());
        for (std::size_t i = 0; i < marks.size(); ++i)
            CHECK(marks[i].db == expected[i]);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws229b widget: the typed value accepts +12 and rejects +13 and the old maximum",
                 "[ws229][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& strip = s.inputStrip();
    for (const char* bad : {"13", "24", "+12,5"})
    {
        strip.captionButton().onClick();
        strip.field().setText(bad, false);
        INFO(bad);
        CHECK_FALSE(strip.commitText());
        CHECK(strip.entryError());
        CHECK(strip.field().getTitle().contains("+12"));
        CHECK(r.view(1).inputGainDb == 0.0f);
        strip.cancelEdit();
    }
    strip.captionButton().onClick();
    strip.field().setText("12", false);
    CHECK(strip.commitText());
    CHECK(r.view(1).inputGainDb == 12.0f);
}

TEST_CASE_METHOD(JuceFixture, "ws229b widget: the double tap on the input fader still goes back to 0 dB at +12",
                 "[ws229][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& f = s.inputStrip().fader();
    REQUIRE(r.engine->setInputGainDb(ch(1), 12.0f) == CommandResult::Ok);
    const float y = f.yForDb(12.0f);
    f.mouseDown(mouseAt(f, y, 1));
    f.mouseUp(mouseAt(f, y, 1));
    f.mouseDown(mouseAt(f, y, 2));
    f.mouseUp(mouseAt(f, y, 2));
    CHECK(r.view(1).inputGainDb == 0.0f);
}
