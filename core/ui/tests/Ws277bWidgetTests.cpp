// WS-277 (b): `LevelSlider` (Cadena: envíos, canal y entrada) y `ListenLevelBar` (nivel de la escucha) con el mismo
// mecanismo de agarre y rueda que `BigFader` (`FaderGrip`). Sólo el mando agarra (el carril no hace nada ni manda
// órdenes), el arrastre es relativo y sin salto, la rueda (eje vertical, arriba = más nivel) lleva la salvaguarda de no
// robar el desplazamiento, el gesto se cierra al ocultarse, desactivarse o salir del padre, y un cambio de tamaño, de
// posición o el desplazamiento de un antecesor a mitad de arrastre no mueve el valor (un puntero quieto no emite nada).
// El agarre pertenece al puntero que lo abrió (tipo e índice) y nunca deja el control bloqueado. Todo con eventos
// sintéticos de JUCE, fuera de pantalla: ninguna entrada del sistema, ninguna ventana, ningún dispositivo; el tiempo de
// la salvaguarda, con un reloj inyectado en `WheelLatch`. Cada escenario se escribe una vez y se ejecuta sobre los dos
// componentes (`ws277 level slider: …` y `ws277 listen bar: …`). Nombres de TEST_CASE sólo ASCII; etiqueta [ws277].

#include "ChainTestSupport.h"
#include "FaderTestAccess.h"
#include "SliderTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/ListenLevelBar.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/WheelLatch.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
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

/// Adaptador de `LevelSlider`: horizontal, de −60 a +6 dB, arranca en −20 dB.
struct LevelRig
{
    static constexpr float kStart = -20.0f;
    explicit LevelRig(Density d = Density::Normal)
    {
        s.setStyle(ThemeMode::Dark, d, TextScale::Normal);
        s.setBounds(0, 0, 300, s.metrics().ctl);
        s.setValueDb(kStart);
        s.onChange = [this](float) { ++changes; };
        s.onRelease = [this](float) { ++releases; };
    }
    juce::Component& comp()
    {
        return s;
    }
    LevelSlider& ctrl()
    {
        return s;
    }
    [[nodiscard]] float value() const
    {
        return s.valueDb();
    }
    void setValue(float db)
    {
        s.setValueDb(db);
    }
    [[nodiscard]] float posFor(float db) const
    {
        return s.xForDb(db);
    }
    [[nodiscard]] float centre() const
    {
        return s.xForDb(s.valueDb());
    }
    /// Valor que corresponde a una posición del puntero (tras cuantizar, si el control cuantiza).
    [[nodiscard]] float valueAt(float x) const
    {
        return s.dbForX(x);
    }
    [[nodiscard]] float ctl() const
    {
        return static_cast<float>(s.metrics().ctl);
    }
    [[nodiscard]] float height() const
    {
        return static_cast<float>(s.getHeight());
    }
    [[nodiscard]] float minDb() const
    {
        return s.minDb();
    }
    [[nodiscard]] float maxDb() const
    {
        return s.maxDb();
    }
    [[nodiscard]] float fine() const
    {
        return 0.1f;
    }
    [[nodiscard]] float tol() const
    {
        return 0.02f;
    }
    void down(const juce::MouseEvent& e)
    {
        s.mouseDown(e);
    }
    void drag(const juce::MouseEvent& e)
    {
        s.mouseDrag(e);
    }
    void up(const juce::MouseEvent& e)
    {
        s.mouseUp(e);
    }
    void enter()
    {
        s.mouseEnter(eventAt(s, 100.0f, 10.0f, 0));
    }
    void exit()
    {
        s.mouseExit(eventAt(s, 100.0f, 10.0f, 0));
    }
    [[nodiscard]] bool acceptsPointer(int type, int index) const
    {
        return s.acceptsPointer(type, index);
    }
    [[nodiscard]] juce::MouseEvent ev(float x, int clicks = 1, bool dragged = false)
    {
        return eventAt(s, x, height() * 0.5f, clicks, dragged);
    }
    LevelSlider s;
    int changes = 0;
    int releases = 0;
};

/// Adaptador de `ListenLevelBar`: horizontal, de −40 a +6 dB (cuantizado a 0,5), arranca en −10 dB.
struct ListenRig
{
    static constexpr float kStart = -10.0f;
    explicit ListenRig(Density d = Density::Normal)
    {
        b.setStyle(Theme(ThemeMode::Dark), d);
        b.setBounds(0, 0, 420, b.idealHeight());
        b.setValueDb(kStart);
        b.onValueChanged = [this](float) { ++changes; };
    }
    juce::Component& comp()
    {
        return b;
    }
    ListenLevelBar& ctrl()
    {
        return b;
    }
    [[nodiscard]] float value() const
    {
        return b.valueDb();
    }
    void setValue(float db)
    {
        b.setValueDb(db);
    }
    [[nodiscard]] float posFor(float db) const
    {
        const auto t = b.trackArea();
        return static_cast<float>(t.getX()) + ListenLevelBar::fractionOf(db) * static_cast<float>(t.getWidth());
    }
    [[nodiscard]] float centre() const
    {
        return posFor(b.valueDb());
    }
    [[nodiscard]] float valueAt(float x) const
    {
        const auto t = b.trackArea();
        const float db = ListenLevelBar::dbOf((x - static_cast<float>(t.getX())) / static_cast<float>(t.getWidth()));
        return std::round(db / ListenLevelBar::kStepDb) * ListenLevelBar::kStepDb;
    }
    [[nodiscard]] float ctl() const
    {
        return static_cast<float>(metricsFor(b.density()).controlHeight);
    }
    [[nodiscard]] float height() const
    {
        return static_cast<float>(metricsFor(b.density()).controlHeight);
    }
    [[nodiscard]] float minDb() const
    {
        return ListenLevelBar::kMinLevelDb;
    }
    [[nodiscard]] float maxDb() const
    {
        return ListenLevelBar::kMaxLevelDb;
    }
    [[nodiscard]] float fine() const
    {
        return ListenLevelBar::kStepDb;
    }
    [[nodiscard]] float tol() const
    {
        return 0.26f; // cuantiza a 0,5 dB
    }
    void down(const juce::MouseEvent& e)
    {
        b.mouseDown(e);
    }
    void drag(const juce::MouseEvent& e)
    {
        b.mouseDrag(e);
    }
    void up(const juce::MouseEvent& e)
    {
        b.mouseUp(e);
    }
    void enter()
    {
        b.mouseEnter(eventAt(b, 100.0f, 10.0f, 0));
    }
    void exit()
    {
        b.mouseExit(eventAt(b, 100.0f, 10.0f, 0));
    }
    [[nodiscard]] bool acceptsPointer(int type, int index) const
    {
        return b.acceptsPointer(type, index);
    }
    [[nodiscard]] juce::MouseEvent ev(float x, int clicks = 1, bool dragged = false)
    {
        return eventAt(b, x, height() * 0.5f, clicks, dragged);
    }
    ListenLevelBar b;
    int changes = 0;
    int releases = 0; // la barra no tiene `onRelease`: siempre 0
};

int mainType()
{
    return static_cast<int>(juce::Desktop::getInstance().getMainMouseSource().getType());
}
int mainIndex()
{
    return juce::Desktop::getInstance().getMainMouseSource().getIndex();
}

// ---- escenarios, uno por tema, sobre cualquiera de los dos componentes ----------------------------------------------

template <class Rig> void scenarioTrackPress()
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d);
        const float x0 = r.centre();
        for (const float dx : {-90.0f, 90.0f})
        {
            r.down(r.ev(x0 + dx));
            r.up(r.ev(x0 + dx));
            r.down(r.ev(x0 + dx, 2)); // y un doble toque en el carril tampoco
            r.up(r.ev(x0 + dx, 2));
        }
        CHECK(r.value() == Approx(Rig::kStart));
        CHECK(r.changes == 0);
        CHECK(r.releases == 0);
    }
}

template <class Rig> void scenarioDragNoJump()
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d);
        const float x0 = r.centre();
        r.down(r.ev(x0 - 8.0f)); // 8 px a un lado del centro del mando
        CHECK(r.value() == Approx(Rig::kStart));
        CHECK(r.changes == 0);
        r.drag(r.ev(x0 - 8.0f + 20.0f, 1, true)); // 20 px más allá
        CHECK(r.changes >= 1);
        CHECK(r.value() == Approx(r.valueAt(x0 + 20.0f)).margin(r.tol()));
        r.drag(r.ev(x0 - 8.0f, 1, true)); // de vuelta: el valor de partida
        CHECK(r.value() == Approx(Rig::kStart).margin(r.tol()));
        r.up(r.ev(x0 - 8.0f, 1, true));
        CHECK(r.value() == Approx(Rig::kStart).margin(r.tol()));
    }
}

template <class Rig> void scenarioGripZone()
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d);
        const float x0 = r.centre();
        const float half = r.ctl() * 0.5f;
        // Dentro de la zona ampliada pero fuera del mando dibujado: agarra (sin cambiar el valor).
        r.down(r.ev(x0 + half - 1.0f));
        CHECK(r.value() == Approx(Rig::kStart));
        r.drag(r.ev(x0 + half - 1.0f + 40.0f, 1, true));
        CHECK(r.value() != Approx(Rig::kStart).margin(r.tol()));
        r.up(r.ev(x0 + half + 39.0f, 1, true));
        r.setValue(Rig::kStart);
        const int changes = r.changes;
        // Fuera: ni agarre ni valor.
        r.down(r.ev(x0 + half + 2.0f));
        r.drag(r.ev(x0 + half + 42.0f, 1, true));
        r.up(r.ev(x0 + half + 42.0f, 1, true));
        CHECK(r.value() == Approx(Rig::kStart));
        CHECK(r.changes == changes);
    }
}

template <class Rig> void scenarioWheelStep()
{
    FakeClock clock;
    Rig r;
    r.enter();
    clock.now += 300;
    wheel(r.comp(), 0.3f);
    CHECK(r.value() == Approx(Rig::kStart + 1.0f)); // rueda arriba = más nivel
    clock.now += 20;
    wheel(r.comp(), 5.0f); // la magnitud de la muesca no importa
    CHECK(r.value() == Approx(Rig::kStart + 2.0f));
    clock.now += 20;
    wheel(r.comp(), 0.3f, false, false, false, true); // Mayús: el paso fino
    CHECK(r.value() == Approx(Rig::kStart + 2.0f + r.fine()).margin(0.001));
    clock.now += 20;
    wheel(r.comp(), 0.3f, false, false, true); // isReversed: al revés
    CHECK(r.value() == Approx(Rig::kStart + 2.0f + r.fine() - 1.0f).margin(0.001));
    clock.now += 20;
    wheel(r.comp(), -0.3f); // hacia abajo
    CHECK(r.value() == Approx(Rig::kStart + 2.0f + r.fine() - 2.0f).margin(0.001));
    clock.now += 20;
    const float before = r.value();
    wheel(r.comp(), 0.3f, false, true); // inercia: no mueve
    CHECK(r.value() == before);
    // Rueda suave (panel táctil): 12 dB por unidad, acumulado; un gesto lento no se pierde al cuantizar.
    clock.now += 20;
    r.setValue(Rig::kStart);
    for (int i = 0; i < 4; ++i)
        wheel(r.comp(), 0.05f, true);
    CHECK(r.value() == Approx(Rig::kStart + 2.4f).margin(r.fine() < 0.2f ? 0.001f : 0.5f));
    r.setValue(Rig::kStart);
    for (int i = 0; i < 12; ++i)
        wheel(r.comp(), 0.004f, true); // 0,048 dB cada uno: 0,576 dB en total
    CHECK(r.value() > Rig::kStart);
}

template <class Rig> void scenarioWheelLimits()
{
    FakeClock clock;
    Rig r;
    r.enter();
    clock.now += 300;
    r.setValue(r.maxDb() - 0.5f);
    r.changes = 0;
    wheel(r.comp(), 0.2f); // +1 dB desde max − 0,5: topa en el máximo
    CHECK(r.value() == Approx(r.maxDb()));
    CHECK(r.changes == 1);
    for (int i = 0; i < 3; ++i)
    {
        clock.now += 20;
        wheel(r.comp(), 0.2f);
    }
    CHECK(r.value() == Approx(r.maxDb()));
    CHECK(r.changes == 1); // en el tope no se repiten órdenes
    r.setValue(r.minDb() + 0.5f);
    r.changes = 0;
    clock.now += 20;
    wheel(r.comp(), -0.2f);
    CHECK(r.value() == Approx(r.minDb()));
    CHECK(r.changes == 1);
    for (int i = 0; i < 3; ++i)
    {
        clock.now += 20;
        wheel(r.comp(), -0.2f);
    }
    CHECK(r.value() == Approx(r.minDb()));
    CHECK(r.changes == 1);
}

template <class Rig> void scenarioWheelGuard()
{
    FakeClock clock;
    juce::Viewport viewport;
    juce::Component content;
    content.setSize(420, 1200);
    Rig r;
    content.addAndMakeVisible(r.comp());
    r.comp().setBounds(0, 600, r.comp().getWidth(), r.comp().getHeight());
    viewport.setViewedComponent(&content, false);
    viewport.setScrollBarsShown(true, false);
    viewport.setBounds(0, 0, 436, 400);
    REQUIRE(viewport.getMaximumVisibleHeight() < content.getHeight());

    // Eventos cada 50 ms: el primero cae fuera del control (en el contenido) y los siguientes sobre él.
    wheel(content, -0.2f);
    clock.now += 50;
    r.enter();
    int y = viewport.getViewPositionY();
    for (int i = 0; i < 9; ++i) // 450 ms de desplazamiento continuo, más de 250 ms dentro del control
    {
        clock.now += 50;
        wheel(r.comp(), -0.2f);
        CHECK(r.value() == Approx(Rig::kStart));
        CHECK(viewport.getViewPositionY() > y);
        y = viewport.getViewPositionY();
    }
    CHECK(r.changes == 0);
    // Tras 400 ms sin rueda, con el puntero parado encima (más de 250 ms), el siguiente lo mueve y el padre ya no.
    clock.now += 400;
    wheel(r.comp(), 0.2f);
    CHECK(r.value() == Approx(Rig::kStart + 1.0f));
    CHECK(viewport.getViewPositionY() == y);
    clock.now += 30; // y mientras sigue girando sobre él, sigue siendo suyo
    wheel(r.comp(), 0.2f);
    CHECK(r.value() == Approx(Rig::kStart + 2.0f));
    CHECK(viewport.getViewPositionY() == y);
    // Sin los 250 ms dentro no se lo queda aunque no haya desplazamiento.
    r.exit();
    clock.now += 1000;
    r.enter();
    clock.now += 100;
    wheel(r.comp(), 0.2f);
    CHECK(r.value() == Approx(Rig::kStart + 2.0f));
}

template <class Rig> void scenarioHorizontalWheel()
{
    FakeClock clock;
    juce::Viewport viewport;
    juce::Component content;
    Rig r;
    content.setSize(1400, r.comp().getHeight());
    content.addAndMakeVisible(r.comp());
    r.comp().setTopLeftPosition(600, 0);
    viewport.setViewedComponent(&content, false);
    viewport.setScrollBarsShown(false, true);
    viewport.setBounds(0, 0, 400, r.comp().getHeight() + 16);
    r.enter();
    clock.now += 600; // puntero parado: la salvaguarda dejaría pasar un evento vertical
    wheel(r.comp(), 0.0f, false, false, false, false, -0.3f); // sólo horizontal
    CHECK(r.value() == Approx(Rig::kStart));
    CHECK(r.changes == 0);
    CHECK(viewport.getViewPositionX() > 0); // no se consume: sube al padre
}

template <class Rig> void scenarioClosesGesture(bool expectRelease)
{
    for (int how = 0; how < 3; ++how)
    {
        Rig r;
        juce::Component parent;
        parent.setSize(500, 200);
        parent.addAndMakeVisible(r.comp());
        const float x0 = r.centre();
        r.down(r.ev(x0));
        r.drag(r.ev(x0 + 30.0f, 1, true));
        REQUIRE(r.value() != Approx(Rig::kStart).margin(r.tol()));
        const float moved = r.value();
        if (how == 0)
            r.comp().setVisible(false);
        else if (how == 1)
            r.comp().setEnabled(false);
        else
            parent.removeChildComponent(&r.comp());
        // El gesto se cerró: el control queda libre para cualquier puntero y un arrastre sin pulsar no mueve nada.
        CHECK(r.acceptsPointer(mainType(), mainIndex() + 1));
        if (expectRelease)
            CHECK(r.releases == 1); // se cierra como un «soltar» (una sola vez)
        r.drag(r.ev(x0 + 80.0f, 1, true));
        CHECK(r.value() == Approx(moved));
        if (expectRelease)
            CHECK(r.releases == 1);
    }
}

template <class Rig> void scenarioGeometry()
{
    for (int how = 0; how < 4; ++how) // 0 tamaño, 1 posición, 2 posición y tamaño, 3 antecesor desplazado
    {
        for (const auto d : {Density::Normal, Density::Touch})
        {
            juce::Viewport viewport;
            juce::Component content;
            content.setSize(1400, 400);
            Rig r(d);
            content.addAndMakeVisible(r.comp());
            r.comp().setTopLeftPosition(300, 100);
            viewport.setViewedComponent(&content, false);
            viewport.setScrollBarsShown(false, true);
            viewport.setBounds(0, 0, 700, 400);
            viewport.setViewPosition(200, 0);
            const float x0 = r.centre();
            r.down(r.ev(x0 - 6.0f));
            r.drag(r.ev(x0 + 14.0f, 1, true));
            const float v1 = r.value();
            REQUIRE(v1 != Approx(Rig::kStart).margin(r.tol()));
            const int changesBefore = r.changes;
            const auto screenPoint = r.comp().localPointToGlobal(juce::Point<float>(x0 + 14.0f, r.height() * 0.5f));
            const auto b = r.comp().getBounds();
            if (how == 0)
                r.comp().setSize(b.getWidth() - 40, b.getHeight());
            else if (how == 1)
                r.comp().setTopLeftPosition(b.getX() + 55, b.getY() + 20);
            else if (how == 2)
                r.comp().setBounds(b.getX() + 30, b.getY() + 10, b.getWidth() - 25, b.getHeight());
            else
                viewport.setViewPosition(260, 0); // el control no se entera: se mueve su antecesor
            const auto lp = r.comp().getLocalPoint(nullptr, screenPoint);
            // Puntero quieto en pantalla: ni cambio de valor ni órdenes.
            r.drag(eventAt(r.comp(), lp.x, lp.y, 1, true));
            CHECK(r.value() == v1);
            CHECK(r.changes == changesBefore);
            // Un arrastre posterior sigue siendo relativo y sin salto: 15 px más allá en pantalla.
            const float expected = r.valueAt(r.centre() + 15.0f);
            r.drag(eventAt(r.comp(), lp.x + 15.0f, lp.y, 1, true));
            CHECK(r.value() == Approx(expected).margin(r.tol()));
            r.up(eventAt(r.comp(), lp.x + 15.0f, lp.y, 1, true));
        }
    }
}

template <class Rig> void scenarioSecondPointer()
{
    Rig r;
    const int type = mainType();
    const int owner = mainIndex();
    CHECK(r.acceptsPointer(type, owner));
    CHECK(r.acceptsPointer(type, owner + 1)); // sin agarre, cualquiera
    const float x0 = r.centre();
    r.down(r.ev(x0));
    CHECK(r.acceptsPointer(type, owner));
    CHECK_FALSE(r.acceptsPointer(type, owner + 1)); // otro índice
    CHECK_FALSE(r.acceptsPointer(type + 1, owner)); // otro tipo con el mismo índice (ratón y dedo)
    r.drag(r.ev(x0 + 20.0f, 1, true));
    const float v1 = r.value();
    const int changes = r.changes;

    // Eventos de otro puntero con el dueño aún pulsado: no hacen nada.
    FaderTestAccess::isPointerPressed(r.ctrl()) = [](int, int) { return true; };
    bool other = true;
    FaderTestAccess::pointerIdOf(r.ctrl()) = [&](const juce::MouseEvent&)
    { return std::pair<int, int>(other ? type + 1 : type, owner); };
    r.down(r.ev(x0 + 90.0f));
    r.drag(r.ev(x0 + 100.0f, 1, true));
    r.up(r.ev(x0 + 100.0f, 1, true));
    CHECK(r.value() == v1);
    CHECK(r.changes == changes);
    CHECK_FALSE(r.acceptsPointer(type, owner + 1)); // el agarre sigue siendo del dueño
    other = false;
    r.up(r.ev(x0 + 20.0f, 1, true));          // el dueño suelta
    CHECK(r.acceptsPointer(type, owner + 1)); // y se libera
}

template <class Rig> void scenarioLostRelease()
{
    Rig r;
    const int type = mainType();
    const int owner = mainIndex();
    const float x0 = r.centre();
    r.down(r.ev(x0));
    // El dueño deja de estar pulsado sin que llegue su `mouseUp`; llega otro puntero: se atiende con normalidad.
    FaderTestAccess::isPointerPressed(r.ctrl()) = [](int, int) { return false; };
    FaderTestAccess::pointerIdOf(r.ctrl()) = [&](const juce::MouseEvent&)
    { return std::pair<int, int>(type, owner + 1); };
    r.down(r.ev(x0));
    CHECK_FALSE(r.acceptsPointer(type, owner)); // el agarre es ahora del puntero nuevo
    CHECK(r.acceptsPointer(type, owner + 1));
    r.drag(r.ev(x0 + 30.0f, 1, true));
    CHECK(r.value() != Approx(Rig::kStart).margin(r.tol()));
    r.up(r.ev(x0 + 30.0f, 1, true));
    CHECK(r.acceptsPointer(type, owner)); // y al soltar queda libre
}
} // namespace

// ---- level slider ---------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws277 level slider: a press on the track changes nothing and sends nothing",
                 "[ws277][widget]")
{
    scenarioTrackPress<LevelRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 level slider: dragging the thumb moves without a jump", "[ws277][widget]")
{
    scenarioDragNoJump<LevelRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 level slider: the grip zone is the thumb grown to ctl and nothing beyond",
                 "[ws277][widget]")
{
    scenarioGripZone<LevelRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 level slider: the wheel moves 1 dB per notch, up is more, shift is fine",
                 "[ws277][widget]")
{
    scenarioWheelStep<LevelRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 level slider: the value clamps at both ends with the wheel", "[ws277][widget]")
{
    scenarioWheelLimits<LevelRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 level slider: scrolling the chain over a slider keeps scrolling the chain",
                 "[ws277][widget]")
{
    scenarioWheelGuard<LevelRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 level slider: a horizontal-only wheel event does not move it", "[ws277][widget]")
{
    scenarioHorizontalWheel<LevelRig>();
}
TEST_CASE_METHOD(JuceFixture,
                 "ws277 level slider: hiding, disabling or removing it with an open drag closes the gesture",
                 "[ws277][widget]")
{
    scenarioClosesGesture<LevelRig>(true);
}
TEST_CASE_METHOD(JuceFixture,
                 "ws277 level slider: a resize, a move or a scrolled ancestor in the middle of a drag never jumps",
                 "[ws277][widget]")
{
    scenarioGeometry<LevelRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 level slider: a second pointer cannot steal or cut an open drag",
                 "[ws277][widget]")
{
    scenarioSecondPointer<LevelRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 level slider: a lost release never leaves it locked", "[ws277][widget]")
{
    scenarioLostRelease<LevelRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 level slider: the wheel goes to the parent when it is blocked or has no keyboard",
                 "[ws277][widget]")
{
    FakeClock clock;
    for (int how = 0; how < 2; ++how)
    {
        juce::Viewport viewport;
        juce::Component content;
        content.setSize(300, 1200);
        LevelRig r;
        content.addAndMakeVisible(r.s);
        r.s.setTopLeftPosition(0, 600);
        viewport.setViewedComponent(&content, false);
        viewport.setScrollBarsShown(true, false);
        viewport.setBounds(0, 0, 316, 400);
        if (how == 0)
            r.s.setBlocked(true);
        else
            r.s.setKeyboardEnabled(false);
        r.enter();
        clock.now += 600;
        wheel(r.s, -0.3f);
        CHECK(r.value() == Approx(LevelRig::kStart));
        CHECK(r.changes == 0);
        CHECK(viewport.getViewPositionY() > 0); // sube al padre
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws277 level slider: a row without a send is created by dragging the thumb from minus infinity and a "
                 "tap creates nothing",
                 "[ws277][widget][chain]")
{
    auto engine = std::make_unique<MockEngine>(makeSession(), EditionLimits::unlimited());
    RackViewOptions options;
    options.density = Density::Normal;
    options.animate = false;
    RackView rack(*engine, options);
    rack.setSize(1366, 768);
    rack.showMode(Mode::Chain);
    auto* chain = rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ch(1));
    auto* row = chain->column().rowFor(ch(3));
    REQUIRE(row != nullptr);
    auto& f = row->fader;
    REQUIRE(f.valueDb() == kMinDb);
    CHECK(engine->state().channels[0].sends.empty());

    // Un toque en el carril y un toque sobre el mando (sin arrastrar) no crean nada.
    f.pressAt(f.xForDb(-20.0f));
    f.releaseAt(f.xForDb(-20.0f));
    pressThumb(f);
    f.releaseAt(f.xForDb(f.valueDb()));
    CHECK(engine->state().channels[0].sends.empty());
    CHECK_FALSE(row->pending());
    CHECK(f.valueDb() == kMinDb);

    // Arrastrar el mando a lo lejos y volver a −∞ antes de soltar tampoco crea nada.
    pressThumb(f);
    f.dragAt(f.xForDb(-10.0f));
    f.dragAt(f.xForDb(kMinDb));
    f.releaseAt(f.xForDb(kMinDb));
    CHECK(engine->state().channels[0].sends.empty());

    // La rueda sobre una fila sin envío no crea uno a −59 dB: sube al padre.
    {
        FakeClock clock;
        f.mouseEnter(eventAt(f, 10.0f, 10.0f, 0));
        clock.now += 600;
        wheel(f, 0.3f);
        CHECK(engine->state().channels[0].sends.empty());
        CHECK(f.valueDb() == kMinDb);
    }

    // Arrastrar el mando desde −∞ hasta −12 dB y soltar crea UN envío con ese nivel.
    pressThumb(f);
    f.dragAt(f.xForDb(-30.0f));
    f.dragAt(f.xForDb(-12.0f));
    CHECK(engine->state().channels[0].sends.empty()); // mientras se arrastra no hay envío
    f.releaseAt(f.xForDb(-12.0f));
    REQUIRE(engine->state().channels[0].sends.size() == 1);
    CHECK(std::abs(engine->state().channels[0].sends.front().gainDb + 12.0f) < 0.05f);
}

// ---- listen bar -----------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws277 listen bar: a press on the track changes nothing and sends nothing",
                 "[ws277][widget]")
{
    scenarioTrackPress<ListenRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 listen bar: dragging the thumb moves without a jump", "[ws277][widget]")
{
    scenarioDragNoJump<ListenRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 listen bar: the grip zone is the thumb grown to ctl and nothing beyond",
                 "[ws277][widget]")
{
    scenarioGripZone<ListenRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 listen bar: the wheel moves 1 dB per notch, up is more, shift is 0.5 dB",
                 "[ws277][widget]")
{
    scenarioWheelStep<ListenRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 listen bar: the value clamps at both ends with the wheel", "[ws277][widget]")
{
    scenarioWheelLimits<ListenRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 listen bar: scrolling the parent over the bar keeps scrolling the parent",
                 "[ws277][widget]")
{
    scenarioWheelGuard<ListenRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 listen bar: a horizontal-only wheel event does not move it", "[ws277][widget]")
{
    scenarioHorizontalWheel<ListenRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 listen bar: hiding, disabling or removing it with an open drag closes the gesture",
                 "[ws277][widget]")
{
    scenarioClosesGesture<ListenRig>(false);
}
TEST_CASE_METHOD(JuceFixture,
                 "ws277 listen bar: a resize, a move or a scrolled ancestor in the middle of a drag never jumps",
                 "[ws277][widget]")
{
    scenarioGeometry<ListenRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 listen bar: a second pointer cannot steal or cut an open drag", "[ws277][widget]")
{
    scenarioSecondPointer<ListenRig>();
}
TEST_CASE_METHOD(JuceFixture, "ws277 listen bar: a lost release never leaves it locked", "[ws277][widget]")
{
    scenarioLostRelease<ListenRig>();
}
TEST_CASE_METHOD(JuceFixture,
                 "ws277 listen bar: a double click from another pointer or on the track does nothing and on the thumb "
                 "goes to minus 10 dB",
                 "[ws277][widget]")
{
    ListenRig r;
    r.setValue(-30.0f);
    const float x0 = r.centre();
    r.b.mouseDoubleClick(r.ev(x0 + 120.0f, 2)); // en la pista: nada
    CHECK(r.value() == Approx(-30.0f));
    CHECK(r.changes == 0);
    // Con un arrastre abierto por otro puntero, el doble toque ajeno no lo reinicia.
    const int type = mainType();
    const int owner = mainIndex();
    r.down(r.ev(x0));
    r.drag(r.ev(x0 + 20.0f, 1, true));
    const float v1 = r.value();
    const int changes = r.changes;
    FaderTestAccess::isPointerPressed(r.b) = [](int, int) { return true; };
    FaderTestAccess::pointerIdOf(r.b) = [&](const juce::MouseEvent&) { return std::pair<int, int>(type, owner + 1); };
    r.b.mouseDoubleClick(r.ev(r.centre(), 2));
    CHECK(r.value() == v1);
    CHECK(r.changes == changes);
    FaderTestAccess::pointerIdOf(r.b) = nullptr;
    r.up(r.ev(x0 + 20.0f, 1, true));
    // Sobre el mando: −10 dB.
    r.b.mouseDoubleClick(r.ev(r.centre(), 2));
    CHECK(r.value() == Approx(ListenLevelBar::kDefaultDb));
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws277 listen bar: an inactive bar ignores the track, the thumb and the wheel (the wheel goes to the parent)",
    "[ws277][widget]")
{
    FakeClock clock;
    juce::Viewport viewport;
    juce::Component content;
    content.setSize(420, 1200);
    ListenRig r;
    content.addAndMakeVisible(r.b);
    r.b.setTopLeftPosition(0, 600);
    viewport.setViewedComponent(&content, false);
    viewport.setScrollBarsShown(true, false);
    viewport.setBounds(0, 0, 436, 400);
    r.b.setActive(false);
    r.down(r.ev(r.centre()));
    r.drag(r.ev(r.centre() + 50.0f, 1, true));
    r.up(r.ev(r.centre() + 50.0f, 1, true));
    r.enter();
    clock.now += 600;
    wheel(r.b, -0.3f);
    CHECK(r.value() == Approx(ListenRig::kStart));
    CHECK(r.changes == 0);
    CHECK(viewport.getViewPositionY() > 0);
}

// ---- Ronda 2 de la parte b (condiciones de QA) ----------------------------------------------------------------------

namespace
{
template <class Rig> void scenarioWheelResidue()
{
    FakeClock clock;
    Rig r;
    r.enter();
    clock.now += 300;
    // Un gesto de rueda suave que no llega a un paso entero (0,6 del cuanto) deja un resto.
    const float dy = 0.6f * r.fine() / 12.0f;
    wheel(r.comp(), dy, true);
    CHECK(r.value() == Approx(Rig::kStart));
    // El gesto caduca (más de 300 ms sin rueda): el resto se descarta y no adelanta el primer paso del gesto siguiente.
    clock.now += 500;
    wheel(r.comp(), dy, true);
    CHECK(r.value() == Approx(Rig::kStart));
    CHECK(r.changes == 0);
    // Dentro del mismo gesto el resto sí se acumula (0,6 + 0,6 del cuanto: un paso).
    clock.now += 50;
    wheel(r.comp(), dy, true);
    CHECK(r.value() != Approx(Rig::kStart));
    CHECK(r.changes == 1);
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws277 level slider: the leftover of an old smooth wheel gesture does not alter the next one",
                 "[ws277][widget]")
{
    scenarioWheelResidue<LevelRig>();
}

TEST_CASE_METHOD(JuceFixture,
                 "ws277 listen bar: the leftover of an old smooth wheel gesture does not alter the next one",
                 "[ws277][widget]")
{
    scenarioWheelResidue<ListenRig>();
}

TEST_CASE_METHOD(JuceFixture,
                 "ws277 level slider: a tap on the thumb with no movement calls neither onChange nor onRelease",
                 "[ws277][widget]")
{
    // Fila sin envío y fila con envío, con el cableado real de la Cadena; se espían los dos avisos del deslizador.
    auto engine = std::make_unique<MockEngine>(makeSession(), EditionLimits::unlimited());
    RackViewOptions options;
    options.density = Density::Normal;
    options.animate = false;
    RackView rack(*engine, options);
    rack.setSize(1366, 768);
    rack.showMode(Mode::Chain);
    auto* chain = rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ch(1));
    auto* row = chain->column().rowFor(ch(3));
    REQUIRE(row != nullptr);
    auto& f = row->fader;
    int changes = 0;
    int releases = 0;
    const auto onChange = f.onChange;
    const auto onRelease = f.onRelease;
    f.onChange = [&](float db)
    {
        ++changes;
        if (onChange)
            onChange(db);
    };
    f.onRelease = [&](float db)
    {
        ++releases;
        if (onRelease)
            onRelease(db);
    };
    // Sin envío (−∞).
    pressThumb(f);
    f.releaseAt(f.xForDb(f.valueDb()));
    CHECK(changes == 0);
    CHECK(releases == 0);
    CHECK(engine->state().channels[0].sends.empty());
    // Con envío (se crea arrastrando el mando a −12 dB).
    dragSliderToX(f, f.xForDb(-12.0f));
    REQUIRE(engine->state().channels[0].sends.size() == 1);
    changes = 0;
    releases = 0;
    pressThumb(f);
    f.releaseAt(f.xForDb(f.valueDb()));
    CHECK(changes == 0);
    CHECK(releases == 0);
    CHECK(engine->state().channels[0].sends.size() == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws277 level slider: blocking it in the middle of a drag cuts the drag like Esc",
                 "[ws277][widget]")
{
    // Con valor intermedio ya mandado: se manda el original una vez, igual que Esc, y no se llama a `onRelease`.
    {
        LevelRig r;
        const float x0 = r.centre();
        r.down(r.ev(x0));
        r.drag(r.ev(x0 + 40.0f, 1, true));
        REQUIRE(r.value() != Approx(LevelRig::kStart).margin(0.02));
        const int changes = r.changes;
        float last = 99.0f;
        r.s.onChange = [&](float db)
        {
            last = db;
            ++r.changes;
        };
        r.s.setBlocked(true);
        CHECK(r.value() == Approx(LevelRig::kStart));
        CHECK(r.changes == changes + 1); // el original, una vez
        CHECK(last == Approx(LevelRig::kStart));
        CHECK(r.releases == 0);
        CHECK(r.acceptsPointer(mainType(), mainIndex() + 1)); // el agarre se soltó
        // Los eventos posteriores del mismo puntero no hacen nada.
        r.drag(r.ev(x0 + 90.0f, 1, true));
        r.up(r.ev(x0 + 90.0f, 1, true));
        CHECK(r.value() == Approx(LevelRig::kStart));
        CHECK(r.changes == changes + 1);
        CHECK(r.releases == 0);
    }
    // Fila sin envío: vuelve a −∞ y no crea ningún envío al soltar.
    {
        auto engine = std::make_unique<MockEngine>(makeSession(), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = Density::Normal;
        options.animate = false;
        RackView rack(*engine, options);
        rack.setSize(1366, 768);
        rack.showMode(Mode::Chain);
        auto* chain = rack.chainView();
        REQUIRE(chain != nullptr);
        chain->setChannel(ch(1));
        auto* row = chain->column().rowFor(ch(3));
        REQUIRE(row != nullptr);
        auto& f = row->fader;
        pressThumb(f);
        f.dragAt(f.xForDb(-12.0f));
        f.setBlocked(true);
        CHECK(f.valueDb() == kMinDb);
        f.dragAt(f.xForDb(-6.0f));
        f.releaseAt(f.xForDb(-6.0f));
        CHECK(f.valueDb() == kMinDb);
        CHECK(engine->state().channels[0].sends.empty());
        CHECK_FALSE(row->pending());
    }
}
