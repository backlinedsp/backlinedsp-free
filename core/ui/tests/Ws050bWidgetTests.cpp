// WS-050 (b): el botón de pánico en la barra superior de la app, su atajo Ctrl+Espacio, la entrada de la paleta y la
// fila "Pánico" de Mapping (antes Ajustes › MIDI), sobre el motor simulado (MockEngine). Sin ventanas reales, sin
// dispositivos y sin entrada simulada del sistema: las pulsaciones se construyen con juce::KeyPress y los toques llaman
// a los mismos manejadores con tiempo explícito. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> makeMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, kReferenceLimits, engine, error));
    return engine;
}

AppShellOptions options(Density density, ThemeMode theme = ThemeMode::Dark)
{
    AppShellOptions o;
    o.density = density;
    o.theme = theme;
    o.animate = false;
    o.autoRefresh = false;
    return o;
}

struct Rig
{
    std::unique_ptr<MockEngine> mock = makeMock();
    AppShell shell;
    bool textFocus = false;
    juce::uint32 now = 1000;

    explicit Rig(Density density = Density::Normal, int w = 1280, int h = 760) : shell(*mock, options(density))
    {
        shell.setSize(w, h);
        shell.setTextFocusProbe([this] { return textFocus; });
        shell.refresh(now);
    }
    void tick()
    {
        now += 100;
        shell.refresh(now);
    }
    ConfirmButton& button()
    {
        return shell.rack().topBar().panicButton();
    }
    bool press(const juce::KeyPress& k)
    {
        return shell.keyPressed(k);
    }
};

juce::KeyPress ctrlSpace()
{
    return keyPressFromChord(KeyChord{Key::Space, true, false, false});
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws050b widgets: the panic button meets the touch target and stays visible in SHOW",
                 "[ws050b][widgets]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        // 1024 px es la ventana más estrecha prevista: el botón no puede quedarse sin sitio ni solaparse.
        Rig rig(density, 1024, 700);
        auto& button = rig.button();
        CHECK(button.isVisible());
        CHECK(button.getHeight() >= minTouchTarget(density));
        CHECK(button.getWidth() >= minTouchTarget(density));
        CHECK(rig.shell.rack().topBar().getLocalBounds().contains(button.getBounds()));
        CHECK_FALSE(button.getBounds().intersects(rig.shell.rack().topBar().showSwitch().getBounds()));

        REQUIRE(rig.mock->setShowMode(true) == CommandResult::Ok);
        rig.tick();
        CHECK(button.isVisible());
        CHECK(button.getHeight() >= minTouchTarget(density));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws050b widgets: one tap turns the panic on, a short press does not turn it off",
                 "[ws050b][widgets]")
{
    Rig rig;
    auto& button = rig.button();
    CHECK_FALSE(rig.mock->state().panic.on);

    button.pressAt(5000);
    button.releaseAt(5040);
    REQUIRE(rig.mock->state().panic.on);
    rig.tick();
    CHECK(button.isLatched());

    // Con el pánico activo, un toque corto sólo avisa de cómo apagarlo: el estado no cambia, ni con un segundo toque.
    button.pressAt(9000);
    button.releaseAt(9060);
    button.pressAt(9200);
    button.releaseAt(9260);
    CHECK(rig.mock->state().panic.on);
    CHECK(button.isLatched());
}

TEST_CASE_METHOD(JuceFixture, "ws050b widgets: holding the active button for a second turns the panic off",
                 "[ws050b][widgets]")
{
    Rig rig;
    auto& button = rig.button();
    button.pressAt(1000);
    button.releaseAt(1030);
    REQUIRE(rig.mock->state().panic.on);
    rig.tick();

    button.pressAt(20000);
    button.tickAt(20500);
    CHECK(rig.mock->state().panic.on); // a medias: todavía no
    button.tickAt(21000);
    CHECK_FALSE(rig.mock->state().panic.on);
    button.releaseAt(21010);
    rig.tick();
    CHECK_FALSE(button.isLatched());
}

TEST_CASE_METHOD(JuceFixture, "ws050b widgets: the panic works while SHOW mode is active", "[ws050b][widgets][show]")
{
    Rig rig;
    REQUIRE(rig.mock->setShowMode(true) == CommandResult::Ok);
    rig.tick();
    auto& button = rig.button();
    button.pressAt(3000);
    button.releaseAt(3030);
    CHECK(rig.mock->state().panic.on);
    rig.tick();
    button.pressAt(8000);
    button.tickAt(9000);
    CHECK_FALSE(rig.mock->state().panic.on);
}

TEST_CASE_METHOD(JuceFixture, "ws050b keyboard: Ctrl+Space turns on and needs a second press to turn off",
                 "[ws050b][keyboard]")
{
    Rig rig;
    CHECK(rig.shell.keyMap().panicChord() == KeyChord{Key::Space, true, false, false});
    CHECK(rig.press(ctrlSpace()));
    REQUIRE(rig.mock->state().panic.on);

    // La primera pulsación con el pánico activo arma: avisa y no lo apaga.
    CHECK(rig.press(ctrlSpace()));
    CHECK(rig.mock->state().panic.on);
    CHECK(rig.shell.noticeVisible());
    // La segunda, dentro de la ventana, lo apaga.
    CHECK(rig.press(ctrlSpace()));
    CHECK_FALSE(rig.mock->state().panic.on);
}

TEST_CASE_METHOD(JuceFixture, "ws050b keyboard: the shortcut works in SHOW, with text focus and inside Settings",
                 "[ws050b][keyboard][show]")
{
    Rig rig;
    REQUIRE(rig.mock->setShowMode(true) == CommandResult::Ok);
    rig.tick();
    CHECK(rig.press(ctrlSpace()));
    CHECK(rig.mock->state().panic.on);
    REQUIRE(rig.mock->setPanic(false) == CommandResult::Ok);

    rig.textFocus = true; // un campo de texto con foco no se queda una combinación con Ctrl
    CHECK(rig.press(ctrlSpace()));
    CHECK(rig.mock->state().panic.on);
    REQUIRE(rig.mock->setPanic(false) == CommandResult::Ok);
    rig.textFocus = false;

    rig.shell.openSettings();
    REQUIRE(rig.shell.settingsVisible());
    CHECK(rig.press(ctrlSpace()));
    CHECK(rig.mock->state().panic.on);
}

TEST_CASE("ws050b keyboard: the shortcut is configurable and snapshots cannot take it", "[ws050b][keyboard]")
{
    KeyMap map = KeyMap::defaults();
    map.setPanicChord(KeyChord{functionKey(12), false, false, false});
    CHECK(map.panicChord().key == functionKey(12));
    KeyContext context;
    CHECK(map.resolve(KeyChord{functionKey(12), false, false, false}, context).action == KeyAction::Panic);
    CHECK(map.resolve(KeyChord{Key::Space, true, false, false}, context).action == KeyAction::None);

    map.setSnapshotKeys({{SnapshotId{1}, "Uno", "F12"}, {SnapshotId{2}, "Dos", "F2"}});
    REQUIRE(map.rejected().size() == 1);
    CHECK(map.rejected()[0].reserved);
    CHECK(map.chordOf(SnapshotId{2}).has_value());
}

TEST_CASE_METHOD(JuceFixture, "ws050b palette: the panic command appears, also in SHOW, and runs", "[ws050b][palette]")
{
    Rig rig;
    rig.shell.openPalette();
    auto& palette = rig.shell.palette();
    palette.setQuery("panico");
    REQUIRE(palette.results().size() == 1);
    CHECK(palette.results()[0].action == PaletteAction::PanicOn);
    CHECK(palette.results()[0].hint == "Ctrl+Espacio");
    REQUIRE(palette.activate(0));
    CHECK(rig.mock->state().panic.on);

    rig.tick();
    rig.shell.openPalette();
    palette.setQuery("panico");
    REQUIRE(palette.results().size() == 1);
    CHECK(palette.results()[0].action == PaletteAction::PanicOff);
    REQUIRE(palette.activate(0));
    CHECK_FALSE(rig.mock->state().panic.on);

    REQUIRE(rig.mock->setShowMode(true) == CommandResult::Ok);
    rig.tick();
    rig.shell.openPalette();
    palette.setQuery("panico");
    CHECK(palette.results().size() == 1);
}

// WS-114 (d): la fila "Pánico" de Ajustes > MIDI pasó al modo Mapping; sus casos (aprender una nota y quitarla, y el
// bloqueo con SHOW) están en Ws114dShellTests ("ws114d shell: the panic row ...").

TEST_CASE_METHOD(JuceFixture, "ws050b widgets: Settings leaves the top bar with the panic button visible",
                 "[ws050b][widgets]")
{
    Rig rig;
    const auto barBottom = rig.shell.rack().topBar().getBottom();
    rig.shell.openSettings();
    rig.tick();
    CHECK(rig.shell.settings().getY() >= barBottom);
    CHECK(rig.shell.settings().getBottom() == rig.shell.getHeight());
}
