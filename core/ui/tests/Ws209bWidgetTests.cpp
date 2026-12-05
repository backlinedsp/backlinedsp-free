// WS-209 (b): columna derecha del canal en la pantalla de plugin (niveles de entrada y salida, fader y mute), sobre el
// Rack completo con MockEngine (widgets JUCE sin ventana: nada en el escritorio, ninguna entrada simulada, ningún
// dispositivo). Cubre la medida y la colocación (el hueco pierde exactamente `right + gap`; sin solapes a tres tamaños
// de texto, dos densidades y tres anchos), que el fader y el mute son los del canal (Rack, Cadena y pantalla comparten
// valor), los medidores (entrada = entradas físicas, salida = después del fader, un bus enseña la entrada atenuada,
// sólo con la pantalla visible), SHOW y la ayuda. Nombres de TEST_CASE sólo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChannelColumn.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"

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
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768, bool animate = false) : density(d)
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = animate;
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
    ChannelColumn* column(std::uint32_t channel) const
    {
        const auto& chs = engine->state().channels;
        for (int i = 0; i < static_cast<int>(chs.size()); ++i)
            if (chs[static_cast<std::size_t>(i)].id == ch(channel))
                return rack->column(i);
        return nullptr;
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
} // namespace

// ---- b-CA1: medida y colocación ------------------------------------------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws209b widget: the column measures 2*ctl+gap, fills the body and the hole loses right+gap on its side",
    "[ws209][ws209b][widget][audit]")
{
    ScaleGuard guard;
    for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
        for (const auto d : {Density::Normal, Density::Touch})
            for (const int width : {1024, 1366, 1920})
            {
                setCurrentTextScale(scale);
                Rig r(d, width, width == 1920 ? 1080 : (d == Density::Touch ? 900 : 768));
                auto& s = r.open(1);
                const auto lm = layoutFor(d, scale);
                const auto m = metricsFor(d);
                const auto sides =
                    panelSideWidths(lm.ctl, lm.gap, false, 0, 0, panelEdgeGap(d == Density::Touch, lm.gap));
                INFO("texto " << static_cast<int>(scale) << " densidad " << static_cast<int>(d) << " ancho " << width);
                const auto col = s.channelColumnBounds();
                const auto body = s.bodyBounds();
                REQUIRE(s.channelColumn().isVisible());
                CHECK(col.getWidth() == sides.right);
                CHECK(col.getHeight() == body.getHeight());
                CHECK(col.getY() == body.getY());
                CHECK(col.getRight() == s.getWidth() - m.margin);
                CHECK(body.getX() ==
                      m.margin + sides.expanded + sides.gap);      // la cadena (WS-209 c), desplegada, a la izquierda
                CHECK(body.getRight() + sides.edge == col.getX()); // WS-219 (c): 24 px en Táctil
                CHECK(body.getWidth() ==
                      s.getWidth() - 2 * m.margin - sides.right - sides.edge - sides.expanded - sides.gap);
                CHECK(disjoint(col, body));
                CHECK(disjoint(col, s.headerBounds()));
                CHECK(col.getY() >= s.headerBounds().getBottom());
                CHECK(s.getLocalBounds().contains(col));
                // la colocación que se manda al motor es la del hueco ya estrechado
                const auto sent = s.editorPlacement();
                CHECK(sent.width == body.getWidth());
                CHECK(sent.height == body.getHeight());

                // las piezas de la columna: dentro de ella, sin pisarse y con objetivo táctil
                auto& c = s.channelColumn();
                const auto local = c.getLocalBounds();
                CHECK(c.getBounds() == col);
                for (juce::Component* part :
                     std::initializer_list<juce::Component*>{&c.inMeter(), &c.fader(), &c.outMeter(), &c.muteToggle()})
                {
                    CHECK(local.contains(part->getBounds()));
                    CHECK(part->getHeight() > 0);
                }
                CHECK(disjoint(c.inMeter().getBounds(), c.fader().getBounds()));
                CHECK(disjoint(c.fader().getBounds(), c.outMeter().getBounds()));
                CHECK(disjoint(c.inMeter().getBounds(), c.outMeter().getBounds()));
                CHECK(disjoint(c.fader().getBounds(), c.muteToggle().getBounds()));
                CHECK(disjoint(c.inMeter().getBounds(), c.muteToggle().getBounds()));
                CHECK(disjoint(c.outMeter().getBounds(), c.muteToggle().getBounds()));
                CHECK(c.inMeter().getWidth() == lm.meterWidth / 2);
                CHECK(c.outMeter().getWidth() == lm.meterWidth / 2);
                CHECK(c.fader().getWidth() >= lm.ctl);
                CHECK(c.fader().getHeight() >= lm.faderMin);
                CHECK(c.muteToggle().getWidth() >= lm.ctl);
                CHECK(c.muteToggle().getHeight() >= lm.ctl);
            }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws209b widget: the column and the hole are the same on a plugin with a natural size editor",
                 "[ws209][ws209b][widget]")
{
    Rig r;
    r.engine->setHasEditor(pl(1), true);
    r.engine->setEditorNaturalSize(pl(1), 800, 536);
    auto& s = r.open(1);
    const auto m = metricsFor(Density::Normal);
    // 1366 x 768: antes del cambio el hueco medía el ancho de la pantalla menos 2 márgenes; ahora, 104 px menos
    CHECK(s.bodyBounds().getWidth() == s.getWidth() - 2 * m.margin - 96 - 8 - 220 - 8);
    CHECK(s.bodyBounds().getRight() + 8 == s.channelColumnBounds().getX());
    CHECK(s.channelColumn().isVisible());
}

// ---- b-CA2: el mismo valor que el Rack y la Cadena
// ---------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws209b widget: the column fader and mute are the ones of the channel, in Rack and Chain",
                 "[ws209][ws209b][widget][channel]")
{
    Rig r;
    auto& s = r.open(1); // canal 1 «Voz»
    auto& c = s.channelColumn();
    REQUIRE(c.channel() == ch(1));
    CHECK(c.fader().valueDb() == r.view(1).gainDb);
    CHECK(c.muteToggle().isActive() == r.view(1).mute);

    // Mover el fader de la columna cambia el canal (una orden) y se ve igual en la tira del Rack y en la Cadena
    c.fader().setValueDb(-6.0f, true);
    CHECK(r.view(1).gainDb == -6.0f);
    CHECK(c.fader().valueDb() == -6.0f);
    CHECK(r.column(1)->fader().valueDb() == -6.0f);
    r.rack->showMode(Mode::Chain);
    r.rack->chainView()->setChannel(ch(1));
    CHECK(r.rack->chainView()->column().faderSlider().valueDb() == -6.0f);

    // M de la columna = mute del canal
    r.open(1);
    auto& c2 = r.rack->pluginScreen()->channelColumn();
    REQUIRE_FALSE(r.view(1).mute);
    c2.muteToggle().toggle();
    CHECK(r.view(1).mute);
    CHECK(r.column(1)->muteToggle().isActive());
    c2.muteToggle().toggle();
    CHECK_FALSE(r.view(1).mute);
    CHECK_FALSE(r.column(1)->muteToggle().isActive());

    // Y al revés: lo que se mueve en la tira del Rack llega a la columna de la pantalla
    r.column(1)->fader().setValueDb(-12.0f, true);
    CHECK(r.view(1).gainDb == -12.0f);
    CHECK(c2.fader().valueDb() == -12.0f);
    r.column(1)->muteToggle().toggle();
    CHECK(c2.muteToggle().isActive());
}

TEST_CASE_METHOD(JuceFixture, "ws209b widget: the channel selector of the row changes the channel of the column",
                 "[ws209][ws209b][widget][channel]")
{
    Rig r;
    auto& s = r.open(1);
    REQUIRE(s.channelColumn().channel() == ch(1));
    r.engine->setTrimDb(ch(2), -3.0f);
    REQUIRE(s.switchToChannel(ch(2)));
    CHECK(s.plugin() == pl(3));
    CHECK(s.channelColumn().channel() == ch(2));
    CHECK(s.channelColumn().fader().valueDb() == -3.0f);
    CHECK_FALSE(s.channelColumn().isBus());
    // WS-226: un canal vacío también se abre (estado vacío): la columna sigue al canal elegido
    CHECK(s.switchToChannel(ch(4)));
    CHECK(s.emptyMode());
    CHECK(s.channelColumn().channel() == ch(4));
    REQUIRE(s.switchToChannel(ch(2)));
    CHECK(s.channelColumn().channel() == ch(2));
    // ◀ ▶ cruzan de canal: la columna sigue al plugin
    REQUIRE(s.goNext());
    CHECK(s.plugin() == pl(4));
    CHECK(s.channelColumn().channel() == ch(3));
    CHECK(s.channelColumn().isBus());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws209b widget: the column also shows with the generic list, the sheet and a floating marker",
                 "[ws209][ws209b][widget][channel]")
{
    Rig r;
    r.engine->setHasEditor(pl(1), true);
    auto& s = r.open(2); // sin editor propio: lista genérica de respaldo
    REQUIRE(s.showsFallback());
    CHECK(s.channelColumn().isVisible());
    CHECK(s.channelColumn().channel() == ch(1));
    CHECK(s.bodyBounds().getRight() + 8 == s.channelColumnBounds().getX());
    // hoja «Parámetros» sobre un plugin con editor
    s.showPlugin(pl(1));
    s.openParamsSheet();
    CHECK(s.paramsSheetOpen());
    CHECK(s.channelColumn().isVisible());
    CHECK(s.channelColumn().channel() == ch(1));
    s.closeParamsSheet();
    CHECK(s.channelColumn().isVisible());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws209b widget: the column stays with the floating window marker (simulated, no real window)",
                 "[ws209][ws209b][widget][channel]")
{
    Rig r;
    r.engine->setHasEditor(pl(1), true);
    r.engine->setEditorNaturalSize(pl(1), 800, 536);
    auto& s = r.open(1);
    s.floatEditor(false); // sin pedir el primer plano; la ventana es la del motor simulado
    REQUIRE(s.floatingNow());
    CHECK_FALSE(s.editorBodyActive()); // el hueco enseña el marcador «Traer al hueco»
    CHECK(s.channelColumn().isVisible());
    CHECK(s.channelColumn().channel() == ch(1));
    CHECK(s.bodyBounds().getRight() + 8 == s.channelColumnBounds().getX());
    s.channelColumn().fader().setValueDb(-4.0f, true);
    CHECK(r.view(1).gainDb == -4.0f);
    s.dockFloating();
    r.rack->floatingEditors().closeAll();
}

TEST_CASE_METHOD(JuceFixture, "ws209b widget: without a valid plugin the column is hidden and the hole keeps its width",
                 "[ws209][ws209b][widget]")
{
    auto engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
    PluginScreen v(*engine);
    v.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    v.setSize(1280, 760);
    int closed = 0;
    v.onClose = [&] { ++closed; };
    v.showPlugin(pl(99)); // no existe
    CHECK(closed >= 1);
    CHECK_FALSE(v.channelColumn().isVisible());
    CHECK(v.channelColumnBounds().isEmpty());
    CHECK(v.bodyBounds().getWidth() == 1280 - 2 * metricsFor(Density::Normal).margin);
}

// ---- b-CA3: medidores
// ---------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws209b widget: input meter = physical inputs, output meter = after the fader; a bus dims its input",
                 "[ws209][ws209b][widget][meters]")
{
    Rig r;
    auto& s = r.open(1);
    r.engine->update(2.0);
    const auto levels = r.engine->meters(ch(1));
    s.updateMeters();
    auto& c = s.channelColumn();
    CHECK(c.inMeter().levels().peakDb == levels.in.peakDb);
    CHECK(c.inMeter().levels().rmsDb == levels.in.rmsDb);
    CHECK(c.outMeter().levels().peakDb == levels.out.peakDb);
    CHECK(c.outMeter().levels().rmsDb == levels.out.rmsDb);
    CHECK(c.inMeter().getAlpha() == 1.0f);
    CHECK(levels.out.peakDb > kMinDb);

    // el fader baja la salida, no la entrada (la salida es después del fader)
    c.fader().setValueDb(-20.0f, true);
    r.engine->update(2.5);
    s.updateMeters();
    const auto after = r.engine->meters(ch(1));
    CHECK(c.outMeter().levels().peakDb == after.out.peakDb);
    CHECK(c.inMeter().levels().peakDb == after.in.peakDb);
    CHECK(after.out.peakDb < after.in.peakDb);

    // un bus no tiene entrada física: el medidor de entrada no se mueve y va atenuado
    REQUIRE(s.goNext()); // pl2
    REQUIRE(s.goNext()); // pl3 (canal 2)
    REQUIRE(s.goNext()); // pl4 (canal 3, el bus)
    REQUIRE(s.channelColumn().channel() == ch(3));
    r.engine->update(3.0);
    s.updateMeters();
    CHECK(c.isBus());
    CHECK(c.inMeter().levels().peakDb == kMinDb);
    CHECK(c.inMeter().getAlpha() < 1.0f);
    CHECK(c.outMeter().levels().peakDb == r.engine->meters(ch(3)).out.peakDb);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws209b widget: the meters are only fed with the screen visible and hold the peak and clip",
                 "[ws209][ws209b][widget][meters]")
{
    Rig r;
    auto& s = r.open(1);
    auto& c = s.channelColumn();
    r.engine->update(2.0);
    s.updateMeters();
    const auto fed = c.outMeter().levels();
    REQUIRE(r.rack->closeLayer());
    REQUIRE_FALSE(s.isVisible());
    r.engine->update(4.0);
    s.updateMeters(); // oculta: no alimenta
    CHECK(c.outMeter().levels().peakDb == fed.peakDb);
    CHECK(c.outMeter().levels().rmsDb == fed.rmsDb);
}

TEST_CASE_METHOD(JuceFixture, "ws209b widget: the peak and the clip are held after the level drops",
                 "[ws209][ws209b][widget][meters]")
{
    Rig r;
    auto& c = r.open(1).channelColumn();
    REQUIRE(c.outMeter().holdDb() == kMinDb);
    ChannelMeters hot;
    hot.in = {0.0f, -3.0f};
    hot.out = {3.0f, -3.0f};
    c.setMeters(hot);
    CHECK(c.outMeter().holdDb() == 3.0f);
    CHECK(c.inMeter().holdDb() == 0.0f);
    CHECK(c.outMeter().clip());
    CHECK(c.inMeter().clip());
    ChannelMeters quiet;
    quiet.in = {-30.0f, -40.0f};
    quiet.out = {-30.0f, -40.0f};
    c.setMeters(quiet); // al instante: la retención (1,5 s) y el clip (2 s) siguen
    CHECK(c.outMeter().holdDb() == 3.0f);
    CHECK(c.inMeter().holdDb() == 0.0f);
    CHECK(c.outMeter().clip());
    CHECK(c.outMeter().levels().peakDb == -30.0f); // el nivel vivo sí baja
}

TEST_CASE_METHOD(JuceFixture, "ws209b widget: the Rack timer feeds the meters only while the screen is visible",
                 "[ws209][ws209b][widget][meters]")
{
    Rig r(Density::Normal, 1366, 768, true);
    auto& c = r.open(1).channelColumn();
    const auto pump = [](int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil(ms); };
    pump(250);
    const int whileVisible = c.feedCount();
    CHECK(whileVisible > 0);
    REQUIRE(r.rack->closeLayer());
    const int atClose = c.feedCount();
    pump(250);
    CHECK(c.feedCount() == atClose); // oculta: el temporizador no la alimenta
    r.open(1);
    pump(250);
    CHECK(c.feedCount() > atClose);
}

// ---- b-CA4: SHOW, objetivos y ayuda
// -----------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws209b widget: with SHOW the fader and the mute of the column stay alive",
                 "[ws209][ws209b][widget][show]")
{
    Rig r;
    auto& s = r.open(1);
    r.engine->setShowMode(true);
    REQUIRE(r.engine->state().showMode);
    auto& c = s.channelColumn();
    CHECK(c.fader().isEnabled());
    CHECK(c.muteToggle().isEnabled());
    c.fader().setValueDb(-9.0f, true);
    CHECK(r.view(1).gainDb == -9.0f);
    c.muteToggle().toggle();
    CHECK(r.view(1).mute);
    CHECK(c.muteToggle().isActive());
    // sólo nivel y mute: nada del routing, de los plugins ni de los envíos cambió
    auto before = r.view(1);
    c.fader().setValueDb(-2.0f, true);
    c.muteToggle().toggle();
    const auto& after = r.view(1);
    CHECK(after.gainDb == -2.0f);
    CHECK_FALSE(after.mute);
    CHECK(after.in == before.in);
    CHECK(after.out == before.out);
    CHECK(after.slots == before.slots);
    CHECK(after.sends == before.sends);
    CHECK(after.outBus == before.outBus);
    CHECK(r.engine->editorCalls().empty());
}

TEST_CASE_METHOD(JuceFixture, "ws209b widget: every control of the column has a touch target and help up to 320 chars",
                 "[ws209][ws209b][widget][help]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, 1366, d == Density::Touch ? 900 : 768);
        auto& s = r.open(1);
        auto& c = s.channelColumn();
        const auto lm = layoutFor(d, currentTextScale());
        CHECK(c.fader().isInteractive());
        CHECK(c.muteToggle().isInteractive());
        CHECK(c.fader().getWidth() >= lm.ctl);
        CHECK(c.muteToggle().getHeight() >= lm.ctl);
        CHECK(c.muteToggle().getWidth() >= lm.ctl);
        CHECK_FALSE(c.inMeter().isInteractive()); // los medidores no reciben toques
        for (const auto* component : std::initializer_list<const juce::Component*>{&c, &c.inMeter(), &c.outMeter(),
                                                                                   &c.fader(), &c.muteToggle()})
        {
            INFO("densidad " << static_cast<int>(d));
            CHECK(help::textFor(component).isNotEmpty());
            CHECK(help::textFor(component).length() <= 320);
        }
        CHECK(help::idOf(c.fader()) == "panel.channel-fader");
        CHECK(help::idOf(c.muteToggle()) == "panel.channel-mute");
        CHECK(help::idOf(c.inMeter()) == "panel.channel-meters");
        CHECK(help::idOf(c.outMeter()) == "panel.channel-meters");
        CHECK(help::idOf(c) == "panel.channel-column");
        // nombres accesibles con el canal
        CHECK(c.fader().getTitle().contains("Voz"));
        CHECK(c.muteToggle().getTitle().contains("Voz"));
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws209b widget: the input meter stays in this column unless the motor publishes the gains",
                 "[ws209][ws209b][widget]")
{
    Rig r;
    auto& s = r.open(1);
    auto& c = s.channelColumn();
    CHECK(c.inputMeterShown()); // el motor simulado por defecto no publica las ganancias (WS-214: sin franja)
    CHECK(c.inMeter().isVisible());
    CHECK_FALSE(c.plan().meterIn.empty());
    c.setInputMeterShown(false);
    CHECK_FALSE(c.inMeter().isVisible());
    CHECK(c.plan().meterIn.empty());
    c.setInputMeterShown(true);
    CHECK(c.inMeter().isVisible());
}
