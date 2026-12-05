// WS-277 (a): el fader grande (`BigFader`) sólo se agarra por el mando (un clic o toque en el carril no hace nada), se
// arrastra sin salto, el doble toque sólo vale sobre el mando y la rueda lo mueve (1 dB por muesca, 0,1 con Mayús) con
// la salvaguarda de no robar un desplazamiento del Rack. Todo con eventos sintéticos de JUCE sobre los componentes,
// fuera de pantalla: ninguna entrada del sistema, ninguna ventana, ningún dispositivo. El tiempo de la salvaguarda va
// con un reloj inyectado en `WheelLatch`, sin esperas reales. Nombres de TEST_CASE sólo ASCII; etiqueta [ws277].

#include "ChainTestSupport.h"
#include "FaderTestAccess.h"
#include "backlinedsp/ui/BigFader.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/WheelLatch.h"
#include "backlinedsp/ui/rack/FaderGestureLogic.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <memory>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;
using Catch::Approx;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

/// Reloj inyectado en WheelLatch; al salir lo devuelve al real y limpia el registro.
struct FakeClock
{
    FakeClock()
    {
        WheelLatch::setClockForTesting([this] { return now; });
        WheelLatch::getInstance()->resetForTesting();
    }
    ~FakeClock()
    {
        WheelLatch::setClockForTesting({});
        WheelLatch::getInstance()->resetForTesting();
    }
    std::int64_t now = 1000;
};

juce::MouseEvent mouseAt(juce::Component& c, float y, int clicks, bool dragged = false, float x = -1.0f,
                         juce::ModifierKeys mods = {})
{
    const auto source = juce::Desktop::getInstance().getMainMouseSource();
    const juce::Point<float> p(x < 0.0f ? static_cast<float>(c.getWidth()) * 0.5f : x, y);
    return juce::MouseEvent(source, p, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), p,
                            juce::Time::getCurrentTime(), clicks, dragged);
}

/// Un evento de rueda atendido por `target` y, después (como hace JUCE), anotado por el oyente global.
void wheel(juce::Component& target, float deltaY, bool smooth = false, bool inertial = false, bool reversed = false,
           bool shift = false)
{
    const auto mods = shift ? juce::ModifierKeys(juce::ModifierKeys::shiftModifier) : juce::ModifierKeys();
    const auto e = mouseAt(target, static_cast<float>(target.getHeight()) * 0.5f, 0, false, -1.0f, mods);
    juce::MouseWheelDetails d;
    d.deltaX = 0.0f;
    d.deltaY = deltaY;
    d.isReversed = reversed;
    d.isSmooth = smooth;
    d.isInertial = inertial;
    target.mouseWheelMove(e, d);
    WheelLatch::getInstance()->noteWheel();
}

struct FaderRig
{
    explicit FaderRig(Density d = Density::Normal, float startDb = -6.0f)
    {
        fader.setStyle(ThemeMode::Dark, d, TextScale::Normal);
        fader.setBounds(0, 0, 100, 320);
        fader.setValueDb(startDb);
        fader.onValueChanged = [this](float) { ++changes; };
        fader.onGesture = [this](bool begin) { begin ? ++begins : ++ends; };
    }
    float thumbY() const
    {
        return fader.yForDb(fader.valueDb());
    }
    BigFader fader;
    int changes = 0;
    int begins = 0;
    int ends = 0;
};

SessionModel session()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}};
    s.channels = {voz};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz")};
    s.nextId.ch = 2;
    s.nextId.pl = 3;
    return s;
}

struct Rig
{
    explicit Rig(Density d = Density::Normal)
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(true);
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
        rack->setSize(1366, d == Density::Touch ? 900 : 768);
    }
    PluginScreen& open()
    {
        rack->showPluginScreen(true, PluginId{1});
        REQUIRE(rack->pluginScreenVisible());
        return *rack->pluginScreen();
    }
    const ChannelView& view() const
    {
        for (const auto& c : engine->state().channels)
            if (c.id == ch(1))
                return c;
        FAIL("canal inexistente");
        return engine->state().channels.front();
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws277 fader: a press on the track outside the thumb changes nothing and sends nothing",
                 "[ws277][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d);
        auto& s = r.open();

        // Fader del canal (columna del canal / tira): el valor y las órdenes del motor no cambian.
        auto& f = s.channelColumn().fader();
        REQUIRE(r.engine->setTrimDb(ch(1), -6.0f) == CommandResult::Ok);
        int changes = 0;
        int gestures = 0;
        auto original = f.onValueChanged;
        f.onValueChanged = [&](float db)
        {
            ++changes;
            if (original)
                original(db);
        };
        auto originalGesture = f.onGesture;
        f.onGesture = [&](bool begin)
        {
            ++gestures;
            if (originalGesture)
                originalGesture(begin);
        };
        const float y = f.yForDb(-6.0f) + 60.0f;
        f.mouseDown(mouseAt(f, y, 1));
        f.mouseUp(mouseAt(f, y, 1));
        CHECK(f.valueDb() == Approx(-6.0f));
        CHECK(r.view().gainDb == Approx(-6.0f));
        CHECK(changes == 0);
        CHECK(gestures == 0);

        // Franja de entrada: ídem, y el motor no recibe ninguna orden de ganancia de entrada.
        auto& in = s.inputStrip().fader();
        REQUIRE(r.engine->setInputGainDb(ch(1), 4.0f) == CommandResult::Ok);
        const int base = r.engine->stageGainOrders();
        const float yIn = in.yForDb(4.0f) + 60.0f;
        in.mouseDown(mouseAt(in, yIn, 1));
        in.mouseUp(mouseAt(in, yIn, 1));
        CHECK(r.engine->stageGainOrders() == base);
        CHECK(r.view().inputGainDb == Approx(4.0f).margin(0.05));
        const float yAbove = in.yForDb(4.0f) - 60.0f;
        in.mouseDown(mouseAt(in, yAbove, 1));
        in.mouseUp(mouseAt(in, yAbove, 1));
        CHECK(r.engine->stageGainOrders() == base);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws277 fader: dragging the thumb moves without a jump", "[ws277][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        FaderRig r(d, -6.0f);
        const float y0 = r.thumbY();
        r.fader.mouseDown(mouseAt(r.fader, y0 - 10.0f, 1)); // 10 px por encima del centro del mando
        CHECK(r.fader.valueDb() == Approx(-6.0f));
        CHECK(r.changes == 0);
        CHECK(r.begins == 1);
        r.fader.mouseDrag(mouseAt(r.fader, y0 - 10.0f + 20.0f, 1, true)); // 20 px hacia abajo
        CHECK(r.changes >= 1);
        CHECK(r.fader.valueDb() == Approx(r.fader.dbForY(y0 + 20.0f)).margin(0.01));
        r.fader.mouseDrag(mouseAt(r.fader, y0 - 10.0f, 1, true)); // de vuelta: el valor de partida
        CHECK(r.fader.valueDb() == Approx(-6.0f).margin(0.01));
        r.fader.mouseUp(mouseAt(r.fader, y0 - 10.0f, 1, true));
        CHECK(r.ends == 1);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws277 fader: the grip zone is the thumb grown to ctl and nothing beyond",
                 "[ws277][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        FaderRig r(d, -6.0f);
        const float ctl = static_cast<float>(r.fader.metrics().ctl);
        const float y0 = r.thumbY();
        // Dentro de la zona ampliada pero fuera del mando dibujado: agarra (sin cambiar el valor).
        const float inside = y0 + ctl * 0.5f - 1.0f;
        r.fader.mouseDown(mouseAt(r.fader, inside, 1));
        CHECK(r.begins == 1);
        CHECK(r.fader.valueDb() == Approx(-6.0f));
        r.fader.mouseUp(mouseAt(r.fader, inside, 1));
        // Fuera: ni agarre ni gesto.
        const float outside = y0 + ctl * 0.5f + 2.0f;
        r.fader.mouseDown(mouseAt(r.fader, outside, 1));
        r.fader.mouseDrag(mouseAt(r.fader, outside + 30.0f, 1, true));
        r.fader.mouseUp(mouseAt(r.fader, outside + 30.0f, 1, true));
        CHECK(r.begins == 1);
        CHECK(r.changes == 0);
        CHECK(r.fader.valueDb() == Approx(-6.0f));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws277 fader: double click on the track does nothing and on the thumb goes to 0 dB",
                 "[ws277][widget]")
{
    // Fader sin gancho (canal y tira del Rack): el doble clic llega por `mouseDoubleClick`.
    {
        FaderRig r(Density::Normal, -6.0f);
        const float y0 = r.thumbY();
        r.fader.mouseDoubleClick(mouseAt(r.fader, y0 + 80.0f, 2));
        CHECK(r.fader.valueDb() == Approx(-6.0f));
        CHECK(r.changes == 0);
        r.fader.mouseDoubleClick(mouseAt(r.fader, y0 + 3.0f, 2));
        CHECK(r.fader.valueDb() == 0.0f);
    }
    // Columna del canal en la pantalla de plugin.
    {
        Rig rig;
        auto& f = rig.open().channelColumn().fader();
        REQUIRE(rig.engine->setTrimDb(ch(1), -6.0f) == CommandResult::Ok);
        f.mouseDoubleClick(mouseAt(f, f.yForDb(-6.0f) + 80.0f, 2));
        CHECK(rig.view().gainDb == Approx(-6.0f));
        f.mouseDoubleClick(mouseAt(f, f.yForDb(-6.0f), 2));
        CHECK(rig.view().gainDb == 0.0f);
    }
    // Franja de entrada (con `onSecondPress`): la segunda pulsación sólo vale sobre el mando.
    {
        Rig rig;
        auto& f = rig.open().inputStrip().fader();
        REQUIRE(rig.engine->setInputGainDb(ch(1), 4.0f) == CommandResult::Ok);
        int base = rig.engine->stageGainOrders();
        const float yTrack = f.yForDb(4.0f) + 80.0f;
        f.mouseDown(mouseAt(f, yTrack, 1));
        f.mouseUp(mouseAt(f, yTrack, 1));
        f.mouseDown(mouseAt(f, yTrack, 2));
        f.mouseUp(mouseAt(f, yTrack, 2));
        f.mouseDoubleClick(mouseAt(f, yTrack, 2));
        CHECK(rig.engine->stageGainOrders() == base);
        CHECK(rig.view().inputGainDb == Approx(4.0f).margin(0.05));
        const float yThumb = f.yForDb(4.0f);
        f.mouseDown(mouseAt(f, yThumb, 1));
        f.mouseUp(mouseAt(f, yThumb, 1));
        f.mouseDown(mouseAt(f, yThumb, 2));
        f.mouseUp(mouseAt(f, yThumb, 2));
        f.mouseDoubleClick(mouseAt(f, yThumb, 2));
        CHECK(rig.engine->stageGainOrders() == base + 1);
        CHECK(rig.view().inputGainDb == 0.0f);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws277 fader: the wheel moves 1 dB per notch and 0.1 dB with shift", "[ws277][widget]")
{
    FakeClock clock;
    FaderRig r(Density::Normal, -6.0f);
    r.fader.mouseEnter(mouseAt(r.fader, 100.0f, 0));
    clock.now += 300; // ya lleva más de 250 ms dentro
    wheel(r.fader, 0.3f);
    CHECK(r.fader.valueDb() == Approx(-5.0f));
    clock.now += 20;
    wheel(r.fader, 5.0f); // la magnitud de la muesca no importa
    CHECK(r.fader.valueDb() == Approx(-4.0f));
    clock.now += 20;
    wheel(r.fader, 0.3f, false, false, false, true); // Mayús
    CHECK(r.fader.valueDb() == Approx(-3.9f).margin(0.001));
    clock.now += 20;
    wheel(r.fader, 0.3f, false, false, true); // isReversed: al revés
    CHECK(r.fader.valueDb() == Approx(-4.9f).margin(0.001));
    clock.now += 20;
    wheel(r.fader, -0.3f); // hacia abajo
    CHECK(r.fader.valueDb() == Approx(-5.9f).margin(0.001));
    clock.now += 20;
    const float before = r.fader.valueDb();
    wheel(r.fader, 0.3f, false, true); // inercia: no mueve
    CHECK(r.fader.valueDb() == before);
    clock.now += 20;
    wheel(r.fader, 0.05f, true);
    wheel(r.fader, 0.05f, true);
    wheel(r.fader, 0.05f, true);
    wheel(r.fader, 0.05f, true);
    CHECK(r.fader.valueDb() == Approx(before + 2.4f).margin(0.001));
}

TEST_CASE_METHOD(JuceFixture, "ws277 wheel latch: scrolling the rack over a fader keeps scrolling the rack",
                 "[ws277][widget]")
{
    FakeClock clock;
    juce::Viewport viewport;
    juce::Component content;
    content.setSize(100, 1200);
    FaderRig r(Density::Normal, -6.0f);
    content.addAndMakeVisible(r.fader);
    r.fader.setBounds(0, 600, 100, 320);
    viewport.setViewedComponent(&content, false);
    viewport.setScrollBarsShown(true, false);
    viewport.setBounds(0, 0, 116, 400);
    REQUIRE(viewport.getMaximumVisibleHeight() < content.getHeight());

    // Eventos cada 50 ms: los primeros caen fuera del fader (en el contenido) y los siguientes sobre él.
    wheel(content, -0.2f);
    clock.now += 50;
    r.fader.mouseEnter(mouseAt(r.fader, 100.0f, 0));
    int y = viewport.getViewPositionY();
    for (int i = 0; i < 9; ++i) // 450 ms de desplazamiento continuo, más de 250 ms dentro del fader
    {
        clock.now += 50;
        wheel(r.fader, -0.2f);
        CHECK(r.fader.valueDb() == Approx(-6.0f));
        CHECK(viewport.getViewPositionY() > y);
        y = viewport.getViewPositionY();
    }
    CHECK(r.changes == 0);

    // Tras 400 ms sin rueda, con el puntero parado sobre el fader (más de 250 ms), el siguiente lo mueve.
    clock.now += 400;
    wheel(r.fader, 0.2f);
    CHECK(r.fader.valueDb() == Approx(-5.0f));
    CHECK(viewport.getViewPositionY() == y); // y el Rack ya no se desplaza
    clock.now += 30;                         // y mientras sigue girando sobre él, sigue siendo suyo
    wheel(r.fader, 0.2f);
    CHECK(r.fader.valueDb() == Approx(-4.0f));
    CHECK(viewport.getViewPositionY() == y);

    // Un fader nuevo sin el tiempo dentro (250 ms) tampoco se lo queda aunque no haya desplazamiento.
    r.fader.mouseExit(mouseAt(r.fader, 100.0f, 0));
    clock.now += 1000;
    r.fader.mouseEnter(mouseAt(r.fader, 100.0f, 0));
    clock.now += 100;
    wheel(r.fader, 0.2f);
    CHECK(r.fader.valueDb() == Approx(-4.0f));
}

TEST_CASE_METHOD(JuceFixture, "ws277 wheel: the wheel gesture opens and closes once", "[ws277][widget]")
{
    FakeClock clock;
    FaderRig r(Density::Normal, -6.0f);
    r.fader.mouseEnter(mouseAt(r.fader, 100.0f, 0));
    clock.now += 100; // aún sin los 250 ms: no se lo queda, ningún gesto
    wheel(r.fader, 0.2f);
    CHECK(r.begins == 0);
    CHECK(r.changes == 0);

    clock.now += 200; // 300 ms dentro; el evento anterior (ajeno al fader por no haberlo tomado) tiene 200 ms
    clock.now += 400; // reposo suficiente
    wheel(r.fader, 0.2f);
    CHECK(r.begins == 1);
    CHECK(r.changes == 1);
    clock.now += 50;
    wheel(r.fader, 0.2f);
    CHECK(r.begins == 1); // sigue el mismo gesto
    CHECK(r.changes == 2);
    clock.now += 250;
    r.fader.pollWheelGesture();
    CHECK(r.ends == 0); // aún no pasaron 300 ms desde la última rueda
    clock.now += 50;
    r.fader.pollWheelGesture();
    CHECK(r.ends == 1);
    r.fader.pollWheelGesture();
    CHECK(r.ends == 1);
    // Otra tanda abre otro gesto.
    clock.now += 500;
    wheel(r.fader, 0.2f);
    CHECK(r.begins == 2);
}

// ---- Ronda 2 (condiciones de QA) ------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws277 wheel: a horizontal-only wheel event does not move the fader", "[ws277][widget]")
{
    FakeClock clock;
    juce::Viewport viewport;
    juce::Component content;
    content.setSize(1200, 100);
    FaderRig r(Density::Normal, -6.0f);
    content.addAndMakeVisible(r.fader);
    r.fader.setBounds(600, 0, 100, 320);
    content.setSize(1200, 320);
    viewport.setViewedComponent(&content, false);
    viewport.setScrollBarsShown(false, true);
    viewport.setBounds(0, 0, 400, 336);
    r.fader.mouseEnter(mouseAt(r.fader, 100.0f, 0));
    clock.now += 600; // puntero parado: la salvaguarda dejaría pasar un evento vertical
    const auto e = mouseAt(r.fader, 100.0f, 0);
    juce::MouseWheelDetails d;
    d.deltaX = -0.3f; // negativo: el Viewport avanza hacia la derecha
    d.deltaY = 0.0f;
    r.fader.mouseWheelMove(e, d);
    WheelLatch::getInstance()->noteWheel();
    CHECK(r.fader.valueDb() == Approx(-6.0f));
    CHECK(r.changes == 0);
    CHECK(r.begins == 0);
    CHECK(viewport.getViewPositionX() > 0); // no se consume: sube al padre, como antes de la tarea
}

TEST_CASE_METHOD(JuceFixture, "ws277 fader: hiding, disabling or removing it with an open gesture closes the gesture",
                 "[ws277][widget]")
{
    // Un destructor no puede avisar con seguridad: el dueño (que guarda el fader como miembro) ya puede estar medio
    // destruido y su `onGesture` usaría miembros liberados. Se cierra mientras el dueño sigue vivo.
    for (int how = 0; how < 3; ++how)
    {
        FakeClock clock;
        juce::Component parent;
        parent.setSize(200, 400);
        FaderRig r(Density::Normal, -6.0f);
        parent.addAndMakeVisible(r.fader);
        r.fader.setBounds(0, 0, 100, 320);
        // gesto de rueda abierto
        r.fader.mouseEnter(mouseAt(r.fader, 100.0f, 0));
        clock.now += 300;
        wheel(r.fader, 0.2f);
        REQUIRE(r.begins == 1);
        REQUIRE(r.ends == 0);
        if (how == 0)
            r.fader.setVisible(false);
        else if (how == 1)
            r.fader.setEnabled(false);
        else
            parent.removeChildComponent(&r.fader);
        CHECK(r.ends == 1);
        r.fader.pollWheelGesture();
        CHECK(r.ends == 1); // y no se cierra dos veces
        parent.addAndMakeVisible(r.fader);
        r.fader.setEnabled(true);
        r.fader.setVisible(true);

        // gesto de arrastre abierto
        const int endsBefore = r.ends;
        r.fader.mouseDown(mouseAt(r.fader, r.thumbY(), 1));
        REQUIRE(r.begins == 2);
        if (how == 0)
            r.fader.setVisible(false);
        else if (how == 1)
            r.fader.setEnabled(false);
        else
            parent.removeChildComponent(&r.fader);
        CHECK(r.ends == endsBefore + 1);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws277 wheel: the value clamps at both ends", "[ws277][widget]")
{
    FakeClock clock;
    FaderRig r(Density::Normal, 5.5f);
    r.fader.mouseEnter(mouseAt(r.fader, 100.0f, 0));
    clock.now += 300;
    wheel(r.fader, 0.2f); // +1 dB desde 5,5: topa en +6
    CHECK(r.fader.valueDb() == Approx(6.0f));
    CHECK(r.changes == 1);
    for (int i = 0; i < 3; ++i)
    {
        clock.now += 20;
        wheel(r.fader, 0.2f);
    }
    CHECK(r.fader.valueDb() == Approx(6.0f));
    CHECK(r.changes == 1); // en el tope no se repiten órdenes
    CHECK(r.begins == 1);

    clock.now += 1000;
    r.fader.pollWheelGesture();
    CHECK(r.ends == 1);
    wheel(r.fader, 0.2f); // ya en el tope y con el gesto cerrado: consumido, sin abrir otro gesto
    CHECK(r.begins == 1);
    CHECK(r.changes == 1);
    clock.now += 1000;
    r.fader.setValueDb(-59.5f);
    r.changes = 0;
    clock.now += 20;
    wheel(r.fader, -0.2f); // −1 dB desde −59,5: topa en el mínimo
    CHECK(r.fader.valueDb() == Approx(r.fader.minDb()));
    CHECK(r.changes == 1);
    for (int i = 0; i < 3; ++i)
    {
        clock.now += 20;
        wheel(r.fader, -0.2f);
    }
    CHECK(r.fader.valueDb() == Approx(r.fader.minDb()));
    CHECK(r.changes == 1);
}

// ---- Ronda 3 (R2-C1: la geometría cambia a mitad de un arrastre) ---------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws277 fader: resizing it in the middle of a drag never jumps the value",
                 "[ws277][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        juce::Component parent;
        parent.setSize(400, 600);
        FaderRig r(d, -6.0f);
        parent.addAndMakeVisible(r.fader);
        r.fader.setBounds(0, 0, 100, 320);
        const float y0 = r.thumbY();
        r.fader.mouseDown(mouseAt(r.fader, y0 - 8.0f, 1));
        r.fader.mouseDrag(mouseAt(r.fader, y0 + 12.0f, 1, true));
        const float v1 = r.fader.valueDb();
        REQUIRE(v1 != Approx(-6.0f).margin(0.01));
        // El puntero queda quieto en pantalla; el fader cambia de alto y de posición.
        const auto screenPoint = r.fader.localPointToGlobal(juce::Point<float>(50.0f, y0 + 12.0f));
        const int heights[] = {240, 400};
        for (const int h : heights)
        {
            r.fader.setBounds(20, 30, 100, h);
            const float local = r.fader.getLocalPoint(nullptr, screenPoint).y;
            r.fader.mouseDrag(mouseAt(r.fader, local, 1, true));
            CHECK(r.fader.valueDb() == Approx(v1).margin(0.05));
        }
        // Un arrastre posterior sigue siendo relativo y sin salto: 15 px más abajo en pantalla.
        const float local = r.fader.getLocalPoint(nullptr, screenPoint).y;
        const float expected = r.fader.dbForY(r.fader.yForDb(r.fader.valueDb()) + 15.0f);
        r.fader.mouseDrag(mouseAt(r.fader, local + 15.0f, 1, true));
        CHECK(r.fader.valueDb() == Approx(expected).margin(0.05));
        r.fader.mouseUp(mouseAt(r.fader, local + 15.0f, 1, true));
        CHECK(r.ends == 1);
    }
}

// ---- Ronda 4 (R3-C1, R3-C2: el agarre se ancla al puntero en pantalla) ---------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws277 fader: moving it without resizing in the middle of a drag never jumps the value",
                 "[ws277][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        juce::Component parent;
        parent.setSize(400, 600);
        FaderRig r(d, -6.0f);
        parent.addAndMakeVisible(r.fader);
        r.fader.setBounds(0, 0, 100, 320);
        const float y0 = r.thumbY();
        r.fader.mouseDown(mouseAt(r.fader, y0 - 8.0f, 1));
        r.fader.mouseDrag(mouseAt(r.fader, y0 + 12.0f, 1, true));
        const float v1 = r.fader.valueDb();
        REQUIRE(v1 != Approx(-6.0f).margin(0.01));
        const auto screenPoint = r.fader.localPointToGlobal(juce::Point<float>(50.0f, y0 + 12.0f));
        r.fader.setBounds(20, 45, 100, 320); // sólo la posición: JUCE llama a `moved()` y no a `resized()`
        float local = r.fader.getLocalPoint(nullptr, screenPoint).y;
        r.fader.mouseDrag(mouseAt(r.fader, local, 1, true));
        CHECK(r.fader.valueDb() == Approx(v1).margin(0.05));
        const float expected = r.fader.dbForY(r.fader.yForDb(r.fader.valueDb()) + 15.0f);
        r.fader.mouseDrag(mouseAt(r.fader, local + 15.0f, 1, true));
        CHECK(r.fader.valueDb() == Approx(expected).margin(0.05));
        r.fader.mouseUp(mouseAt(r.fader, local + 15.0f, 1, true));
        CHECK(r.ends == 1);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws277 fader: scrolling an ancestor in the middle of a drag never jumps the value",
                 "[ws277][widget]")
{
    juce::Viewport viewport;
    juce::Component content;
    content.setSize(100, 1200);
    FaderRig r(Density::Normal, -6.0f);
    content.addAndMakeVisible(r.fader);
    r.fader.setBounds(0, 100, 100, 320);
    viewport.setViewedComponent(&content, false);
    viewport.setScrollBarsShown(true, false);
    viewport.setBounds(0, 0, 116, 500);
    const float y0 = r.thumbY();
    r.fader.mouseDown(mouseAt(r.fader, y0 - 8.0f, 1));
    r.fader.mouseDrag(mouseAt(r.fader, y0 + 12.0f, 1, true));
    const float v1 = r.fader.valueDb();
    REQUIRE(v1 != Approx(-6.0f).margin(0.01));
    const auto screenPoint = r.fader.localPointToGlobal(juce::Point<float>(50.0f, y0 + 12.0f));
    viewport.setViewPosition(0, 60); // el fader no se entera: se mueve su antecesor
    REQUIRE(r.fader.getLocalPoint(nullptr, screenPoint).y != Approx(y0 + 12.0f));
    const float local = r.fader.getLocalPoint(nullptr, screenPoint).y;
    r.fader.mouseDrag(mouseAt(r.fader, local, 1, true));
    CHECK(r.fader.valueDb() == Approx(v1).margin(0.05));
    const float expected = r.fader.dbForY(r.fader.yForDb(r.fader.valueDb()) + 15.0f);
    r.fader.mouseDrag(mouseAt(r.fader, local + 15.0f, 1, true));
    CHECK(r.fader.valueDb() == Approx(expected).margin(0.05));
    r.fader.mouseUp(mouseAt(r.fader, local + 15.0f, 1, true));
}

TEST_CASE_METHOD(JuceFixture, "ws277 fader: a geometry change during a pending second press never jumps the value",
                 "[ws277][widget]")
{
    juce::Component parent;
    parent.setSize(400, 600);
    FaderRig r(Density::Normal, -6.0f);
    parent.addAndMakeVisible(r.fader);
    r.fader.setBounds(0, 0, 100, 320);
    int secondPresses = 0;
    r.fader.onSecondPress = [&] { ++secondPresses; };
    const float y0 = r.thumbY();
    r.fader.mouseDown(mouseAt(r.fader, y0 - 6.0f, 2)); // segunda pulsación sobre el mando: pendiente
    const auto screenPoint = r.fader.localPointToGlobal(juce::Point<float>(50.0f, y0 - 6.0f));
    r.fader.setBounds(20, 30, 100, 240); // posición y tamaño, con el puntero quieto
    const auto lp = r.fader.getLocalPoint(nullptr, screenPoint);
    const float local = lp.y;
    r.fader.mouseDrag(mouseAt(r.fader, local, 2, true, lp.x)); // quieto: no supera el umbral, sigue pendiente
    CHECK(r.fader.valueDb() == Approx(-6.0f));
    CHECK(r.begins == 0);
    // Se mueve de verdad 15 px: pasa a arrastre normal, relativo y sin salto.
    const float expected = r.fader.dbForY(r.fader.yForDb(-6.0f) + 15.0f);
    r.fader.mouseDrag(mouseAt(r.fader, local + 15.0f, 2, true, lp.x));
    CHECK(r.fader.valueDb() == Approx(expected).margin(0.05));
    r.fader.mouseUp(mouseAt(r.fader, local + 15.0f, 2, true, lp.x));
    CHECK(secondPresses == 0);
    CHECK(r.ends == 1);

    // Y soltada sin mover, tras el cambio de geometría, sigue valiendo 0 dB (una orden).
    r.fader.setValueDb(-6.0f);
    const float y1 = r.thumbY();
    r.fader.mouseDown(mouseAt(r.fader, y1, 2));
    r.fader.setBounds(0, 0, 100, 320);
    r.fader.mouseUp(mouseAt(r.fader, r.thumbY(), 2));
    CHECK(secondPresses == 1);
}

// ---- Ronda 5 (R4-C1 orden espuria, R4-C2 segundo puntero) ----------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws277 fader: a still pointer after a geometry change sends nothing", "[ws277][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        juce::Component parent;
        parent.setSize(400, 600);
        FaderRig r(d, -6.0f);
        parent.addAndMakeVisible(r.fader);
        r.fader.setBounds(0, 0, 100, 320);
        const float y0 = r.thumbY();
        r.fader.mouseDown(mouseAt(r.fader, y0 - 8.0f, 1));
        r.fader.mouseDrag(mouseAt(r.fader, y0 + 12.0f, 1, true));
        const float v1 = r.fader.valueDb();
        const auto screenPoint = r.fader.localPointToGlobal(juce::Point<float>(50.0f, y0 + 12.0f));
        const int changesBefore = r.changes;
        const juce::Rectangle<int> boxes[] = {
            {20, 30, 100, 240}, {0, 10, 100, 400}, {5, 0, 100, 333}, {0, 0, 100, 320}};
        for (const auto& b : boxes)
        {
            r.fader.setBounds(b);
            const auto lp = r.fader.getLocalPoint(nullptr, screenPoint);
            r.fader.mouseDrag(mouseAt(r.fader, lp.y, 1, true, lp.x));
            CHECK(r.fader.valueDb() == v1); // exactamente igual, no sólo aproximado
            CHECK(r.changes == changesBefore);
        }
        r.fader.mouseUp(mouseAt(r.fader, y0, 1, true));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws277 fader: a second pointer cannot steal or cut an open drag", "[ws277][widget]")
{
    FaderRig r(Density::Normal, -6.0f);
    const auto main = juce::Desktop::getInstance().getMainMouseSource();
    const int type = static_cast<int>(main.getType());
    const int owner = main.getIndex();
    CHECK(r.fader.acceptsPointer(type, owner));
    CHECK(r.fader.acceptsPointer(type, owner + 1)); // sin agarre, cualquiera
    const float y0 = r.thumbY();
    r.fader.mouseDown(mouseAt(r.fader, y0, 1)); // lo abre el puntero principal
    CHECK(r.fader.acceptsPointer(type, owner));
    CHECK_FALSE(r.fader.acceptsPointer(type, owner + 1)); // otro índice: ignorado
    CHECK_FALSE(r.fader.acceptsPointer(type + 1, owner)); // otro tipo con el mismo índice (ratón y dedo): ignorado
    CHECK(r.begins == 1);
    r.fader.mouseDrag(mouseAt(r.fader, y0 + 20.0f, 1, true));
    const float v1 = r.fader.valueDb();

    // Eventos reales de otro puntero (costura `pointerIdOf`), con el dueño aún pulsado: no hacen nada.
    FaderTestAccess::isPointerPressed(r.fader) = [](int, int) { return true; };
    bool other = true;
    FaderTestAccess::pointerIdOf(r.fader) = [&](const juce::MouseEvent&)
    { return std::pair<int, int>(other ? type + 1 : type, owner); };
    r.fader.mouseDown(mouseAt(r.fader, y0 + 80.0f, 1));
    r.fader.mouseDrag(mouseAt(r.fader, y0 + 90.0f, 1, true));
    r.fader.mouseUp(mouseAt(r.fader, y0 + 90.0f, 1, true));
    CHECK(r.fader.valueDb() == v1);
    CHECK(r.begins == 1);
    CHECK(r.ends == 0); // no cortó el arrastre
    other = false;
    FaderTestAccess::pointerIdOf(r.fader) = nullptr;
    r.fader.mouseUp(mouseAt(r.fader, y0 + 20.0f, 1, true));
    CHECK(r.ends == 1);
    CHECK(r.fader.valueDb() == v1);
    CHECK(r.fader.acceptsPointer(type, owner + 1)); // al soltar el dueño, se libera
    // Lo mismo con la segunda pulsación pendiente.
    r.fader.onSecondPress = [] {};
    r.fader.mouseDown(mouseAt(r.fader, r.thumbY(), 2));
    CHECK_FALSE(r.fader.acceptsPointer(type, owner + 1));
    r.fader.mouseUp(mouseAt(r.fader, r.thumbY(), 2));
    CHECK(r.fader.acceptsPointer(type, owner + 1));
}

TEST_CASE_METHOD(JuceFixture, "ws277 fader: a double click from another pointer does not reset an open drag",
                 "[ws277][widget]")
{
    FaderRig r(Density::Normal, -6.0f);
    const auto main = juce::Desktop::getInstance().getMainMouseSource();
    const int type = static_cast<int>(main.getType());
    const int owner = main.getIndex();
    const float y0 = r.thumbY();
    r.fader.mouseDown(mouseAt(r.fader, y0, 1));
    r.fader.mouseDrag(mouseAt(r.fader, y0 + 20.0f, 1, true));
    const float v1 = r.fader.valueDb();
    const int changes = r.changes;
    FaderTestAccess::isPointerPressed(r.fader) = [](int, int) { return true; }; // el dueño sigue pulsado
    FaderTestAccess::pointerIdOf(r.fader) = [&](const juce::MouseEvent&)
    { return std::pair<int, int>(type, owner + 1); };
    r.fader.mouseDoubleClick(mouseAt(r.fader, r.thumbY(), 2));
    CHECK(r.fader.valueDb() == v1); // ni 0 dB
    CHECK(r.changes == changes);    // ni órdenes
    FaderTestAccess::pointerIdOf(r.fader) = nullptr;
    r.fader.mouseUp(mouseAt(r.fader, y0 + 20.0f, 1, true));
    CHECK(r.ends == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws277 fader: a lost release never leaves the fader locked", "[ws277][widget]")
{
    FaderRig r(Density::Normal, -6.0f);
    const auto main = juce::Desktop::getInstance().getMainMouseSource();
    const int type = static_cast<int>(main.getType());
    const int owner = main.getIndex();
    const float y0 = r.thumbY();
    r.fader.mouseDown(mouseAt(r.fader, y0, 1));
    REQUIRE(r.begins == 1);
    // El dueño deja de estar pulsado sin que llegue su `mouseUp`; llega otro puntero.
    FaderTestAccess::isPointerPressed(r.fader) = [](int, int) { return false; };
    FaderTestAccess::pointerIdOf(r.fader) = [&](const juce::MouseEvent&)
    { return std::pair<int, int>(type, owner + 1); };
    r.fader.mouseDown(mouseAt(r.fader, y0, 1));
    CHECK(r.ends == 1);   // el gesto del dueño se cerró, una sola vez
    CHECK(r.begins == 2); // y el evento nuevo se atendió con normalidad (abre su propio agarre)
    r.fader.mouseDrag(mouseAt(r.fader, y0 + 20.0f, 1, true));
    CHECK(r.fader.valueDb() != Approx(-6.0f).margin(0.01));
    r.fader.mouseUp(mouseAt(r.fader, y0 + 20.0f, 1, true));
    CHECK(r.ends == 2);
    // Con la segunda pulsación pendiente perdida también se libera (sin `onGesture`: no se había abierto).
    FaderTestAccess::pointerIdOf(r.fader) = nullptr;
    int seconds = 0;
    r.fader.onSecondPress = [&] { ++seconds; };
    r.fader.mouseDown(mouseAt(r.fader, r.thumbY(), 2));
    FaderTestAccess::pointerIdOf(r.fader) = [&](const juce::MouseEvent&)
    { return std::pair<int, int>(type, owner + 1); };
    r.fader.mouseDown(mouseAt(r.fader, r.thumbY(), 1));
    CHECK(seconds == 0);
    CHECK(r.ends == 2); // la pendiente no había abierto gesto: no hay `onGesture(false)` que cerrar
    r.fader.mouseUp(mouseAt(r.fader, r.thumbY(), 1));
    CHECK(r.ends == 3);
}
