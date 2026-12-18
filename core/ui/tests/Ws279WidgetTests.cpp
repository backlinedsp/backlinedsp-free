// WS-279: `ParamControl` (pantalla de plugin) con el mismo trato que los faders de WS-277 (`FaderGrip`). Sólo el mando
// agarra (zona invisible de al menos `ctl`): un clic o toque en la pista no cambia el valor ni manda órdenes, el
// arrastre es relativo y sin salto, el doble clic sobre el mando vuelve al valor por defecto (en la pista no hace
// nada), y la rueda (eje vertical) mueve un 1 % del recorrido por muesca (0,1 % con Mayús; un paso en un discreto) con
// la salvaguarda de no robar el desplazamiento del padre. También los casos heredados de WS-277: cambio de geometría,
// antecesor desplazado, segundo puntero, agarre perdido y puntero quieto; y la condición C4 (`FaderGrip::mouseExit`
// descarta el resto de una rueda suave). Todo con eventos sintéticos de JUCE, fuera de pantalla: ninguna entrada del
// sistema, ninguna ventana; el tiempo de la salvaguarda, con un reloj inyectado en `WheelLatch`. Nombres de TEST_CASE
// sólo ASCII; etiqueta [ws279].

#include "FaderTestAccess.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/WheelLatch.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using Catch::Approx;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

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

juce::MouseEvent eventAt(juce::Component& c, float x, float y, int clicks = 1, bool dragged = false,
                         juce::ModifierKeys mods = {})
{
    const auto source = juce::Desktop::getInstance().getMainMouseSource();
    const juce::Point<float> p(x, y);
    return juce::MouseEvent(source, p, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), p,
                            juce::Time::getCurrentTime(), clicks, dragged);
}

/// Un evento de rueda atendido por `target` y, después (como hace JUCE), anotado por el oyente global.
void wheel(juce::Component& target, float deltaY, bool smooth = false, bool inertial = false, bool reversed = false,
           bool shift = false, float deltaX = 0.0f)
{
    const auto mods = shift ? juce::ModifierKeys(juce::ModifierKeys::shiftModifier) : juce::ModifierKeys();
    const auto e = eventAt(target, static_cast<float>(target.getWidth()) * 0.5f,
                           static_cast<float>(target.getHeight()) * 0.5f, 0, false, mods);
    juce::MouseWheelDetails d;
    d.deltaX = deltaX;
    d.deltaY = deltaY;
    d.isReversed = reversed;
    d.isSmooth = smooth;
    d.isInertial = inertial;
    target.mouseWheelMove(e, d);
    WheelLatch::getInstance()->noteWheel();
}

int mainType()
{
    return static_cast<int>(juce::Desktop::getInstance().getMainMouseSource().getType());
}
int mainIndex()
{
    return juce::Desktop::getInstance().getMainMouseSource().getIndex();
}

enum class Kind
{
    Continuous,
    Stepped, ///< 5 valores (4 intervalos)
    Switch,  ///< interruptor
    ReadOnly
};

/// Un `ParamControl` suelto con sus órdenes contadas: `values` = `onValue`, `begins`/`ends` = `onGesture`.
struct Rig
{
    explicit Rig(Density d = Density::Normal, Kind kind = Kind::Continuous, ParamForm form = ParamForm::Row)
    {
        ParamRow row;
        row.displayName = "Umbral";
        row.param.name = "Umbral";
        row.param.value = 0.5f;
        row.param.defaultValue = 0.25f;
        if (kind == Kind::Stepped)
        {
            row.param.steps = 5;
            row.param.discrete = true;
            row.param.defaultValue = 0.0f;
        }
        else if (kind == Kind::Switch)
        {
            row.param.steps = 2;
            row.param.boolean = true;
            row.param.value = 1.0f;
            row.param.defaultValue = 1.0f;
        }
        else if (kind == Kind::ReadOnly)
            row.param.readOnly = true;
        c.setStyle(ThemeMode::Dark, d, TextScale::Normal);
        c.setForm(form);
        c.setBounds(0, 0, 600, c.preferredHeight());
        c.setRow(row);
        c.onValue = [this](ParamId, float v)
        {
            ++values;
            last = v;
        };
        c.onGesture = [this](ParamId, GesturePhase p)
        {
            if (p == GesturePhase::Begin)
                ++begins;
            else
                ++ends;
        };
    }
    [[nodiscard]] float value() const
    {
        return c.row().param.value;
    }
    /// Pone el valor como lo haría un eco del motor (`force`: también con un gesto abierto).
    void setValue(float v)
    {
        auto row = c.row();
        row.param.value = v;
        c.setRow(row, true);
    }
    [[nodiscard]] int orders() const
    {
        return values + begins + ends;
    }
    [[nodiscard]] float y() const
    {
        return static_cast<float>(c.sliderBounds().getCentreY());
    }
    [[nodiscard]] float ctl() const
    {
        return static_cast<float>(c.metrics().ctl);
    }
    [[nodiscard]] float centre() const
    {
        return c.thumbCentreX();
    }
    [[nodiscard]] juce::MouseEvent ev(float x, int clicks = 1, bool dragged = false)
    {
        return eventAt(c, x, y(), clicks, dragged);
    }
    void down(float x, int clicks = 1)
    {
        c.mouseDown(ev(x, clicks));
    }
    void drag(float x)
    {
        c.mouseDrag(ev(x, 1, true));
    }
    void up(float x, bool dragged = true)
    {
        c.mouseUp(ev(x, 1, dragged));
    }
    void enter()
    {
        c.mouseEnter(eventAt(c, 100.0f, 10.0f, 0));
    }
    void exit()
    {
        c.mouseExit(eventAt(c, 100.0f, 10.0f, 0));
    }
    ParamControl c;
    int values = 0;
    int begins = 0;
    int ends = 0;
    float last = -1.0f;
};

constexpr auto kDensities = {Density::Normal, Density::Touch};
} // namespace

// ---- CA-1: la pista no hace nada
// --------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws279 param: a press or tap on the track changes nothing and sends nothing",
                 "[ws279][widget]")
{
    for (const auto d : kDensities)
        for (const auto form : {ParamForm::Row, ParamForm::Card})
        {
            Rig r(d, Kind::Continuous, form);
            const float x0 = r.centre();
            const float half = r.ctl() * 0.5f;
            for (const float dx : {-(half + 30.0f), half + 30.0f, -(half + 60.0f), half + 60.0f})
            {
                r.down(x0 + dx);
                r.up(x0 + dx, false);
                r.down(x0 + dx, 2); // y un doble clic en la pista tampoco
                r.up(x0 + dx, false);
            }
            INFO(densityName(d));
            CHECK(r.value() == Approx(0.5f));
            CHECK(r.orders() == 0);
            CHECK_FALSE(r.c.gestureOpen());
            // Arrastrar desde la pista tampoco mueve nada (no hay agarre).
            r.down(x0 + half + 40.0f);
            r.drag(x0 + half + 90.0f);
            r.up(x0 + half + 90.0f);
            CHECK(r.value() == Approx(0.5f));
            CHECK(r.orders() == 0);
        }
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: a press on the name changes nothing and sends nothing", "[ws279][widget]")
{
    Rig r;
    const auto name = r.c.nameBounds();
    r.c.mouseDown(eventAt(r.c, static_cast<float>(name.getCentreX()), static_cast<float>(name.getCentreY())));
    r.c.mouseDown(eventAt(r.c, static_cast<float>(name.getCentreX()), static_cast<float>(name.getCentreY()), 2));
    r.c.mouseUp(eventAt(r.c, static_cast<float>(name.getCentreX()), static_cast<float>(name.getCentreY())));
    CHECK(r.value() == Approx(0.5f));
    CHECK(r.orders() == 0);
}

// ---- CA-2: el mando se arrastra sin salto
// -----------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws279 param: dragging the thumb moves without a jump and opens the gesture on move",
                 "[ws279][widget]")
{
    for (const auto d : kDensities)
    {
        Rig r(d);
        const float x0 = r.centre();
        r.down(x0 - 8.0f); // 8 px a un lado del centro del mando
        CHECK(r.value() == Approx(0.5f));
        CHECK(r.orders() == 0); // un toque sobre el mando no manda nada
        r.drag(x0 - 8.0f + 20.0f);
        CHECK(r.begins == 1);
        CHECK(r.value() == Approx(r.c.valueAtPos(x0 + 20.0f)).margin(1e-4));
        CHECK(r.c.gestureOpen());
        r.drag(x0 - 8.0f);
        CHECK(r.value() == Approx(0.5f).margin(1e-3));
        r.up(x0 - 8.0f);
        CHECK(r.value() == Approx(0.5f).margin(1e-3));
        CHECK(r.begins == 1);
        CHECK(r.ends == 1);
        CHECK_FALSE(r.c.gestureOpen());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: pressing and releasing the thumb without moving sends nothing",
                 "[ws279][widget]")
{
    Rig r;
    r.down(r.centre());
    r.up(r.centre(), false);
    CHECK(r.value() == Approx(0.5f));
    CHECK(r.orders() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: the grip zone is the thumb grown to ctl and nothing beyond",
                 "[ws279][widget]")
{
    for (const auto d : kDensities)
    {
        Rig r(d);
        const float x0 = r.centre();
        const float half = r.ctl() * 0.5f;
        // Dentro de la zona ampliada pero fuera del mando dibujado: agarra (sin cambiar el valor).
        r.down(x0 + half - 1.0f);
        CHECK(r.value() == Approx(0.5f));
        r.drag(x0 + half - 1.0f + 40.0f);
        CHECK(r.value() != Approx(0.5f).margin(0.01));
        r.up(x0 + half + 39.0f);
        r.setValue(0.5f);
        const int orders = r.orders();
        // Fuera: ni agarre ni valor.
        r.down(x0 + half + 2.0f);
        r.drag(x0 + half + 42.0f);
        r.up(x0 + half + 42.0f);
        CHECK(r.value() == Approx(0.5f));
        CHECK(r.orders() == orders);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: geometry changes and a scrolled ancestor do not move the value",
                 "[ws279][widget]")
{
    for (int how = 0; how < 4; ++how) // 0 tamaño, 1 posición, 2 posición y tamaño, 3 antecesor desplazado
        for (const auto d : kDensities)
        {
            juce::Viewport viewport;
            juce::Component content;
            content.setSize(1400, 400);
            Rig r(d);
            content.addAndMakeVisible(r.c);
            r.c.setTopLeftPosition(300, 100);
            viewport.setViewedComponent(&content, false);
            viewport.setScrollBarsShown(false, true);
            viewport.setBounds(0, 0, 700, 400);
            viewport.setViewPosition(200, 0);
            const float x0 = r.centre();
            r.down(x0 - 6.0f);
            r.drag(x0 + 14.0f);
            const float v1 = r.value();
            REQUIRE(v1 != Approx(0.5f).margin(0.005));
            const int ordersBefore = r.orders();
            const auto screenPoint = r.c.localPointToGlobal(juce::Point<float>(x0 + 14.0f, r.y()));
            const auto b = r.c.getBounds();
            if (how == 0)
                r.c.setSize(b.getWidth() - 40, b.getHeight());
            else if (how == 1)
                r.c.setTopLeftPosition(b.getX() + 55, b.getY() + 20);
            else if (how == 2)
                r.c.setBounds(b.getX() + 30, b.getY() + 10, b.getWidth() - 25, b.getHeight());
            else
                viewport.setViewPosition(260, 0); // el control no se entera: se mueve su antecesor
            const auto lp = r.c.getLocalPoint(nullptr, screenPoint);
            // Puntero quieto en pantalla: ni cambio de valor ni órdenes.
            r.c.mouseDrag(eventAt(r.c, lp.x, lp.y, 1, true));
            CHECK(r.value() == v1);
            CHECK(r.orders() == ordersBefore);
            // Un arrastre posterior sigue siendo relativo y sin salto: 15 px más allá en pantalla.
            const float expected = r.c.valueAtPos(r.centre() + 15.0f);
            r.c.mouseDrag(eventAt(r.c, lp.x + 15.0f, lp.y, 1, true));
            CHECK(r.value() == Approx(expected).margin(1e-3));
            r.c.mouseUp(eventAt(r.c, lp.x + 15.0f, lp.y, 1, true));
        }
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: a second pointer cannot steal or cut an open drag", "[ws279][widget]")
{
    Rig r;
    const int type = mainType();
    const int owner = mainIndex();
    auto& grip = FaderTestAccess::grip(r.c);
    CHECK(grip.acceptsPointer(type, owner));
    CHECK(grip.acceptsPointer(type, owner + 1)); // sin agarre, cualquiera
    const float x0 = r.centre();
    r.down(x0);
    CHECK(grip.acceptsPointer(type, owner));
    CHECK_FALSE(grip.acceptsPointer(type, owner + 1)); // otro índice
    CHECK_FALSE(grip.acceptsPointer(type + 1, owner)); // otro tipo con el mismo índice (ratón y dedo)
    r.drag(x0 + 20.0f);
    const float v1 = r.value();
    const int orders = r.orders();

    // Eventos de otro puntero con el dueño aún pulsado: no hacen nada.
    FaderTestAccess::isPointerPressed(r.c) = [](int, int) { return true; };
    FaderTestAccess::pointerIdOf(r.c) = [&](const juce::MouseEvent&) { return std::pair<int, int>(type + 1, owner); };
    r.down(x0 + 90.0f);
    r.drag(x0 + 100.0f);
    r.up(x0 + 100.0f);
    CHECK(r.value() == v1);
    CHECK(r.orders() == orders);
    CHECK(r.c.gestureOpen()); // y su soltar no cortó el gesto del dueño
    CHECK_FALSE(grip.acceptsPointer(type, owner + 1));
    FaderTestAccess::pointerIdOf(r.c) = {};
    r.up(x0 + 20.0f); // el dueño suelta
    CHECK(grip.acceptsPointer(type, owner + 1));
    CHECK_FALSE(r.c.gestureOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: a lost release never leaves it locked", "[ws279][widget]")
{
    Rig r;
    const int type = mainType();
    const int owner = mainIndex();
    auto& grip = FaderTestAccess::grip(r.c);
    const float x0 = r.centre();
    r.down(x0);
    r.drag(x0 + 10.0f);
    REQUIRE(r.c.gestureOpen());
    // El dueño deja de estar pulsado sin que llegue su `mouseUp`; llega otro puntero: se atiende con normalidad.
    FaderTestAccess::isPointerPressed(r.c) = [](int, int) { return false; };
    FaderTestAccess::pointerIdOf(r.c) = [&](const juce::MouseEvent&) { return std::pair<int, int>(type, owner + 1); };
    r.down(r.centre());
    CHECK_FALSE(r.c.gestureOpen());                // el gesto huérfano se cerró
    CHECK_FALSE(grip.acceptsPointer(type, owner)); // el agarre es ahora del puntero nuevo
    CHECK(grip.acceptsPointer(type, owner + 1));
    const float before = r.value();
    r.drag(r.centre() + 30.0f);
    CHECK(r.value() != Approx(before).margin(0.01));
    r.up(r.centre());
    CHECK(grip.acceptsPointer(type, owner)); // y al soltar queda libre
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: hiding or disabling it with an open drag closes the gesture",
                 "[ws279][widget]")
{
    for (int how = 0; how < 2; ++how)
    {
        Rig r;
        juce::Component parent;
        parent.setSize(700, 200);
        parent.addAndMakeVisible(r.c);
        const float x0 = r.centre();
        r.down(x0);
        r.drag(x0 + 30.0f);
        REQUIRE(r.c.gestureOpen());
        const float moved = r.value();
        if (how == 0)
            r.c.setVisible(false);
        else
            r.c.setEnabled(false);
        CHECK_FALSE(r.c.gestureOpen());
        CHECK(r.ends == 1);
        CHECK(FaderTestAccess::grip(r.c).acceptsPointer(mainType(), mainIndex() + 1));
        r.drag(x0 + 80.0f); // un arrastre sin pulsar no mueve nada
        CHECK(r.value() == Approx(moved));
        CHECK(r.ends == 1);
    }
}

// ---- CA-6: doble clic
// ---------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws279 param: a double click on the thumb restores the default and on the track does nothing",
                 "[ws279][widget]")
{
    for (const auto d : kDensities)
    {
        Rig r(d);
        const float x0 = r.centre();
        r.down(x0 + r.ctl() + 40.0f, 2); // en la pista
        r.up(x0 + r.ctl() + 40.0f, false);
        CHECK(r.value() == Approx(0.5f));
        CHECK(r.orders() == 0);
        r.down(x0, 2); // sobre el mando
        r.up(x0, false);
        CHECK(r.value() == Approx(0.25f));
        CHECK(r.last == Approx(0.25f));
        CHECK(r.begins == 1);
        CHECK(r.ends == 1);
        CHECK(r.values == 1);
        CHECK_FALSE(r.c.gestureOpen());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: a switch toggles by touching its thumb and the track does nothing",
                 "[ws279][widget]")
{
    for (const auto d : kDensities)
    {
        Rig r(d, Kind::Switch);
        REQUIRE(r.value() == Approx(1.0f));
        const float x0 = r.centre();  // el mando está a la derecha del todo
        r.down(x0 - r.ctl() - 60.0f); // en la pista, lejos del mando
        r.up(x0 - r.ctl() - 60.0f, false);
        CHECK(r.value() == Approx(1.0f));
        CHECK(r.orders() == 0);
        r.down(x0);
        CHECK(r.value() == Approx(0.0f));
        r.up(x0, false);
        CHECK(r.begins == 1);
        CHECK(r.ends == 1);
        CHECK(r.values == 1);
        CHECK_FALSE(r.c.gestureOpen());
        r.down(r.centre(), 2); // doble clic sobre el mando = valor por defecto (1)
        r.up(r.centre(), false);
        CHECK(r.value() == Approx(1.0f));
    }
}

// ---- CA-3 y CA-7: la rueda
// --------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws279 param: the wheel moves 1 percent per notch, up is more, shift is 0.1 percent",
                 "[ws279][widget]")
{
    FakeClock clock;
    Rig r;
    r.enter();
    clock.now += 300;
    wheel(r.c, 0.3f);
    CHECK(r.value() == Approx(0.51f).margin(1e-4));
    clock.now += 20;
    wheel(r.c, 5.0f); // la magnitud de la muesca no importa
    CHECK(r.value() == Approx(0.52f).margin(1e-4));
    clock.now += 20;
    wheel(r.c, 0.3f, false, false, false, true); // Mayús: el paso fino
    CHECK(r.value() == Approx(0.521f).margin(1e-4));
    clock.now += 20;
    wheel(r.c, 0.3f, false, false, true); // isReversed: al revés
    CHECK(r.value() == Approx(0.511f).margin(1e-4));
    clock.now += 20;
    wheel(r.c, -0.3f); // hacia abajo
    CHECK(r.value() == Approx(0.501f).margin(1e-4));
    clock.now += 20;
    const float before = r.value();
    wheel(r.c, 0.3f, false, true); // inercia: no mueve
    CHECK(r.value() == before);
    // Un solo gesto abierto mientras gira, y se cierra a los 300 ms sin rueda.
    CHECK(r.begins == 1);
    CHECK(r.ends == 0);
    CHECK(r.c.gestureOpen());
    clock.now += 400;
    FaderTestAccess::grip(r.c).pollWheel();
    CHECK(r.ends == 1);
    CHECK_FALSE(r.c.gestureOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: a smooth wheel accumulates and applies tenths of a percent",
                 "[ws279][widget]")
{
    FakeClock clock;
    Rig r;
    r.enter();
    clock.now += 300;
    for (int i = 0; i < 4; ++i)
        wheel(r.c, 0.05f, true); // 0,6 % cada uno: 2,4 % en total
    CHECK(r.value() == Approx(0.524f).margin(0.0015));
    for (int i = 0; i < 12; ++i)
        wheel(r.c, 0.004f, true); // 0,048 % cada uno: un gesto lento no se pierde al cuantizar
    CHECK(r.value() > 0.524f);
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: the value clamps at both ends with the wheel and sends nothing more",
                 "[ws279][widget]")
{
    FakeClock clock;
    Rig r;
    r.enter();
    clock.now += 300;
    r.setValue(0.995f);
    wheel(r.c, 0.2f); // +1 % desde 0,995: topa en 1
    CHECK(r.value() == Approx(1.0f));
    CHECK(r.values == 1);
    const int orders = r.orders();
    for (int i = 0; i < 3; ++i)
    {
        clock.now += 20;
        wheel(r.c, 0.2f);
    }
    CHECK(r.value() == Approx(1.0f));
    CHECK(r.orders() == orders); // en el tope no se repiten órdenes
    r.setValue(0.004f);
    clock.now += 1000; // el gesto de rueda anterior ya había caducado
    FaderTestAccess::grip(r.c).pollWheel();
    wheel(r.c, -0.2f);
    CHECK(r.value() == Approx(0.0f));
    clock.now += 20;
    const int orders2 = r.orders();
    wheel(r.c, -0.2f);
    CHECK(r.orders() == orders2);
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: on a stepped parameter the wheel moves one step per notch",
                 "[ws279][widget]")
{
    FakeClock clock;
    Rig r(Density::Normal, Kind::Stepped);
    r.setValue(0.5f);
    r.enter();
    clock.now += 300;
    wheel(r.c, 0.3f);
    CHECK(r.value() == Approx(0.75f));
    clock.now += 20;
    wheel(r.c, 9.0f, false, false, false, true); // Mayús no cambia el paso: sigue siendo uno
    CHECK(r.value() == Approx(1.0f));
    clock.now += 20;
    const int orders = r.orders();
    wheel(r.c, 0.3f); // en el tope
    CHECK(r.value() == Approx(1.0f));
    CHECK(r.orders() == orders);
    clock.now += 20;
    wheel(r.c, -0.3f);
    CHECK(r.value() == Approx(0.75f));
    clock.now += 20;
    wheel(r.c, 0.3f, false, true); // inercia
    CHECK(r.value() == Approx(0.75f));
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: the wheel on a switch toggles it one way or the other", "[ws279][widget]")
{
    FakeClock clock;
    Rig r(Density::Normal, Kind::Switch);
    r.enter();
    clock.now += 300;
    wheel(r.c, -0.3f);
    CHECK(r.value() == Approx(0.0f));
    clock.now += 20;
    wheel(r.c, 0.3f);
    CHECK(r.value() == Approx(1.0f));
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: scrolling the list over a control keeps scrolling the list",
                 "[ws279][widget]")
{
    FakeClock clock;
    juce::Viewport viewport;
    juce::Component content;
    content.setSize(620, 1200);
    Rig r;
    content.addAndMakeVisible(r.c);
    r.c.setBounds(0, 600, r.c.getWidth(), r.c.getHeight());
    viewport.setViewedComponent(&content, false);
    viewport.setScrollBarsShown(true, false);
    viewport.setBounds(0, 0, 636, 400);
    REQUIRE(viewport.getMaximumVisibleHeight() < content.getHeight());

    // Eventos cada 50 ms: el primero cae fuera del control (en el contenido) y los siguientes sobre él.
    wheel(content, -0.2f);
    clock.now += 50;
    r.enter();
    int y = viewport.getViewPositionY();
    for (int i = 0; i < 9; ++i) // 450 ms de desplazamiento continuo, más de 250 ms dentro del control
    {
        clock.now += 50;
        wheel(r.c, -0.2f);
        CHECK(r.value() == Approx(0.5f));
        CHECK(viewport.getViewPositionY() > y);
        y = viewport.getViewPositionY();
    }
    CHECK(r.orders() == 0);
    // Tras 400 ms sin rueda, con el puntero parado encima (más de 250 ms), el siguiente lo mueve y el padre ya no.
    clock.now += 400;
    wheel(r.c, 0.2f);
    CHECK(r.value() == Approx(0.51f).margin(1e-4));
    CHECK(viewport.getViewPositionY() == y);
    clock.now += 30; // y mientras sigue girando sobre él, sigue siendo suyo
    wheel(r.c, 0.2f);
    CHECK(r.value() == Approx(0.52f).margin(1e-4));
    CHECK(viewport.getViewPositionY() == y);
    // Sin los 250 ms dentro no se lo queda aunque no haya desplazamiento.
    r.exit();
    clock.now += 1000;
    r.enter();
    clock.now += 100;
    wheel(r.c, 0.2f);
    CHECK(r.value() == Approx(0.52f).margin(1e-4));
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: a horizontal-only wheel event goes to the parent", "[ws279][widget]")
{
    FakeClock clock;
    juce::Viewport viewport;
    juce::Component content;
    Rig r;
    content.setSize(1800, r.c.getHeight());
    content.addAndMakeVisible(r.c);
    r.c.setTopLeftPosition(900, 0);
    viewport.setViewedComponent(&content, false);
    viewport.setScrollBarsShown(false, true);
    viewport.setBounds(0, 0, 400, r.c.getHeight() + 16);
    r.enter();
    clock.now += 600; // puntero parado: la salvaguarda dejaría pasar un evento vertical
    wheel(r.c, 0.0f, false, false, false, false, -0.3f); // sólo horizontal
    CHECK(r.value() == Approx(0.5f));
    CHECK(r.orders() == 0);
    CHECK(viewport.getViewPositionX() > 0); // no se consume: sube al padre
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: a read-only meter passes the wheel to the parent and cannot be grabbed",
                 "[ws279][widget]")
{
    FakeClock clock;
    juce::Viewport viewport;
    juce::Component content;
    content.setSize(620, 1200);
    Rig r(Density::Normal, Kind::ReadOnly);
    content.addAndMakeVisible(r.c);
    r.c.setBounds(0, 600, r.c.getWidth(), r.c.getHeight());
    viewport.setViewedComponent(&content, false);
    viewport.setScrollBarsShown(true, false);
    viewport.setBounds(0, 0, 636, 400);
    r.enter();
    clock.now += 600;
    const int y = viewport.getViewPositionY();
    wheel(r.c, -0.2f);
    CHECK(viewport.getViewPositionY() > y);
    CHECK(r.value() == Approx(0.5f));
    r.down(r.centre());
    r.drag(r.centre() + 40.0f);
    r.up(r.centre() + 40.0f);
    CHECK(r.value() == Approx(0.5f));
    CHECK(r.orders() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: a wheel never moves the value while the thumb is held", "[ws279][widget]")
{
    FakeClock clock;
    Rig r;
    r.enter();
    clock.now += 300;
    r.down(r.centre());
    r.drag(r.centre() + 10.0f);
    const float v = r.value();
    wheel(r.c, 0.3f);
    CHECK(r.value() == v);
    r.up(r.centre());
}

// ---- C4 de WS-277 b: `FaderGrip::mouseExit`
// ---------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws279 grip: leaving the pointer discards the rest of a smooth wheel", "[ws279][widget]")
{
    FakeClock clock;
    Rig r;
    r.enter();
    clock.now += 300;
    wheel(r.c, 0.006f, true); // 0,072 %: aún sin una décima, queda en el acumulador
    CHECK(r.value() == Approx(0.5f));
    r.exit();
    clock.now += 10;
    r.enter();
    clock.now +=
        260; // más de 250 ms dentro y menos de 300 ms desde el último evento propio: sólo `mouseExit` lo limpia
    wheel(r.c, 0.006f, true);
    CHECK(r.value() == Approx(0.5f)); // sin el descarte serían 0,144 % y ya habría movido una décima
    CHECK(r.orders() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws279 grip: the rest of a smooth wheel also expires with time", "[ws279][widget]")
{
    FakeClock clock;
    Rig r;
    r.enter();
    clock.now += 300;
    wheel(r.c, 0.006f, true);
    clock.now += 400; // el gesto caducó (300 ms)
    wheel(r.c, 0.006f, true);
    CHECK(r.value() == Approx(0.5f));
    CHECK(r.orders() == 0);
}

// ---- QA H2 y H3: destruir con un gesto abierto, y el interruptor sin esperar al mouseUp
// ----------------------------------

TEST_CASE_METHOD(JuceFixture, "ws279 param: destroying it with an open drag or an open wheel emits End exactly once",
                 "[ws279][widget]")
{
    for (int how = 0; how < 2; ++how)
    {
        FakeClock clock;
        int begins = 0;
        int ends = 0;
        {
            auto r = std::make_unique<Rig>();
            r->c.onGesture = [&](ParamId, GesturePhase p) { (p == GesturePhase::Begin ? begins : ends)++; };
            if (how == 0)
            {
                r->down(r->centre());
                r->drag(r->centre() + 30.0f);
            }
            else
            {
                r->enter();
                clock.now += 300;
                wheel(r->c, 0.3f);
                REQUIRE(FaderTestAccess::grip(r->c).wheelOpen());
            }
            REQUIRE(begins == 1);
            REQUIRE(ends == 0);
        } // se destruye con el gesto abierto
        CHECK(begins == 1);
        CHECK(ends == 1);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws279 param: destroying it with no open gesture emits nothing", "[ws279][widget]")
{
    int calls = 0;
    {
        Rig r;
        r.c.onGesture = [&](ParamId, GesturePhase) { ++calls; };
        r.down(r.centre());
        r.up(r.centre(), false);
    }
    CHECK(calls == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws279 param: a switch closes its gesture on the press and a lost release leaves nothing open",
                 "[ws279][widget]")
{
    Rig r(Density::Normal, Kind::Switch);
    r.down(r.centre());
    CHECK(r.value() == Approx(0.0f));
    CHECK(r.begins == 1);
    CHECK(r.values == 1);
    CHECK(r.ends == 1); // sin esperar al mouseUp, que aquí se pierde
    CHECK_FALSE(r.c.gestureOpen());
}

// ---- demostración de uso real (WS-279, 08-funcionamiento): se ejecuta a mano con `[ws279demo]` y no cuenta como test
// ----

TEST_CASE_METHOD(JuceFixture, "ws279 demo: real event sequence on a ParamControl", "[.][ws279demo]")
{
    FakeClock clock;
    Rig r;
    const auto show = [&](const char* what)
    {
        std::printf("%-58s valor=%.4f  onValue=%d  begin=%d  end=%d  gestoAbierto=%d\n", what,
                    static_cast<double>(r.value()), r.values, r.begins, r.ends, r.c.gestureOpen() ? 1 : 0);
    };
    const float x0 = r.centre();
    std::printf("Parametro continuo, densidad Normal; mando en x=%.1f, zona de agarre = +-%.0f px, valor inicial 0.5\n",
                static_cast<double>(x0), static_cast<double>(r.ctl() * 0.5f));
    show("inicial");
    r.down(x0 + 100.0f);
    r.up(x0 + 100.0f, false);
    show("clic en la pista a +100 px");
    r.down(x0 - 100.0f, 2);
    r.up(x0 - 100.0f, false);
    show("doble clic en la pista a -100 px");
    r.down(x0 + 6.0f);
    show("pulsar el mando (+6 px del centro)");
    r.drag(x0 + 6.0f + 30.0f);
    show("arrastrar 30 px");
    r.drag(x0 + 6.0f);
    show("volver al punto de partida");
    r.up(x0 + 6.0f);
    show("soltar");
    r.enter();
    clock.now += 300;
    wheel(r.c, 0.3f);
    show("rueda arriba, 1 muesca (+1 %)");
    wheel(r.c, 0.3f, false, false, false, true);
    show("rueda arriba con Mayus (+0,1 %)");
    wheel(r.c, -0.3f);
    show("rueda abajo (-1 %)");
    clock.now += 400;
    FaderTestAccess::grip(r.c).pollWheel();
    show("300 ms sin rueda: el gesto de rueda se cierra");
    r.down(r.centre(), 2);
    r.up(r.centre(), false);
    show("doble clic sobre el mando: valor por defecto 0.25");
}
