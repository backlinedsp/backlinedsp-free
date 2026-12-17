// WS-036: widgets del modo SHOW sin ventana: ConfirmButton (tiempo explicito, sin entrada del SO) y la barra superior
// de la vista Rack conectada a MockEngine. Nombres sólo ASCII.

#include "backlinedsp/ui/ConfirmButton.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> loadEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "Show: el interruptor se activa con un toque y se desactiva solo tras confirmar",
                 "[ui][show][widget]")
{
    ConfirmButton sw("SHOW", true, "Modo SHOW");
    sw.setActivateOnTap(true);
    int activated = 0, confirmed = 0, armed = 0;
    sw.onActivate = [&] { ++activated; };
    sw.onConfirmed = [&] { ++confirmed; };
    sw.onArmed = [&] { ++armed; };

    sw.pressAt(0);
    sw.releaseAt(50);
    CHECK(activated == 1);
    sw.setLatched(true);

    // Un toque corto con SHOW activo solo arma.
    sw.pressAt(1000);
    sw.releaseAt(1060);
    CHECK(confirmed == 0);
    CHECK(armed == 1);
    // Segundo toque dentro de la ventana: confirma.
    sw.pressAt(1500);
    sw.releaseAt(1560);
    CHECK(confirmed == 1);

    // Pulsacion larga: confirma al cumplirse el segundo, sin esperar a soltar.
    sw.pressAt(5000);
    sw.tickAt(5600);
    CHECK(confirmed == 1);
    sw.tickAt(6000);
    CHECK(confirmed == 2);
    sw.releaseAt(6100);
    CHECK(confirmed == 2);
    CHECK(activated == 1);
}

TEST_CASE_METHOD(JuceFixture, "Show: un boton bloqueado solo avisa y no ejecuta la accion", "[ui][show][widget]")
{
    ConfirmButton del("Borrar", false);
    int confirmed = 0, blocked = 0;
    del.onConfirmed = [&] { ++confirmed; };
    del.onBlocked = [&] { ++blocked; };
    del.setBlocked(true);
    CHECK(del.getAlpha() < 0.6f);

    del.pressAt(0);
    del.tickAt(1500);
    del.releaseAt(1600);
    CHECK(blocked == 1);
    CHECK(confirmed == 0);

    del.setBlocked(false);
    CHECK(del.getAlpha() == 1.0f);
    del.pressAt(2000);
    del.tickAt(3000);
    CHECK(confirmed == 1);
}

TEST_CASE_METHOD(JuceFixture, "Show: la vista Rack activa SHOW, pide confirmacion para desactivarlo y atenua la UI",
                 "[ui][show][widget]")
{
    auto engine = loadEngine();
    RackViewOptions options;
    options.animate = false;
    RackView view(*engine, options);
    view.setSize(1280, 720);

    CHECK(view.runAction("show:1") == "ok");
    CHECK(engine->state().showMode);
    // El interruptor refleja el estado y los controles de routing se rechazan con el mensaje de bloqueo.
    CHECK(view.topBar().showSwitch().isLatched());
    CHECK(view.runAction("move:pl1:ch2:0") == "Bloqueado por el modo SHOW");

    // Primer toque: no desactiva. Segundo toque: desactiva.
    view.runAction("showoff:arm");
    CHECK(engine->state().showMode);
    CHECK(view.topBar().showSwitch().isArmed());
    view.runAction("showoff:confirm");
    CHECK_FALSE(engine->state().showMode);
    CHECK_FALSE(view.topBar().showSwitch().isLatched());
}

TEST_CASE_METHOD(JuceFixture, "Show: la paleta tiene color de aviso con contraste AA bajo el texto de la barra",
                 "[ui][show][theme]")
{
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
    {
        const auto p = paletteFor(mode);
        CHECK(contrastRatio(p.warning, p.textOnAccent) >= 4.5);
        CHECK(p.warning != p.surface);
    }
}
